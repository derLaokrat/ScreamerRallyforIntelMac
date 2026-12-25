# SPDX-License-Identifier: GPL-3.0-only
"""One finished step of the game after another, read from the emulated memory.

The game waits between two steps, always in the same few instructions. There the
engine hands over everything that is asked for at once, so nothing is half old
and half new. Who called the wait tells a menu from a race.
"""
import math
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Conditions"))
import live_parts
import menu_state
import race_hud
import race_result
from clock_shared import now_ns
from game_scene import MOST_ENTRIES, SCENE, camera, projection, read_things, rotation
from guest_memory import RAM_SIZE, Memory, SnapshotError
from live_api import NotReady, sample_time_ns
from live_effects import EffectsSceneChanged, LiveEffects

WAIT, WAIT_CODE, WAITS_FOR = 0x504DC, bytes.fromhex("83f8037cf658c3"), 0x50512
RACE_CALLER, MENU_CALLER = 0x4F793, 0x4F6F1
CLOCKS, SETUP, FLAGS = 0x1469D0, 0x1435BC, 0x1436DC         # number of cars, course, light, detail; what kind of race
MIRROR_ON, ANIMATION_CLOCK, MODELS = 0x131488, 0x1473A0, 0x147390
CARS, CAR_SIZE, MOST_CARS = 0x1296C8, 0xCC8, 8
BODY, SHADOW = 0xBF0, 0xBF8                                 # of a car, as entries of the scene
# The views: the main one, player two, the mirror. Each has a height in rows, a
# place and angles, the car that it follows, some options and a mode.
VIEWS = 0x1296BC
HEIGHT, PLACE, FOLLOWED, OPTIONS, MODE = 0x1C, 0xA64, 0xADC, 0xAE0, 0xAE4
VIEW_BLOCK = MODE+4-PLACE
ROWS, HALF, MIRROR_ROWS = 400, 0x20, 70
BESIDE, INSIDE = 1, (2, 5)                                  # a camera beside the course; those that leave out their own car
SPLIT_SCREEN = race_hud.SPLIT_SCREEN
NIGHT, FOG = 1, 2
LIGHTS = ("day", "night", "fog")


class Gone(NotReady):
    """What was known about this race is no longer true."""


