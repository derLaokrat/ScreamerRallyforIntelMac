"""What follows the finish of a race, in words.

The original writes it over the race, which goes on meanwhile: for a few seconds
the place and the time, then a table and what to do next. The app draws both
itself, like the menus and the instruments. As there, all of it comes from the
variables of a finished frame, and nothing is recognized from a picture.
"""
import math
import struct

from guest_memory import SnapshotError
from menu_state import (CARS, LAPS, NO_TIME, RECORD_SIZE, SCORES, SELECT, SIDEWAYS, TOTAL_TIMES, TRACKS,
                        Unknown, check, clock, name)
from race_hud import ATTRACT, BEST_LAP, CAR_SIZE, FLAGS, NETWORK, OUT_OF_RACE, PLACE, SPLIT_SCREEN, TOTAL_TIME, names

# Observed in the original's code (4C5B4 and the three pages at 4C8E4, 4D0BC and
# 4D908) and compared with its pictures.
OWN = 0x131494                                  # the player's car
TIMER, PLACES, CHOICE = 0x146664, 0x146670, 0x146688
RECORDED, REPLAY, RECORDING = 0x1466D0, 0x1466D4, 0x1466EC      # a replay is possible, is shown, was made
STATE, TARGET, DISTANCE, COURSE = 0x13146C, 0x143714, 0x13B07C, 0x1435C0
DRIVERS, DRIVER_SIZE = 0x1435CC, 0x2C           # colours, car, three letters
AGAIN, AGAIN_SIZE = 0x145490, 0x64              # drivers and times by place, for the end of a replay
POINTS = 0x123130                               # by place
ALWAYS = ((OWN, 4), (TIMER, 0x30))
FINISHED = ALWAYS + ((RECORDED, 0x20), (STATE, 4), (TARGET, 4), (DISTANCE, 4), (COURSE, 4),
                     (DRIVERS, 6*DRIVER_SIZE), (AGAIN, AGAIN_SIZE), (POINTS, 28))
FIRST_PAGE, SKIP, SHOWN_AGAIN = 4., 8, 0x100    # seconds, a bit of the state, a bit of the race's flags
CROSSINGS = 0x4A8
ARCADE, LEAGUE, CLOCK = 1, 2, 4                 # kinds of races in the flags
MODES = {ARCADE: ("Arcade", 1), LEAGUE: ("Championship", None), CLOCK: ("Time attack", 2)}
ORDINALS = ("1st", "2nd", "3rd", "4th", "5th", "6th")
PAGES = ("finish", "result")


