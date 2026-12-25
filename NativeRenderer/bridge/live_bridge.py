#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Runs the original for the app, and stands between the two.

The original goes on unseen in its emulated computer (engine.py). After every step
this program reads where everything is and which menu is open (game_feed.py), and
tells the app in one message. The app draws it, and sends back which keys are down.

When a race begins, the emulated computer stands still until the app has the race
on the screen. Then the countdown starts, and nobody misses any of it.
"""
import argparse
import json
import os
from pathlib import Path
import signal
import sys
import threading
import time
import uuid

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Conditions"))

import german
import library
import menu_state
import race_hud
import saved_game
from channel import Channel
from clock_shared import now_ns
from engine import Engine
from game_feed import Feed
from input_lease import Input, Keyboard
from live_api import LiveAPI, NotReady

SCHEMA = "screamer-rally/1"
TURN = .01                      # seconds between two looks at the game, when it does not say by itself that a step is done
HEARTBEAT = .05                 # between two messages without anything new
FILE_EVERY = 1.                 # between two states in the file, once the app gets them directly
HOLD, HOLD_AGAIN = 12., 4.      # how long a race waits for the app at most, and when that is said once more
LIBRARY_PATIENCE = 90.          # and for its course, if that still has to be read
LEAVES, RESUMES = .15, 2.       # without a finished step after a pause, something else is loading: at once, or only if the race should go on
RESULT_ENDS = .6                # the same after a result
FIRST_STEPS = .3                # seconds of a race in which it may still lack its instruments
SAVE_EVERY = 2.                 # between two looks at names, settings and times, in the menus
START_PATIENCE = 60.            # for the original to begin


def atomic_bytes(path, data):
    path = Path(path)
    temporary = path.with_name(f".{path.name}.{os.getpid()}-{threading.get_ident()}.tmp")
    temporary.write_bytes(data)
    os.replace(temporary, path)


class Shelf:
    """Puts the newest state into its file on a thread of its own: a disk can take
    its time, and the next step of the game comes in thirty milliseconds."""

    def __init__(self, path):
        self.path, self.data, self.ready, self.done = path, None, threading.Condition(), False
        self.thread = threading.Thread(target=self.work, name="rally-shelf", daemon=True)
        self.thread.start()

    def put(self, data):
        with self.ready:
            self.data = data
            self.ready.notify()

    def work(self):
        while True:
            with self.ready:
                self.ready.wait_for(lambda: self.done or self.data is not None)
                if self.data is None:
                    return
                data, self.data = self.data, None
            try:
                atomic_bytes(self.path, data)
            except OSError:
                pass            # the app has this state already

    def close(self):
        with self.ready:
            self.done = True
            self.ready.notify()
        self.thread.join(timeout=1)


class Library:
    """The courses and cars for the app. The one inside the app is complete. Without it, or
    with one of another version, a new one is built beside the game's data."""

    def __init__(self, ready, own, game_root):
        self.building, self.problem = None, None
        self.path = next((path for path in (ready, own) if path and library.current(path, game_root)), None)
        if not self.path:
            self.path = own
            try:
                self.building = library.Building(game_root, own)
            except (OSError, ValueError) as error:
                self.problem = str(error)

    def step(self, track):
        if self.building and self.building.step(track):
            self.building = None
        elif self.building and self.building.error:
            self.problem = self.building.error

    def has(self, track):
        """Whether everything for a race on this course is there."""
        return not self.problem and (not self.building or self.building.has(library.MODELS) and self.building.has(track))

    def stop(self):
        if self.building:
            self.building.stop()


