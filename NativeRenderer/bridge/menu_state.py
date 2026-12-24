"""Which menu the original shows and what is chosen in it, in words.

The original draws its menus into a 640 x 480 picture. The app draws them
itself instead, over the whole screen: this module says what to write. All of
it comes from the variables behind the menus, read at the end of a finished
frame. Nothing here is recognized from a picture, and nothing is written back.

Each menu is a function that waits for the next frame at one known place. The
address it will return to, on the stack, therefore names the menu, and the
words above it are its local variables. A place that is not listed here keeps
the original picture, which the app then shows as a card.
"""
import math
import struct

from guest_memory import SnapshotError

STACK, STACK_SIZE = 0x197880, 0x240
WAIT_FRAME = 0x30               # from the helper's stack pointer up to the locals of the menu
BASE, BASE_SIZE = 0x13B03C, 0x13B720-0x13B03C      # names, choices, settings, profiles
PROFILE, PROFILE_SIZE, SETUP_SIZE = 0x13B100, 0x188, 0x60
STEPS, STEPS_SIZE = 0x1455F0, 0x30
MAIN = 0x145484                 # and at +4 the chosen setup of a car
LETTERS, LETTER_SIZE = 0x144888, 0x60
PLAYER, DRIVERS, DRIVER_NAMES = 0x145034, 0x1435BC, 0x13B0BC
TOTAL_TIMES, LAP_TIMES, RECORD_SIZE = 0x13BA30, 0x141CA0, 0x12C
SCORES = 15
NO_TIME = 3599.
RACE_LOOP, MENU_LOOP, OUTER = 0x4137C, 0x41147, 0x197AB0
PAUSE_LOCALS, PAUSE_RETURN, PAUSE_RETURN_TO, QUIET = 0x19787C, 0x1978E0, 0x367A0, 0x10
RACE_STATE = 0x13146C

SCREENS = {0x41AFC: "main", 0x46413: "name", 0x47E30: "tracks", 0x470C9: "cars", 0x48846: "settings",
           0x48C8D: "scores", 0x4970E: "leagues", 0x453A5: "league_race", 0x4A2DF: "league_report",
           0x45A52: "trial", 0x4370A: "garage", 0x44873: "tuning", 0x42801: "multiplayer"}

# In the order of the menus, with the number that the course has in the game.
TRACKS = (("China", 2, "Dirt, gravel, stone", 1), ("Canada", 3, "Dirt, asphalt, grass", 3),
          ("Italy", 4, "Dirt, stone, asphalt, grass", 2), ("Arizona", 5, "Sand, dirt", 3),
          ("Sweden", 1, "Snow, ice", 3), ("Wales", 0, "Asphalt, gravel, stone", 1), ("Stadium", 6, "Asphalt, dirt", 3))
CARS = (("Motrail", 180, "Four-wheel drive"), ("Skendell", 177, "Four-wheel drive"), ("Kino", 182, "Front-wheel drive"),
        ("Sonell", 185, "Front-wheel drive"), ("Shield", 193, "Four-wheel drive"))
MODES = (("arcade", "Arcade", "One race against five opponents"),
         ("cup", "Championship", "Four leagues, race after race"),
         ("clock", "Time attack", "Alone against the clock"),
         ("players", "Multiplayer", "Against a friend: one screen, a network or a serial cable"),
         ("gear", "Settings", "Gearbox, laps, opponents, sound and high scores"))
TWO_PLAYERS = ("players", "Two players", "Two cars on a split screen")      # what is left of it, see menu_cleanup.py
LAPS = ("1 lap", "3 laps", "5 laps", "10 laps")
# Arcade asks for the transmission after the car, the other two take this one (3CB3F, 3D374).
SETTINGS = (("Transmission in championship and time attack", ("Automatic", "Manual")), ("Detail level", ("Low", "Medium", "High")),
            ("Laps", ("1", "3", "5", "10")), ("Arcade opponents", ("Rookie", "Normal", "Pro")),
            ("Multiplayer opponents", ("Off", "On")), ("Ghost car in time attack", ("On", "Off")),
            ("Damage", ("Off", "On")), ("Music", ("On", "Off")))
