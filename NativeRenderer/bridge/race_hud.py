"""What the original writes over a race, as numbers instead of pixels.

Lap, place, times, distances and the speedometer, but also the countdown, the
turn arrows and the short messages: all of it comes from the car records and a
few variables, which the bridge reads at the end of every finished frame anyway.
The app draws them itself with these. Nothing here is recognized from a picture.
"""
import bisect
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
PLACE, TOTAL_TIME, LAP_TIME, BEST_LAP, ENGINE_SPEED, GEAR = 0xC30, 0xC3C, 0xC40, 0xC44, 0xC7C, 0xC80
DRIVERS, DRIVER_SIZE, DRIVER_NAME = 0x1435CC, 0x2C, 8       # colours, car, three letters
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
    # Where two play, each of them has an arrow and its time.
    pairs = ("turn", "turn_left")
    return ([(layout.link(address, 4), 8 if name in pairs else 4) for name, address in LINK.items()]
            + [(layout.link(GAP_TEXT, 12), 12), (layout.link(DRIVERS, 2*DRIVER_SIZE), 2*DRIVER_SIZE)]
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


class Race:
    """What the original's own variables say about the race of one finished frame."""

    def __init__(self, layout, data, cars, car_count, flags, lengths):
        self.layout, self.data, self.cars, self.count, self.flags, self.lengths = layout, data, cars, car_count, flags, lengths

    def number(self, name, which=0):
        return struct.unpack_from("<I", self.data[self.layout.link(LINK[name], 4)], 4*which)[0]

    def real(self, name, which=0):
        return struct.unpack_from("<f", self.data[self.layout.link(LINK[name], 4)], 4*which)[0]

    def whole(self, car, offset):
        return struct.unpack_from("<i", self.cars, car*CAR_SIZE + offset)[0]

    def value(self, car, offset):
        return struct.unpack_from("<f", self.cars, car*CAR_SIZE + offset)[0]

    def lasts(self, name, which=0):
        left = self.real(name, which)
        return math.isfinite(left) and left > 0

    def countdown(self):
        clock = self.real("clock")
        return COUNTDOWN-1-int(clock) if 0 <= clock < COUNTDOWN else None

    def turn(self, which=0):
        turn = self.number("turn", which)
        return turn if self.lasts("turn_left", which) and not self.flags & NO_ARROWS and turn < TURNS else None

    def wrong_way(self, car):
        # The original compares the direction with that of the course
        # and stores exactly -1 for a car facing the wrong way.
        return self.value(car, DIRECTION) == -1. and not self.number("state") & QUIET

    def laps(self, car):
        """How far a car has come, in laps, or None on an unknown route."""
        route, distance = self.whole(car, ROUTE), self.value(car, DISTANCE)
        return distance/self.lengths[route] if 0 <= route < len(self.lengths) and math.isfinite(distance) else None

    def course(self, viewed):
        """Where everybody is on this lap."""
        course = []
        for car in range(self.count):
            share = self.laps(car)
            if share is None:
                return []
            # Cars wait behind the line at the start. They stay at the left end.
            course.append(dict(share=share % 1 if share > 0 else 0., laps=share, own=car == viewed,
                               metres=(self.value(car, DISTANCE)-self.value(viewed, DISTANCE))/UNITS_PER_METRE))
        return course

    def figures(self, viewed, ranked):
        """Lap, place, times and the speedometer of one car, or None if they make no sense."""
        whole, value, laps = self.whole, self.value, self.number("laps")
        lap_time, total, speed, revs = (value(viewed, offset) for offset in (LAP_TIME, TOTAL_TIME, SPEED, ENGINE_SPEED))
        limit, place, gear = value(viewed, ENGINE_LIMIT), whole(viewed, PLACE), whole(viewed, GEAR)
        if whole(viewed, FLAGS) & OUT_OF_RACE:
            place = min(place, self.count)
        if (not all(math.isfinite(item) for item in (lap_time, total, speed, revs, limit))
                or not 0 <= lap_time < NO_TIME or not 0 <= total < 100*NO_TIME or limit <= 0
                or not 1 <= laps <= 99 or not 1 <= place <= self.count or not -1 <= gear <= 9):
            return None
        return dict(lap=min(max(whole(viewed, LAPS_DONE), 0)+1, laps), laps=laps, cars=self.count,
                    place=place if ranked else None, lap_time=lap_time, total_time=total,
                    speed_kmh=abs(speed)*KMH, engine=min(max(revs/limit, 0.), 1.), revs=revs, gear=gear,
                    course=self.course(viewed) if ranked else [])


def driven(seconds):
    """A time that somebody has really driven."""
    return seconds if 0 < seconds < NO_TIME else None


def read(layout, data, cars, car_count, flags, camera_mode, lengths):
    """The instruments for the car in view, or None when the original shows none.

    Races over a network keep the original overlay as well, because it writes
    the names of the players into the picture.
    """
    if flags & (SPLIT_SCREEN | ATTRACT | NETWORK) or not 1 <= car_count <= 8:
        return None
    race = Race(layout, data, cars, car_count, flags, lengths)
    viewed = race.number("viewed")
    replay = race.number("replay") != 0 and not flags & UNRANKED     # against the clock this is the ghost car
    if viewed >= car_count or camera_mode == EXTERNAL and not replay or race.whole(viewed, FLAGS) & OUT_OF_RACE:
        return None
    ranked = car_count > 1 and (not flags & UNRANKED or race.number("ranked") != 0)
    figures = race.figures(viewed, ranked)
    if figures is None:
        return None
    leader = next((car for car in range(car_count) if car != viewed and race.whole(car, PLACE) == 1), None) if ranked else None
    return dict(figures, best_lap=driven(race.real("best_lap")), best_total=driven(race.real("best_total")),
                sectors=sectors(layout, data) if flags & SECTORS else None,
                leader=None if leader is None else f"scene:{race.whole(leader, BODY)}", replay=replay,
                camera=CAMERAS.get(camera_mode) if replay else None, instruments=camera_mode != EXTERNAL,
                messages=dict(countdown=race.countdown(), turn=race.turn(),
                              gap=seconds(data[layout.link(GAP_TEXT, 12)]) if race.lasts("gap_left") else None,
                              new_best_lap=race.lasts("best_left"), wrong_way=race.wrong_way(viewed)))


def names(layout, data):
    """The letters that the two players have chosen, never the same for both."""
    raw = data[layout.link(DRIVERS, 2*DRIVER_SIZE)]
    both = [raw[n*DRIVER_SIZE+DRIVER_NAME:n*DRIVER_SIZE+DRIVER_NAME+4].split(b"\0", 1)[0] for n in range(2)]
    both = ["".join(chr(letter) for letter in text if 0x30 <= letter <= 0x39 or 0x41 <= letter <= 0x5A) for text in both]
    return both if both[0] != both[1] else [f"{both[0] or 'P'} {n}" for n in (1, 2)]


class Duel:
    """How far two players are apart, in seconds: when was the one in front where the other is now?"""
    RENEWED = .5        # seconds; hundredths that never stand still cannot be read

    def __init__(self):
        self.restart()

    def restart(self):
        self.trails = ([], []), ([], [])        # laps and times of each player
        self.clock, self.shown, self.since = -1., None, -1.

    def note(self, clock, laps):
        if clock < self.clock:
            self.restart()
        self.clock = clock
        for (way, times), at in zip(self.trails, laps):
            if at is not None and (not way or at > way[-1]):
                way.append(at)
                times.append(clock)
        if None in laps or clock < COUNTDOWN:
            self.shown = None
        elif not 0 <= clock-self.since < self.RENEWED:
            self.shown, self.since = self.measure(laps), clock

    def measure(self, laps):
        """Positive for the first player behind the second."""
        first = laps[0] >= laps[1]
        (way, times), behind = self.trails[0 if first else 1], laps[1 if first else 0]
        n = bisect.bisect_right(way, behind)
        if not 0 < n < len(way):
            return None         # still before the line, or side by side
        share = (behind-way[n-1])/(way[n]-way[n-1])
        gap = self.clock-(times[n-1]+share*(times[n]-times[n-1]))
        return -gap if first else gap


def pair(layout, data, cars, car_count, flags, lengths, duel):
    """The instruments for both halves of a race of two, or None."""
    if not flags & SPLIT_SCREEN or flags & (ATTRACT | NETWORK) or not 2 <= car_count <= 8:
        return None
    race = Race(layout, data, cars, car_count, flags, lengths)
    clock = race.real("clock")
    if not math.isfinite(clock):
        return None
    duel.note(clock, [race.laps(car) for car in range(2)])
    both, called = [], names(layout, data)
    for car in range(2):
        figures = race.figures(car, True)
        if figures is None:
            return None
        for n, other in enumerate(figures["course"][:2]):
            other["player"] = n+1
        arrived = bool(race.whole(car, FLAGS) & OUT_OF_RACE)
        gap = None if duel.shown is None else duel.shown if car == 0 else -duel.shown
        both.append(dict(figures, player=car+1, name=called[car], finished=figures["place"] if arrived else None,
                         best_lap=driven(race.value(car, BEST_LAP)), best_total=None, sectors=None, replay=False, camera=None,
                         instruments=True, leader=f"scene:{race.whole(1-car, BODY)}",
                         messages=dict(countdown=race.countdown(), turn=race.turn(car), gap=gap,
                                       new_best_lap=False, wrong_way=race.wrong_way(car))))
    return both


def behind_pause(both):
    """What two players still have to see during a pause. Its page needs the middle and the lower edge."""
    quiet = dict(countdown=None, turn=None, gap=None, new_best_lap=False, wrong_way=False)
    return [dict(values, name=None, course=[], leader=None, messages=quiet) for values in both]


def sectors(layout, data):
    """The five parts of a lap against the clock: this lap and the record."""
    own, best = (data[layout.link(address, 5*TIME_TEXT)] for address in (SECTOR_TEXTS, SECTOR_RECORDS))
    part = lambda text, n: seconds(text[n*TIME_TEXT:(n+1)*TIME_TEXT])
    return [dict(time=part(own, n), best=part(best, n)) for n in range(5)]