class Results:
    """Reads the results of one running race."""

    def __init__(self, layout):
        self.layout = layout
        self.known = ALWAYS
        self.unknown = False    # this result made no sense: leave it to the original

    def ranges(self):
        return [(self.layout.link(address, size), size) for address, size in self.known]

    # ---- reading --------------------------------------------------------
    def word(self, address, kind="<i"):
        for start, size in self.known:
            if start <= address and address+4 <= start+size:
                return struct.unpack_from(kind, self.data[self.layout.link(start, size)], address-start)[0]
        raise Unknown

    def car(self, number, offset, kind="<i"):
        return struct.unpack_from(kind, self.cars, number*CAR_SIZE + offset)[0]

    def read(self, data, cars, car_count, flags):
        """The page over the race, or None: no result yet, or none that is known here."""
        self.data, self.cars, self.count, kind = data, cars, car_count, flags & 7
        if flags & SPLIT_SCREEN:
            return self.both(flags)
        try:
            self.own = check(self.word(OWN), min(car_count, len(ORDINALS)))
            if (not self.car(self.own, FLAGS) & OUT_OF_RACE or kind not in MODES
                    or flags & (ATTRACT | NETWORK)):
                self.known, self.unknown = ALWAYS, False
                return None
            if self.unknown:
                return None
            if self.known == ALWAYS:        # everything else comes with the next reading
                self.known = FINISHED
                return self.first(kind)
            title, scores = MODES[kind]
            course, laps = check(self.word(COURSE), len(TRACKS)), 1 if kind == CLOCK else check(self.word(DISTANCE), len(LAPS))
            table = None
            if scores:
                at = TOTAL_TIMES + scores*0x20D0 + course*0x4B0 + laps*RECORD_SIZE
                table = data.get(self.layout.link(at, RECORD_SIZE))
                self.known = FINISHED + ((at, RECORD_SIZE),)
            if self.word(TIMER, "<f") < FIRST_PAGE and not self.word(STATE) & SKIP or scores and not table:
                return self.first(kind)
            rows, selected = self.scores(table) if scores else self.league()
            again = self.word(RECORDED) and (self.word(RECORDING) or flags & SHOWN_AGAIN)
            options = (["Replay"] if again and kind != CLOCK else []) + (["Continue"] if kind == LEAGUE else ["Race again", "Exit"])
            facts, over = self.facts(kind), [title, next(item[0] for item in TRACKS if item[1] == course)]
            if scores:
                over.append(LAPS[laps])
                if selected == 0:
                    next(fact for fact in facts if fact["label"] == "Total time")["note"] = "New record"
            return dict(screen="result", title="Result", over=", ".join(over), track=course, night=False,
                        table=dict(rows=rows, selected=selected), facts=facts, choices=[dict(text=text) for text in options],
                        choice=check(self.word(CHOICE), len(options)), hints=[SIDEWAYS, SELECT] if len(options) > 1 else [SELECT])
        except (Unknown, SnapshotError, struct.error, KeyError, IndexError):
            self.unknown = True
            return None

    def both(self, flags):
        """After a race of two (4C654): there is a choice as soon as both have arrived."""
        try:
            if (flags & (ATTRACT | NETWORK) or not 2 <= self.count <= len(ORDINALS)
                    or not all(self.car(n, FLAGS) & OUT_OF_RACE for n in range(2))):
                self.known, self.unknown = ALWAYS, False
                return None
            if self.unknown:
                return None
            if self.known == ALWAYS:
                self.known = FINISHED
                return None
            course, laps = check(self.word(COURSE), len(TRACKS)), check(self.word(DISTANCE), len(LAPS))
            arrived = sorted((self.place(n)+1, n) for n in range(self.count) if n < 2 or self.car(n, CROSSINGS) >= self.word(TARGET))
            called, rows, players = names(self.layout, self.data), [], []
            for place, n in arrived:
                car, letters = check(self.word(DRIVERS+n*DRIVER_SIZE+4), len(CARS)), self.word(DRIVERS+n*DRIVER_SIZE+8)
                rows.append([str(place), called[n] if n < 2 else name(struct.pack("<i", letters)) if letters else f"CP{n-1}",
                             CARS[car][0], clock(self.car(n, TOTAL_TIME, "<f"))])
                players.append(n+1 if n < 2 else 0)
            first = 0 if self.place(0) < self.place(1) else 1
            title = f"{called[first]} wins" if self.place(first) == 0 else f"{called[first]} ahead of {called[1-first]}"
            return dict(screen="result", title=title, over=", ".join(["Two players", next(item[0] for item in TRACKS if item[1] == course), LAPS[laps]]),
                        track=course, night=False, table=dict(rows=rows, selected=None, players=players),
                        facts=[dict(label=f"Best lap {called[n]}", value=clock(self.car(n, BEST_LAP, "<f"))) for n in range(2)],
                        choices=[dict(text="Race again"), dict(text="Exit")], choice=check(self.word(CHOICE), 2), hints=[SIDEWAYS, SELECT])
        except (Unknown, SnapshotError, struct.error, KeyError, IndexError):
            self.unknown = True
            return None

    # ---- the pages ------------------------------------------------------
    def place(self, driver=None):
        return check(self.car(self.own if driver is None else driver, PLACE)-1, len(ORDINALS))

    def facts(self, kind):
        facts = [dict(label=label, value=clock(self.car(self.own, offset, "<f"))) for label, offset in (("Total time", TOTAL_TIME), ("Best lap", BEST_LAP))]
        return facts if kind == CLOCK else [dict(label="Place", value=f"{ORDINALS[self.place()]} of {self.count}")] + facts

    def first(self, kind):
        """The place, or the time of a race against the clock."""
        facts = self.facts(kind)
        if kind == CLOCK:
            return dict(screen="finish", title=facts[0]["value"], over="Total time", facts=facts[1:])
        return dict(screen="finish", title=ORDINALS[self.place()], over="Finish" if self.place() else "Congratulations!", facts=facts[1:])

    def scores(self, table):
        """The best times on this course, and where the race of just now stands among them."""
        rows = []
        for n in range(SCORES):
            seconds, car = struct.unpack_from("<f", table, 4*n)[0], struct.unpack_from("<I", table, 0xF0+4*n)[0]
            driven = math.isfinite(seconds) and 0 < seconds < NO_TIME
            rows.append([str(n+1), name(table[0x3C+4*n:0x40+4*n]) if driven else "–", CARS[car][0] if driven and car < len(CARS) else "–", clock(seconds)])
        reached = self.word(PLACES+4*self.own)
        return rows, reached if 0 <= reached < SCORES else None

    def league(self):
        """Who has arrived so far, and the points for it."""
        if self.word(REPLAY):       # what counts is the race itself
            arrived = [(place, check(self.word(AGAIN+0x30+4*place), self.count), self.word(AGAIN+0x48+4*place, "<f")) for place in range(1, self.count+1)]
        else:
            arrived = sorted((self.place(n)+1, n, self.car(n, TOTAL_TIME, "<f")) for n in range(self.count) if self.car(n, CROSSINGS) >= self.word(TARGET))
        rows, selected = [], None
        for place, driver, seconds in arrived:
            if driver == self.own:
                selected = len(rows)
            letters, car = struct.pack("<i", self.word(DRIVERS+driver*DRIVER_SIZE+8)), check(self.word(DRIVERS+driver*DRIVER_SIZE+4), len(CARS))
            points = self.word(POINTS+4*place)
            rows.append([str(place), name(letters), CARS[car][0], clock(seconds), f"{points} pt" if points == 1 else f"{points} pts"])
        return rows, selected
