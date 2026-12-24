"""What the original writes over a race, as numbers instead of pixels.

Lap, place, times, distances and the speedometer, but also the countdown, the
turn arrows and the short messages: all of it comes from the car records and a
few variables, which the bridge reads at the end of every finished frame anyway.
The app draws them itself with these. Nothing here is recognized from a picture.
"""
import math
import re
import struct

from guest_memory import MemoryReadError

# Observed in the original's overlay code (4B3E0 to 4C5B0, and 4E224 for the
# label above the leader) and compared with the picture during races.
LINK = {
    "laps": 0x143714, "best_lap": 0x1436E4, "best_total": 0x1436E0, "viewed": 0x13148C, "ranked": 0x131468,
    "state": 0x13146C, "replay": 0x1466D4,
    "clock": 0x1469D0,          # runs from the first number of the countdown
    "gap_left": 0x146694, "best_left": 0x146698, "turn_left": 0x1466AC,   # seconds a message still stays
    "turn": 0x1466A4,
}
GAP_TEXT, SECTOR_TEXTS, SECTOR_RECORDS = 0x1465AC, 0x1465DC, 0x146614
TIME_TEXT = 11                      # a control byte, an optional sign, 00:00:00, an end
ROUTES = 0x139700
ROUTE_SIZE, SEGMENT_SIZE = 36, 56
CAR_SIZE = 0xCC8
FLAGS, ENGINE_LIMIT, ROUTE, DIRECTION, SPEED = 0x4C, 0x60, 0xC4, 0x1F0, 0x500
LAPS_DONE, DISTANCE, BODY = 0x4AC, 0x4BC, 0xBF0
PLACE, TOTAL_TIME, LAP_TIME, ENGINE_SPEED, GEAR = 0xC30, 0xC3C, 0xC40, 0xC7C, 0xC80
KMH = 1.513             # the original's factor; it multiplies again by .625 for miles
UNITS_PER_METRE = 256
NO_TIME = 3599.         # an hour less a millisecond stands for a record that nobody has set yet
UNRANKED, SECTORS, NETWORK, SPLIT_SCREEN, ATTRACT, NO_ARROWS = 4, 8, 0x30, 0x40, 0x80, 0x180
OUT_OF_RACE = 1         # the original hides its instruments for such a car
QUIET = 0x10
COUNTDOWN = 4           # three, two, one, go: a second each
TURNS = 5               # left, right, hard left, hard right, two ways
# The original writes these names below a replay. It hides the instruments
# while the cameras beside the course follow the car.
EXTERNAL = 1
CAMERAS = {EXTERNAL: "External", 2: "In-car", 3: "Back", 4: "Bonnet", 6: "Near"}


def ranges(layout):
    return ([(layout.link(address, 4), 4) for address in LINK.values()] + [(layout.link(GAP_TEXT, 12), 12)]
            + [(layout.link(address, 5*TIME_TEXT), 5*TIME_TEXT) for address in (SECTOR_TEXTS, SECTOR_RECORDS)])


def lap_lengths(memory):
    """Length of a lap on each route of this course, in units of the game."""
    table, lengths = memory.pointer(memory.link(ROUTES, 4)), []
    for route in range(8):
        try:
            segments = memory.pointer(table + route*ROUTE_SIZE)
            count = memory.rd32(table + route*ROUTE_SIZE + 0x1C)
            length = memory.i32(segments + (count-1)*SEGMENT_SIZE + 0x34) if segments and 2 <= count <= 4096 else 0
        except MemoryReadError:
            length = 0
        if not 10_000 <= length <= 50_000_000:
            break
        lengths.append(length)
    return lengths


def seconds(text):
    """The time in one of the original's strings, or None while it holds dashes."""
    match = re.fullmatch(rb"[\x01-\x1f]?[ ]?([+-]?)(\d\d):(\d\d):(\d\d)", bytes(text).split(b"\0", 1)[0])
    if not match:
        return None
    minutes, whole, hundredths = map(int, match.groups()[1:])
    return (-1 if match[1] == b"-" else 1)*(minutes*60 + whole + hundredths/100)