DETAIL_LEVEL = 1                # its place among them
SETUPS = ("Standard", "Custom 1", "Custom 2", "Custom 3", "Custom 4")
# What the setup of a car consists of, with the place of its value in the record.
PARTS = (("Handling", 0), ("Brakes", 5), ("Tire type", 2), ("Tire pressure", 1), ("Front suspension", 3), ("Rear suspension", 4))
LEAGUE_RACES = (4, 5, 6, 7)
SCORE_MODES = (1, 0, 2)         # arcade, championship, time attack
# Parts of the original picture that are worth showing: left, top, width, height.
PHOTO, MAP, CAR, WHOLE = (248, 132, 361, 256), (0, 96, 430, 304), (200, 78, 440, 311), (0, 0, 640, 480)
PAUSE = ("Resume", "Restart", "CD player", "Exit")

CHOOSE, SIDEWAYS = ("up", "down", "Choose"), ("left", "right", "Choose")
SELECT, BACK = ("enter", "Select"), ("escape", "Back")
CONTINUE = ("enter", "Continue")


class Unknown(Exception):
    """The variables do not fit together: the original picture stays."""


def check(value, count):
    if not 0 <= value < count:
        raise Unknown
    return value


def clock(seconds):
    if not math.isfinite(seconds) or not 0 < seconds < NO_TIME:
        return "–:––.––"
    hundredths = int(seconds*100 + 1e-6)
    return f"{hundredths//6000}:{hundredths//100 % 60:02d}.{hundredths % 100:02d}"


def name(raw):
    text = bytes(raw).split(b"\0", 1)[0]
    return text.decode("ascii") if text and all(0x20 <= letter < 0x7F for letter in text) else "–––"


def picture():
    """A page that is not known here: the original picture as a card."""
    return dict(screen="picture", track=2, night=True)