class Roster:
    """Who takes part in a race, and where all that is in the memory. True until the race is over."""

    def __init__(self, memory, layout, step):
        cars = [thing for thing in read_things(memory) if thing["name"].startswith("auto") and not thing["billboard"]]
        self.split = bool(step["flags"] & SPLIT_SCREEN)
        # Against the clock there is only the ghost, and nobody in a free run.
        wanted = step["car_count"] if self.split or step["flags"] & (race_hud.UNRANKED | race_hud.SECTORS) else 6
        if not 1+self.split <= wanted <= 6 or len(cars) != wanted:
            raise NotReady("Not all cars are there yet")
        for car in cars:
            car["car"] = int(car["name"][4])-1
            if not 0 <= car["car"] < 5:
                raise NotReady("An unknown car")
        self.layout, self.cars, self.key = layout, cars, step["key"]
        self.parts = live_parts.part_names(memory, cars, SCENE, MODELS)
        self.effects = LiveEffects(memory)
        self.lap_lengths = race_hud.lap_lengths(memory)
        self.scene, self.scene_size = layout.link(SCENE, 4), (max(car["entry"] for car in cars)+1)*28
        self.bodies = {car["entry"]: car["id"] for car in cars}
        slots = [memory.link(VIEWS+4*n, 4) for n in range(3)]
        self.main, second, mirror = (memory.pointer(slot) for slot in slots)
        good = lambda view: 0x1000 <= view and memory.readable(view, MODE+4)
        if not good(self.main):
            raise NotReady("The camera is not ready")
        self.second = second if self.split and good(second) and abs(second-self.main) >= MODE+4 else None
        self.mirror = mirror if not self.split and good(mirror) and mirror != self.main else None
        if self.split and not self.second:
            raise NotReady("The second camera is not ready")

    def ranges(self):
        views = [view for view in (self.main, self.second, self.mirror) if view]
        return ([(self.scene, self.scene_size)] + [item for view in views for item in ((view+HEIGHT, 4), (view+PLACE, VIEW_BLOCK))]
                + [(car["address"], live_parts.ROOT_SIZE+live_parts.PART_SIZE*len(self.parts[car["id"]])) for car in self.cars] + self.effects.ranges())

    def view(self, data, address):
        """Rows, camera, the hidden things and the mode of one view."""
        raw = data[address+PLACE]
        angles, place = struct.unpack_from("<3i", raw), struct.unpack_from("<3i", raw, 12)
        followed, options, mode = struct.unpack_from("<3I", raw, FOLLOWED-PLACE)
        if any(abs(angle) > 2048*1024 for angle in angles) or mode > 6:
            raise NotReady("The camera is changing")
        return dict(rows=struct.unpack("<I", data[address+HEIGHT])[0], angles=angles, place=place, mode=mode, options=options,
                    hidden=self.own(data, followed) if mode in INSIDE else [])

    def own(self, data, followed):
        """The car that a view follows, with its shadow."""
        pool = self.layout.link(CARS, 4)
        number, rest = divmod(followed-pool, CAR_SIZE)
        if rest or not 0 <= number < MOST_CARS:
            raise NotReady("The camera follows nobody")
        body, _, shadow = struct.unpack_from("<3I", data[pool], number*CAR_SIZE+BODY)
        if body not in self.bodies:
            raise Gone("The camera follows another car")
        return [self.bodies[body], *self.effects.shadows.get(shadow, ())]

    def step(self, data, flags, mirror_on):
        """Where everything is, and who looks at it."""
        table, things = data[self.scene], []
        for car in self.cars:
            name, there, parts, slot = struct.unpack_from("<8s4xII4xI", table, car["entry"]*28)
            raw = data[car["address"]]
            model, bits = struct.unpack_from("<2I", raw)
            if (there != car["address"] or parts != there+live_parts.ROOT_SIZE or slot == 0xFFFFFFFF or model != car["model"] or bits & 0x8000
                    or name.split(b"\0")[0] != car["name"].encode()):
                raise Gone("Another car stands at this place")
            place, angles = struct.unpack_from("<3i", raw, 8), struct.unpack_from("<3i", raw, 20)
            things.append({"id": car["id"], "car": car["car"], "position": list(place), "rotation": rotation([angle % 2048 for angle in angles]),
                           **live_parts.pose_fields(raw, self.parts[car["id"]])})
        try:
            things += self.effects.poses(data)
            # The ghost drives along only when there is a lap to compare with.
            absent = self.effects.switched_off(data, self.cars)
        except EffectsSceneChanged as error:
            raise Gone("Other effects than at the start") from error
        main = self.view(data, self.main)
        race = {"camera": camera(main["place"], main["angles"]), "camera_mode": main["mode"], "hidden": [*main["hidden"], *absent], "things": things}
        if self.second:
            second = self.view(data, self.second)
            if main["rows"] != ROWS or second["rows"] != ROWS or not main["options"] & second["options"] & HALF:
                raise NotReady("The screen is not divided yet")
            # Each half has 198 of the 400 rows, and one line between them.
            half = projection(ROWS//2-2, 240)
            race["camera"]["projection"] = half
            race["second"] = {**camera(second["place"], second["angles"], half), "camera_mode": second["mode"], "hidden": [*second["hidden"], *absent]}
        elif self.mirror and mirror_on and main["mode"] != BESIDE and not flags & SPLIT_SCREEN:
            rear = self.view(data, self.mirror)
            if rear["rows"] == MIRROR_ROWS and rear["mode"] == 5:
                race["mirror"] = {**camera(rear["place"], rear["angles"], projection(MIRROR_ROWS, MIRROR_ROWS, 128., 45.)), "camera_mode": 5,
                                  "hidden": [*rear["hidden"], *absent]}
        return race


class Feed:
    def __init__(self, api, layout):
        self.api, self.layout = api, layout
        self.menus, self.results = menu_state.Menus(layout), race_result.Results(layout)
        self.wait = layout.link(WAIT, 13)
        self.fixed = {name: (layout.link(address, 4), size) for name, address, size in (
            ("waits_for", WAITS_FOR, 4), ("clocks", CLOCKS, 8), ("setup", SETUP, 16), ("flags", FLAGS, 4), ("mirror_on", MIRROR_ON, 4),
            ("animation", ANIMATION_CLOCK, 4), ("cars", CARS, MOST_CARS*CAR_SIZE), ("models", MODELS, 4), ("views", VIEWS, 8))}
        self.roster, self.duel = None, race_hud.Duel()
        self.phase = self.clocks = None

    def forget(self):
        self.roster = None
        self.duel.restart()

    def ranges(self):
        ranges = [(self.wait, 13), *self.fixed.values(), *race_hud.ranges(self.layout),
                  *(self.results.ranges() if self.phase == "race" else self.menus.ranges())]
        if self.roster:
            ranges += self.roster.ranges()
        # Two readers may start at the same address. The longer range serves both.
        longest = {}
        for address, size in ranges:
            longest[address] = max(size, longest.get(address, 0))
        return list(longest.items())

    def read(self, held=False):
        """The next finished step, or the one at which the game stands still."""
        before, ranges = now_ns(), self.ranges()
        if held:
            data, info = self.api.batch(ranges, self.wait, when="held")
        else:
            known = (self.fixed["clocks"][0], self.clocks) if self.phase == "race" and self.clocks else None
            data, info = self.api.batch(ranges, self.wait, after=known)
        taken = sample_time_ns(info, before, now_ns())
        code = data[self.wait]
        if code[:2] != b"\x50\xa1" or struct.unpack_from("<I", code, 2)[0] != self.fixed["waits_for"][0] or code[6:] != WAIT_CODE:
            raise SnapshotError("The game waits in another way than it should")
        word = lambda name: struct.unpack_from("<I", data[self.fixed[name][0]])[0]
        caller, flags = self.layout.to_link(info["caller"]), word("flags")
        phase = {RACE_CALLER: "race", MENU_CALLER: "menu"}.get(caller, "loading")
        last, self.phase = self.phase, phase
        clocks = data[self.fixed["clocks"][0]]
        clock = struct.unpack_from("<f", clocks)[0]
        if not math.isfinite(clock):
            raise SnapshotError("The clock of the game has no time")
        self.clocks = clocks
        count, track, light, detail = struct.unpack_from("<4I", data[self.fixed["setup"][0]])
        step = dict(phase=phase, taken=taken, flags=flags, clock=clock, car_count=count, track=track if track < 7 else None,
                    light=LIGHTS[light] if light < 3 else "day", menu=None, race=None,
                    key=(track, light, detail, count, word("models"), *struct.unpack_from("<2I", data[self.fixed["views"][0]])[:2 if flags & SPLIT_SCREEN else 1]))
        if phase == "menu":
            if last == "race":
                raise NotReady("The variables of the menus come with the next step")
            step["menu"] = self.menus.read(data, info["stack"])
        elif phase == "race" and self.roster:
            if last != "race":
                raise NotReady("The variables of the race come with the next step")
            if self.roster.key != step["key"]:
                self.forget()
                raise Gone("Another race")
            try:
                step["race"] = self.race(data, step)
            except Gone:
                self.forget()
                raise
        return step

    def race(self, data, step):
        roster, flags, count = self.roster, step["flags"], step["car_count"]
        cars = data[self.fixed["cars"][0]]
        race = roster.step(data, flags, struct.unpack("<I", data[self.fixed["mirror_on"][0]])[0] != 0)
        race["animation_clock"] = struct.unpack("<I", data[self.fixed["animation"][0]])[0] & 0xFFFF
        race["clock"], race["light"] = step["clock"], step["light"]
        # After the finish the results take the place of the instruments.
        step["menu"] = self.results.read(data, cars, count, flags)
        if step["menu"]:
            race["huds"] = []
        elif roster.split:
            race["huds"] = race_hud.pair(self.layout, data, cars, count, flags, roster.lap_lengths, self.duel) or []
        else:
            figures = race_hud.read(self.layout, data, cars, count, flags, race["camera_mode"], roster.lap_lengths)
            race["huds"] = [figures] if figures else []
        return race

    def capture(self, step):
        """Look through the whole memory once, for a race that begins. The game stands still meanwhile."""
        data, _ = self.api.batch([(0, RAM_SIZE)], self.wait, when="held", full=True)
        self.roster = Roster(Memory(data[0], self.layout), self.layout, step)
        self.duel.restart()

    def idle(self):
        """Loading and pausing finish no steps, but a few words tell them apart."""
        data, _ = self.api.batch(menu_state.idle_ranges(self.layout), self.wait, when="now")
        return menu_state.idle(self.layout, data)