def read(layout, data, cars, car_count, flags, camera_mode, lengths):
    """The instruments for the car in view, or None when the original shows none.

    Races over a network keep the original overlay as well, because it writes
    the names of the players into the picture.
    """
    if flags & (SPLIT_SCREEN | ATTRACT | NETWORK) or not 1 <= car_count <= 8:
        return None
    number = lambda name: struct.unpack_from("<I", data[layout.link(LINK[name], 4)])[0]
    real = lambda name: struct.unpack_from("<f", data[layout.link(LINK[name], 4)])[0]
    viewed, laps = number("viewed"), number("laps")
    replay = number("replay") != 0 and not flags & UNRANKED     # against the clock this is the ghost car
    if viewed >= car_count or not 1 <= laps <= 99 or camera_mode == EXTERNAL and not replay:
        return None
    whole = lambda car, offset: struct.unpack_from("<i", cars, car*CAR_SIZE + offset)[0]
    value = lambda car, offset: struct.unpack_from("<f", cars, car*CAR_SIZE + offset)[0]
    if whole(viewed, FLAGS) & OUT_OF_RACE:
        return None
    lap_time, total, speed, revs = (value(viewed, offset) for offset in (LAP_TIME, TOTAL_TIME, SPEED, ENGINE_SPEED))
    limit, place, gear = value(viewed, ENGINE_LIMIT), whole(viewed, PLACE), whole(viewed, GEAR)
    if (not all(math.isfinite(item) for item in (lap_time, total, speed, revs, limit))
            or not 0 <= lap_time < NO_TIME or not 0 <= total < 100*NO_TIME or limit <= 0
            or not 1 <= place <= car_count or not -1 <= gear <= 9):
        return None
    record = lambda name: real(name) if 0 < real(name) < NO_TIME else None
    ranked = car_count > 1 and (not flags & UNRANKED or number("ranked") != 0)
    course = []
    for car in range(car_count) if ranked else ():
        route, distance = whole(car, ROUTE), value(car, DISTANCE)
        if not 0 <= route < len(lengths) or not math.isfinite(distance):
            course = []
            break
        # Cars wait behind the line at the start. They stay at the left end.
        share = distance/lengths[route]
        course.append(dict(share=share % 1 if share > 0 else 0., laps=share, own=car == viewed,
                           metres=(distance-value(viewed, DISTANCE))/UNITS_PER_METRE))
    leader = next((car for car in range(car_count) if car != viewed and whole(car, PLACE) == 1), None) if ranked else None
    return dict(lap=min(max(whole(viewed, LAPS_DONE), 0)+1, laps), laps=laps, cars=car_count,
                place=place if ranked else None, lap_time=lap_time, total_time=total,
                best_lap=record("best_lap"), best_total=record("best_total"),
                speed_kmh=abs(speed)*KMH, engine=min(max(revs/limit, 0.), 1.), revs=revs, gear=gear,
                sectors=sectors(layout, data) if flags & SECTORS else None, course=course,
                leader=None if leader is None else f"scene:{whole(leader, BODY)}", replay=replay,
                camera=CAMERAS.get(camera_mode) if replay else None, instruments=camera_mode != EXTERNAL,
                messages=messages(layout, data, flags, number, real, value(viewed, DIRECTION)))


def sectors(layout, data):
    """The five parts of a lap against the clock: this lap and the record."""
    own, best = (data[layout.link(address, 5*TIME_TEXT)] for address in (SECTOR_TEXTS, SECTOR_RECORDS))
    part = lambda text, n: seconds(text[n*TIME_TEXT:(n+1)*TIME_TEXT])
    return [dict(time=part(own, n), best=part(best, n)) for n in range(5)]


def messages(layout, data, flags, number, real, direction):
    """Everything short-lived in the middle of the picture."""
    clock, turn = real("clock"), number("turn")
    lasts = lambda name: math.isfinite(real(name)) and real(name) > 0
    return dict(countdown=COUNTDOWN-1-int(clock) if 0 <= clock < COUNTDOWN else None,
                turn=turn if lasts("turn_left") and not flags & NO_ARROWS and turn < TURNS else None,
                gap=seconds(data[layout.link(GAP_TEXT, 12)]) if lasts("gap_left") else None,
                new_best_lap=lasts("best_left"),
                # The original compares the direction with that of the course
                # and stores exactly -1 for a car facing the wrong way.
                wrong_way=direction == -1. and not number("state") & QUIET)