class Session:
    def __init__(self, args):
        self.args, self.epoch, self.seq, self.stop = args, uuid.uuid4().hex, 0, False
        folder = args.session_dir
        self.engine = Engine(args.engine, args.content, args.data_dir, folder, not args.silent)
        self.api = self.keyboard = self.feed = None
        self.input, self.pressed = Input(folder/"input.json", self.epoch), threading.Event()
        self.library = None
        self.page, self.track, self.night = None, None, False
        self.race, self.step, self.left, self.finished = None, None, None, 0
        self.held_since, self.looked, self.saved, self.saved_at = None, 0, None, 0
        self.error, self.logged = None, None
        self.channel = Channel(args.channel, self.receive) if args.channel else None
        self.shelf = Shelf(folder/"state.json")
        self.new, self.published, self.filed = True, float("-inf"), float("-inf")

    def start(self):
        self.engine.start()
        self.api, self.keyboard = LiveAPI(self.engine.address), Keyboard(LiveAPI(self.engine.address))
        self.library = Library(self.args.content/"library", self.args.data_dir/"Library", self.args.content/"game/SR")

    # ---- the app ------------------------------------------------------------
    def receive(self, message):
        """The app's keys, the moment they change."""
        self.input.accept(message)
        self.pressed.set()

    def press(self):
        """Hand the keys on, on a thread of their own."""
        try:
            while not self.stop:
                try:
                    self.keyboard.send(self.input.keys())
                except (OSError, ValueError):
                    pass        # the engine is not there yet, or not any more
                self.pressed.wait(TURN)
                self.pressed.clear()
        finally:
            try:
                self.keyboard.send(set(), force=True)
            except (OSError, ValueError):
                pass

    def state(self):
        now, menu, race = now_ns(), self.page, None
        if self.race and self.step:
            race = {"id": self.race, **self.step["race"]}
            menu = self.step["menu"]
            if menu and len(race["huds"]) == 2:
                race["huds"] = race_hud.behind_pause(race["huds"])
        if menu and self.input.language == "de":
            menu = german.page(menu)
        return {"schema": SCHEMA, "epoch": self.epoch, "seq": self.seq, "published_monotonic_ns": now,
                "sample_monotonic_ns": self.step["taken"] if race else now, "running": not self.stop,
                "library": str(self.library.path) if self.library and self.track is not None and self.library.has(self.track) else None,
                "track": self.track, "night": self.night, "menu": menu, "race": race, "held": self.held_since is not None,
                "error": self.error or self.library and self.library.problem}

    def publish(self, now):
        """Everything new at once, and otherwise a sign of life now and then."""
        if not self.new and now-self.published < HEARTBEAT:
            return
        self.new, self.published, self.seq = False, now, self.seq+1
        data = json.dumps(self.state(), separators=(",", ":"), allow_nan=False).encode()
        sent = self.channel and self.channel.send(data)
        # The file is there for the first moments, and for whoever looks at a session from outside.
        if not sent or now-self.filed >= FILE_EVERY:
            self.filed = now
            self.shelf.put(data)

    # ---- the game -----------------------------------------------------------
    def find_game(self, now):
        """The original needs a moment before all of it is in the memory."""
        if now-self.looked < .1:
            return
        self.looked = now
        layout = self.engine.find_program(self.api)
        if layout:
            self.feed = Feed(self.api, layout)
            print(f"The game is there after {now-self.begun:.1f} seconds", flush=True)
        elif now-self.begun > START_PATIENCE:
            raise RuntimeError("The game does not begin")

    def save(self):
        """Names, settings and times go into the player's file as soon as they change."""
        self.saved_at = time.monotonic()
        block = self.api.read(self.feed.layout.link(saved_game.ADDRESS, saved_game.SIZE), saved_game.SIZE)
        if block == self.saved or not saved_game.has_name(block):
            return
        if self.saved is not None:          # the first look is what the game itself has just read
            saved_game.write(self.engine.game, block)
        self.saved = block

    def hold(self, seconds):
        """Let the emulated computer stand still between two steps, or go on."""
        held = self.api.hold(seconds)
        self.held_since = time.monotonic() if seconds else None
        return held

    def begin(self, step):
        """A race has made its first step. Look at it closely while it stands still."""
        until = time.monotonic()+.3
        try:
            while not self.hold(HOLD):
                if time.monotonic() > until:
                    raise NotReady("The game does not stand still")
                time.sleep(.001)
            self.feed.capture(step)
            step = self.feed.read(held=True)
            if not step["race"] or not step["race"]["huds"] and step["clock"] < FIRST_STEPS:
                raise NotReady("The race is not complete yet")
        except BaseException:
            # Not everything is in its place yet. The next step comes in a moment.
            self.feed.forget()
            self.hold(0)
            raise
        self.race = uuid.uuid4().hex
        self.track, self.night = step["track"], step["light"] == "night" and step["track"] != 6
        return step

    def leave(self):
        """The race is gone from the screen. It may still come back."""
        self.left = self.race, self.feed.roster, self.step["race"]["clock"]
        self.race = self.step = None
        self.feed.forget()

    def comes_back(self, step):
        """After a pause that took its time, the same race goes on. One that begins again starts its clock anew."""
        if not self.left or self.left[1].key != step["key"] or step["clock"] < self.left[2]:
            return False
        self.race, self.feed.roster, _ = self.left
        return True

    def wait_for_app(self, now):
        """The race goes on as soon as the app shows it."""
        waited, ready = now-self.held_since, self.library.has(self.track)
        shown = self.input.painted == self.race
        if shown or waited > (HOLD-1 if ready else LIBRARY_PATIENCE):
            print(f"The race {'was on the screen' if shown else 'did not come to the screen'} after {waited*1000:.0f} ms", flush=True)
            self.hold(0)
        elif waited > HOLD_AGAIN and not ready:
            self.api.hold(HOLD)
            time.sleep(TURN)
        else:
            time.sleep(.004)

    def take(self, step):
        """Something new from the game."""
        self.finished, self.new = time.monotonic(), True
        if step["phase"] == "race":
            if self.race and self.step and step["clock"] < self.step["race"]["clock"]:
                self.leave()            # it has begun again, or this is its replay
            if not self.feed.roster and not self.comes_back(step):
                step = self.begin(step)
            self.left = None
            if step["race"]:
                self.step = step
            return
        if self.race and self.step:
            self.leave()
        self.left = None
        page = step["menu"]
        if page:        # nothing is there on the way between two menus: the last one stays
            self.page, self.track, self.night = page, page["track"], False
            if self.finished-self.saved_at > SAVE_EVERY:
                self.save()

    def idle(self):
        """Without finished steps: a race that is paused, one that is loading, or the way between two menus."""
        what, gone = self.feed.idle(), time.monotonic()-self.finished
        if self.race and self.step:
            menu = self.step["menu"]
            if isinstance(what, dict):
                self.step, self.finished, self.new = dict(self.step, menu=what), time.monotonic(), True
            elif menu and gone > self.patience(menu):
                self.leave()
                self.page, self.new = menu_state.loading(self.track), True
        elif what == "loading" and self.page and self.page["screen"] != "loading":
            self.page, self.new = menu_state.loading(self.track), True

    @staticmethod
    def patience(menu):
        """How long a race may stand still after a page before that means something else."""
        if menu["screen"] != "pause":
            return RESULT_ENDS
        return RESUMES if menu["selected"] == 0 else LEAVES

    def turn(self, now):
        self.error = None
        try:
            if not self.feed:
                self.find_game(now)
                time.sleep(TURN)
            elif self.held_since is not None:
                self.wait_for_app(now)
            else:
                self.take(self.feed.read())
        except NotReady:
            try:
                if self.feed and self.held_since is None:
                    self.idle()
            except (OSError, ValueError, KeyError, TypeError):
                pass            # only a nicer picture was at stake
        except (OSError, ValueError, KeyError, TypeError) as error:
            if not self.feed:   # the engine opens its connection only when it is ready
                time.sleep(TURN)
                return
            self.error = str(error) or type(error).__name__
            if self.error != self.logged:
                self.logged = self.error
                print(self.error, flush=True)
            time.sleep(TURN)

    def wanted(self, now):
        """Whether there is still a game, and somebody who plays it."""
        if self.stop or not self.engine.running() or self.args.seconds and now-self.begun >= self.args.seconds:
            return False
        try:
            os.kill(self.args.parent_pid, 0)
        except ProcessLookupError:
            return False
        return True

    def run(self):
        """Returns what went wrong, if anything."""
        self.begun = time.monotonic()
        self.publish(self.begun)        # the app shows its first page right away
        problem, keys = None, None
        try:
            self.start()
            keys = threading.Thread(target=self.press, name="rally-keys", daemon=True)
            keys.start()
            while self.wanted(time.monotonic()):
                self.library.step(self.track)
                self.turn(time.monotonic())
                self.publish(time.monotonic())
            if not self.stop and self.engine.process.poll():
                problem = f"The game ended by itself ({self.engine.process.returncode})"
        except (OSError, ValueError, RuntimeError) as error:
            problem = str(error)
        finally:
            self.close(keys)
            self.error = problem
            self.publish(float("inf"))
            self.shelf.close()
            if self.channel:
                self.channel.close()
        return problem

    def close(self, keys):
        """The player has left: put everything in its place, and end the original."""
        self.stop = True
        self.pressed.set()
        if keys:
            keys.join(timeout=1)
        if self.feed and self.engine.running():
            try:
                if self.held_since is not None:
                    self.hold(0)
                self.save()
            except (OSError, ValueError) as error:
                print(f"Names and times stay as they were: {error}", flush=True)
        self.engine.stop()
        if self.library:
            self.library.stop()


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--engine", type=Path, required=True, help="DOSBox Staging with the changes of Tools/Engine")
    parser.add_argument("--content", type=Path, required=True, help="The folder with game/SR, game/cd and library")
    parser.add_argument("--data-dir", type=Path, required=True, help="Where the player's own copy of the game is kept, with names and times")
    parser.add_argument("--session-dir", type=Path, required=True, help="For the notes of this run, and for the files that app and bridge share")
    parser.add_argument("--parent-pid", type=int, required=True, help="Everything ends with this process")
    parser.add_argument("--channel", help="A socket of the app. Without one, both sides use the files alone")
    parser.add_argument("--silent", action="store_true", help="No sound")
    parser.add_argument("--seconds", type=float, default=0, help="0 runs until the app or the player ends it")
    args = parser.parse_args()
    args.session_dir.mkdir(parents=True, exist_ok=True)
    session = Session(args)

    def stop(*_):
        session.stop = True
    signal.signal(signal.SIGTERM, stop)
    signal.signal(signal.SIGINT, stop)
    problem = session.run()
    if problem:
        print(problem, file=sys.stderr, flush=True)
    return 1 if problem else 0


if __name__ == "__main__":
    raise SystemExit(main())