class Menus:
    """Reads the menus of one running game."""

    def __init__(self, layout):
        self.layout = layout
        self.records = ()       # the tables that the last picture showed
        self.tidy = False       # menu_cleanup.py has taken some entries out

    def link(self, address, size=4):
        return self.layout.link(address, size)

    def ranges(self):
        fixed = ((STACK, STACK_SIZE), (BASE, BASE_SIZE), (STEPS, STEPS_SIZE), (MAIN, 8), (LETTERS, 2*LETTER_SIZE+4),
                 (PLAYER, 4), (DRIVERS, 4))
        return [(self.link(address, size), size) for address, size in fixed + tuple((at, RECORD_SIZE) for at in self.records)]

    # ---- reading --------------------------------------------------------
    def open(self, data, pointer):
        """Keep one coherent set of variables and find the menu it belongs to."""
        self.data = data
        low = self.link(STACK, STACK_SIZE)
        self.locals = pointer + WAIT_FRAME - low
        if not 28 <= self.locals <= STACK_SIZE-4:
            raise Unknown
        self.stack = data[low]
        return SCREENS.get(self.layout.to_link(struct.unpack_from("<I", self.stack, self.locals-4)[0]))

    def local(self, offset, kind="<i"):
        at = self.locals + offset
        if not 0 <= at <= STACK_SIZE-4:
            raise Unknown
        return struct.unpack_from(kind, self.stack, at)[0]

    def value(self, address, kind="<i"):
        for start, size in ((BASE, BASE_SIZE), (STEPS, STEPS_SIZE), (MAIN, 8), (LETTERS, 2*LETTER_SIZE+4), (PLAYER, 4), (DRIVERS, 4)):
            if start <= address and address+4 <= start+size:
                return struct.unpack_from(kind, self.data[self.link(start, size)], address-start)[0]
        raise Unknown

    def text(self, address, size):
        block = self.data[self.link(BASE, BASE_SIZE)]
        return name(block[address-BASE:address-BASE+size])

    def record(self, address):
        """One table of high scores, once it has been asked for."""
        self.wanted.append(address)
        return self.data.get(self.link(address, RECORD_SIZE)) if address in self.records else None

    def profile(self):
        return PROFILE + check(self.value(0x13B03C), 4)*PROFILE_SIZE

    def read(self, data, pointer):
        """The menu of this moment for the app, or None for the original picture alone."""
        self.wanted = []
        try:
            screen = self.open(data, pointer)
            menu = getattr(self, screen)() if screen else None
        except (Unknown, SnapshotError, struct.error, KeyError):
            screen = menu = None
        self.records = tuple(dict.fromkeys(self.wanted))
        return dict(screen=screen, **menu) if menu else picture()

    # ---- the menus ------------------------------------------------------
    def course(self):
        return TRACKS[check(self.value(0x13B058), len(TRACKS))]

    def main(self):
        modes = [TWO_PLAYERS if self.tidy and mode[0] == TWO_PLAYERS[0] else mode for mode in MODES]
        return dict(title="Main menu", track=self.course()[1], night=True, selected=check(self.value(MAIN), len(MODES)),
                    cards=[dict(icon=icon, text=text, note=note) for icon, text, note in modes],
                    hints=[SIDEWAYS, SELECT, BACK])

    def name(self):
        player, typed = check(self.value(0x14561C), 3), check(self.local(0x80), 4)
        letters = [chr(65+check(self.value(LETTERS+n*LETTER_SIZE), 26)) for n in range(3)]
        dialog = None
        if self.value(STEPS) == -1:
            dialog = dict(text="Exit Screamer Rally?", options=["Yes", "No"], selected=check(self.local(0x78), 2))
        return dict(title=f"Player {player}" if player else "Your name", track=self.course()[1], night=True,
                    grid=dict(cursor=check(self.local(0x7C), 28), letters=letters, typed=typed), dialog=dialog,
                    hints=[("arrows", "Choose"), ("enter", "Take over"), ("letters", "Type")])

    def records_of(self, mode, course, laps):
        """The best time and the best lap on a course."""
        best = []
        for label, at in (("Best time, " + LAPS[laps], TOTAL_TIMES + mode*0x20D0 + course*0x4B0 + laps*RECORD_SIZE),
                          ("Best lap", LAP_TIMES + mode*0x834 + course*RECORD_SIZE)):
            table = self.record(at)
            seconds = struct.unpack_from("<f", table)[0] if table else 0.
            best.append(dict(label=label, value=clock(seconds) if table else "", note=name(table[60:64]) if 0 < seconds < NO_TIME else None))
        return best

    def course_facts(self, course, mode=None, laps=None):
        facts = [dict(label="Surface", value=course[2]), dict(label="Difficulty", stars=course[3])]
        return facts + (self.records_of(mode, course[1], laps) if mode is not None else [])

    def track_list(self, unlocked):
        chosen = self.value(0x13B058)
        check(unlocked-1, len(TRACKS))
        return dict(rows=[dict(text=course[0], locked=n >= unlocked) for n, course in enumerate(TRACKS)],
                    selected=check(chosen, unlocked), track=TRACKS[chosen][1], night=False)

    def laps(self):
        return check(self.value(0x13B07C), len(LAPS))

    def tracks(self):
        return dict(title="Track", over="Arcade", **self.track_list(self.local(0xD0)),
                    facts=self.course_facts(self.course(), 1, self.laps()), picture=PHOTO,
                    hints=[CHOOSE, SELECT, BACK])

    def trial(self):
        return dict(title="Track", over="Time attack", **self.track_list(self.value(0x13B060)+3),
                    facts=self.course_facts(self.course(), 2, 1), picture=MAP, across=True, hints=[SIDEWAYS, SELECT, BACK])

    def car_list(self, chosen):
        count = check(self.value(self.profile()+4), 2) + 4
        return dict(rows=[dict(text=car[0], locked=n >= count) for n, car in enumerate(CARS)], selected=check(chosen, count))

    @staticmethod
    def car_facts(car):
        return [dict(label="Top speed", value=f"{CARS[car][1]} km/h"), dict(label="Drive", value=CARS[car][2])]

    def cars(self):
        chosen, backdrop = self.local(0x17C), dict(track=self.course()[1], night=False)
        listed = self.car_list(chosen)
        if self.value(STEPS):
            return dict(title="Transmission", over=CARS[chosen][0], rows=[dict(text="Automatic"), dict(text="Manual")],
                        selected=check(self.value(0x13B048), 2), stage=chosen, picture=CAR,
                        facts=self.car_facts(chosen), hints=[CHOOSE, SELECT, BACK], **backdrop)
        return dict(title="Car", over="Arcade", stage=chosen, picture=CAR, facts=self.car_facts(chosen),
                    hints=[CHOOSE, SELECT, BACK], **listed, **backdrop)

    def settings(self):
        rows = [dict(text=label, value=choices[check(self.value(0x13B074+4*n), len(choices))]) for n, (label, choices) in enumerate(SETTINGS)]
        rows.append(dict(text="High scores", value="Show"))
        chosen = check(self.local(8), len(rows))
        if self.tidy:
            del rows[DETAIL_LEVEL]
            chosen -= chosen > DETAIL_LEVEL
        return dict(title="Settings", track=self.course()[1], night=True, rows=rows, selected=chosen, hints=[CHOOSE, ("enter", "Change"), BACK])

    def scores(self):
        kind, mode, laps, place = (check(self.value(0x13B094+4*n), count) for n, count in enumerate((2, 3, 4, 7)))
        field, row = check(self.local(0xD8), 5), check(self.local(0x110), SCORES)
        course = TRACKS[place][1]
        table = self.record(LAP_TIMES + SCORE_MODES[mode]*0x834 + course*RECORD_SIZE if kind else
                            TOTAL_TIMES + SCORE_MODES[mode]*0x20D0 + course*0x4B0 + laps*RECORD_SIZE)
        entries, replay = [], False
        for n in range(SCORES if table else 0):
            seconds, car = struct.unpack_from("<f", table, 4*n)[0], struct.unpack_from("<I", table, 0xF0+4*n)[0]
            driven = math.isfinite(seconds) and 0 < seconds < NO_TIME
            entries.append([str(n+1), name(table[0x3C+4*n:0x40+4*n]) if driven else "–", CARS[car][0] if driven and car < len(CARS) else "–",
                            clock(seconds)])
            replay = replay or n == row and struct.unpack_from("<I", table, 0x78+4*n)[0] != 0
        fields = [("Total time", "Lap time")[kind], ("Arcade", "Championship", "Time attack")[mode],
                  "Every distance" if kind else LAPS[laps], TRACKS[place][0], "Replay"]
        return dict(title="High scores", track=course, night=True, choices=[dict(text=text, locked=n == 4 and not replay) for n, text in enumerate(fields)],
                    choice=field, table=dict(rows=entries, selected=row),
                    hints=[SIDEWAYS, ("enter", "Change"), ("up", "down", "Scroll"), BACK])

    def leagues(self):
        chosen, unlocked = self.value(0x13B05C), check(self.value(0x13B064), 4) + 1
        check(chosen, unlocked)
        races = [course[0] for course in TRACKS[:LEAGUE_RACES[chosen]]]
        return dict(title="League", over="Championship", track=TRACKS[LEAGUE_RACES[chosen]-1][1], night=False,
                    rows=[dict(text=f"League {n+1}", locked=n >= unlocked) for n in range(4)], selected=chosen,
                    facts=[dict(label=f"Race {n+1}", value=text) for n, text in enumerate(races)], hints=[CHOOSE, SELECT, BACK])

    def league(self):
        chosen = check(self.value(0x13B05C), 4)
        return chosen, check(self.value(0x13B068), LEAGUE_RACES[chosen]+1)

    def league_race(self):
        chosen, race = self.league()
        course = TRACKS[check(race, LEAGUE_RACES[chosen])]
        dialog = None
        if self.value(STEPS):
            dialog = dict(text="Leave the league?", options=["Yes", "No"], selected=check(self.local(-20), 2))
        return dict(title=course[0], over=f"League {chosen+1}, race {race+1} of {LEAGUE_RACES[chosen]}", track=course[1], night=False,
                    facts=self.course_facts(course), picture=MAP, dialog=dialog, hints=[CONTINUE, ("escape", "Leave")])

    def league_report(self):
        (chosen, race), page = self.league(), check(self.value(STEPS), 3)
        course, over = TRACKS[min(race, LEAGUE_RACES[chosen])-1 if race else 0], f"League {chosen+1}"
        if page:
            return dict(title="Congratulations" if page == 1 else "Better luck next time", over=over, track=course[1], night=False,
                        picture=WHOLE, hints=[CONTINUE])
        rows, own = [], None
        for n in range(check(self.value(DRIVERS)-1, 8)+1):
            points, driver = self.local(0x140+8*n), check(self.local(0x144+8*n), 6)
            if driver == self.value(PLAYER):
                own = n
            rows.append([str(n+1), self.text(DRIVER_NAMES+12*driver, 12), "", str(points)])
        left = LEAGUE_RACES[chosen]-race
        return dict(title="Standings", over=f"{over}, {race} of {LEAGUE_RACES[chosen]} races", track=course[1], night=False,
                    table=dict(rows=rows, selected=own),
                    facts=[dict(label="Next race", value=TRACKS[race][0])] if left > 0 else [], hints=[CONTINUE])

    def setup(self, car, number):
        """The six values of a car's own setup, as the original counts them."""
        at = PROFILE + self.value(0x13B03C)*PROFILE_SIZE + 8 + car*SETUP_SIZE + (number-1)*24
        return self.parts([self.value(at+4*n) for n in range(6)])

    @staticmethod
    def parts(values):
        shown = []
        for label, place in PARTS:
            number = check(values[place], 3 if place == 2 else 5)
            shown.append(dict(label=label, value=chr(65+number) if place == 2 else str(number+1), level=None if place == 2 else (number+1)/5))
        return shown

    def garage(self):
        step, kind = check(self.value(0x145600), 3), self.value(0x145608)
        car = check(self.value(self.profile()), len(CARS))
        number, trial = check(self.value(0x145488), 5) if car < 4 else 0, kind == 2
        over = "Time attack" if trial else "Championship"
        common = dict(track=self.course()[1] if trial else TRACKS[min(self.league()[1], 6)][1], night=False, stage=car)
        facts = self.car_facts(car)
        if step == 0:
            return dict(title="Car", over=over, facts=facts, across=True, hints=[SIDEWAYS, SELECT, BACK], **self.car_list(car), **common)
        if number:
            facts = self.setup(car, number)
        if step == 1:
            return dict(title="Setup", over=CARS[car][0], rows=[dict(text=text) for text in SETUPS], selected=number, facts=facts,
                        hints=[CHOOSE, SELECT, BACK], **common)
        actions = (["3 laps", "Free run"] if trial else ["Race"]) + (["Change setup"] if number or not trial and car < 4 else [])
        return dict(title=CARS[car][0], over=over, choices=[dict(text=text) for text in actions], choice=check(self.local(0x17C), len(actions)),
                    facts=facts, hints=[SIDEWAYS, SELECT, BACK], **common)

    def tuning(self):
        row, editing = check(self.local(0x154), 8), self.value(STEPS) != 0
        values = [self.local(0x100+4*n) for n in range(6)]
        if editing:
            values[PARTS[check(row, 6)][1]] = self.local(0x150)
        car, trial = check(self.value(self.profile()), len(CARS)), self.value(0x145608) == 2
        number = self.value(0x145614)
        return dict(title="Setup", over=f"{CARS[car][0]}, {SETUPS[check(number, 4)+1]}", track=self.course()[1] if trial else TRACKS[min(self.league()[1], 6)][1],
                    night=False, stage=car, tiles=self.parts(values) + [dict(label="", value="Save"), dict(label="", value="Back")], tile=row, editing=editing,
                    hints=[("left", "right", "Change"), ("enter", "Done")] if editing else [("arrows", "Choose"), ("enter", "Change"), BACK])

    def multiplayer(self):
        if self.tidy or self.value(STEPS):
            return None         # it is only passed on the way to the names
        return dict(title="Multiplayer", track=self.course()[1], night=True, selected=check(self.local(-28), 3),
                    rows=[dict(text="Split screen"), dict(text="Network game"), dict(text="Serial cable")], hints=[CHOOSE, SELECT, BACK])


# ---- between menus and race ------------------------------------------------
# Loading and the pause of a race do not wait for frames. These few words are
# read without that, and only count when they agree with each other.
def idle_ranges(layout):
    return [(layout.link(address, size), size) for address, size in
            ((OUTER, 4), (PAUSE_LOCALS, PAUSE_RETURN+4-PAUSE_LOCALS), (RACE_STATE, 4), (0x13B058, 4))]


def idle(layout, data):
    """What the game does while it does not finish frames: "loading", a pause, or None."""
    word = lambda address: struct.unpack("<I", data[layout.link(address, 4)])[0]
    try:
        if layout.to_link(word(OUTER)) != RACE_LOOP:
            return None
    except SnapshotError:
        return None
    try:
        block = data[layout.link(PAUSE_LOCALS, PAUSE_RETURN+4-PAUSE_LOCALS)]
        here = struct.unpack_from("<I", block, PAUSE_RETURN-PAUSE_LOCALS)[0]
        if word(RACE_STATE) & QUIET and layout.to_link(here) == PAUSE_RETURN_TO:
            items, (count, selected) = struct.unpack_from("<4I", block), struct.unpack_from("<2I", block, 0x44)
            items = items[:count]
            if 1 <= count <= 4 and selected < count and list(items) == sorted(set(items)) and items[-1] < len(PAUSE):
                return dict(screen="pause", title="Pause", rows=[dict(text=PAUSE[item]) for item in items], selected=selected,
                            hints=[CHOOSE, SELECT])
    except SnapshotError:
        pass
    return "loading"


def loading(menu):
    """The page between a menu and its race."""
    track = menu.get("track", 2) if menu else 2
    course = next((course for course in TRACKS if course[1] == track), TRACKS[0])
    return dict(screen="loading", title=course[0], over="Loading", track=track, night=False)
