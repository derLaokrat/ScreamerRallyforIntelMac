# SPDX-License-Identifier: GPL-3.0-only
"""The bridge with an authored game at one end and an authored app at the other."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import struct
import tempfile
import threading
import time
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import engine
import game_program
import live_bridge
import saved_game
from guest_memory import RAM_SIZE, Layout, Memory, SnapshotError
from input_lease import SCHEMA, Input, Keyboard, canonical
from live_api import HEAD, LiveAPI, NotReady, sample_time_ns
from live_bridge import Session, Shelf, atomic_bytes


def keys(seq, held=(), counts=None, focused=True, epoch="test", **more):
    return dict(schema=SCHEMA, epoch=epoch, seq=seq, focused=focused, pressed_keys=list(held), press_counts=counts or {}, **more)


class InputTests(unittest.TestCase):
    def setUp(self):
        self.input = Input("/nowhere/input.json", "test")

    def test_a_short_tap_is_never_lost(self):
        self.input.accept(keys(1, [], {"enter": 1}), now=10)
        self.assertEqual(self.input.keys(10.05), {"enter"})
        self.assertEqual(self.input.keys(10.2), set())
        self.input.accept(keys(2, [], {"enter": 1}), now=10.3)
        self.assertEqual(self.input.keys(10.3), set())

    def test_silence_and_another_window_release_every_key(self):
        self.input.accept(keys(1, ["up", "Left"]), now=10)
        self.assertEqual(self.input.keys(10.4), {"up", "left"})
        self.assertEqual(self.input.keys(10.6), set())
        self.input.accept(keys(2, ["up"], {"up": 1}), now=11)
        self.input.accept(keys(3, ["up"], {"up": 2}, focused=False), now=11.01)
        self.assertEqual(self.input.keys(11.02), set())

    def test_what_does_not_belong_here_is_refused(self):
        for wrong in (keys(1, ["up"], epoch="another"), keys(1, ["nonsense"]), dict(keys(1), schema="screamer-input/v1"), keys("1"), {}, [], keys(1, ["up"], {"up": "x"})):
            self.input.accept(keys(1, ["down"]), now=5)
            self.input.accept(wrong, now=5)
            self.assertEqual(self.input.keys(5), set())
            self.assertTrue(self.input.error)

    def test_the_app_says_what_it_shows_and_speaks(self):
        self.input.accept(keys(1, painted="abc", language="de"), now=1)
        self.assertEqual((self.input.painted, self.input.language), ("abc", "de"))
        self.input.accept(keys(2, language="fr"), now=1)
        self.assertEqual((self.input.painted, self.input.language), ("", "en"))

    def test_the_file_serves_until_there_is_a_socket(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)/"input.json"
            files = Input(path, "test")
            self.assertEqual(files.keys(1), set())
            path.write_text(json.dumps(keys(1, ["space"])))
            self.assertEqual(files.keys(1), {"space"})
            path.write_text("{")
            self.assertEqual(files.keys(1), set())

    def test_names_of_keys(self):
        self.assertEqual([canonical(name) for name in ("Return", "ESC", "F12", "ctrl")], ["enter", "escape", "f12", "lctrl"])


class KeyboardTests(unittest.TestCase):
    def test_only_changes_are_sent_and_held_keys_renewed(self):
        sent = []
        keyboard = Keyboard(SimpleNamespace(keys=lambda wanted: sent.append(set(wanted))))
        keyboard.send(set())
        keyboard.send({"up"})
        keyboard.send({"up"})
        self.assertEqual(sent, [{"up"}])
        keyboard.sent -= 1
        keyboard.send({"up"})
        keyboard.send(set())
        keyboard.send(set())
        self.assertEqual(sent, [{"up"}, {"up"}, set()])


class LayoutTests(unittest.TestCase):
    def test_addresses_of_the_program_and_places_in_the_memory(self):
        layout = Layout([(0x20000, 0x190000, 0x1000), (0x110000, 0x300000, 0x800)])
        self.assertEqual(layout.link(0x20010, 4), 0x190010)
        self.assertEqual(layout.to_link(0x300004), 0x110004)
        for outside in (lambda: layout.link(0x20FFE, 4), lambda: layout.link(0x40000), lambda: layout.to_link(0x5000)):
            with self.assertRaises(SnapshotError):
                outside()

    def test_impossible_pieces(self):
        for pieces in ([], [(0, 0, 16), (8, 64, 16)], [(0, 0, 16), (64, 8, 16)], [(0, RAM_SIZE-8, 16)], [(0, 0, 0)]):
            with self.assertRaises(SnapshotError):
                Layout(pieces)

    def test_memory_ends(self):
        memory = Memory(struct.pack("<2i", -1, 7), None)
        self.assertEqual((memory.rd32(0), memory.i32(0), memory.pointer(4)), (0xFFFFFFFF, -1, 7))
        with self.assertRaises(SnapshotError):
            memory.rd32(6)


class ConnectionTests(unittest.TestCase):
    """With a small server in the place of the engine."""

    def setUp(self):
        self.answers, self.asked, test = [], [], self

        class Handler(BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def do_POST(self):
                test.asked.append((self.path, json.loads(self.rfile.read(int(self.headers["Content-Length"])))))
                status, body, closes = test.answers.pop(0)
                self.send_response(status)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
                self.close_connection = closes

            def log_message(self, *_):
                pass

        server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        threading.Thread(target=server.serve_forever, args=(.01,), daemon=True).start()
        self.api = LiveAPI(server.server_port, timeout=5)
        self.addCleanup(self.api.close)

    def answer(self, body, status=200, closes=False):
        self.answers.append((status, body, closes))

    def test_several_places_at_one_moment(self):
        self.answer(HEAD.pack(5, 500, 15) + b"\0\1\2\3" + b"ab")
        data, info = self.api.batch([(64, 4), (8, 2)], 0x1000, after=(64, b"\7"))
        self.assertEqual((data, info), ({64: b"\0\1\2\3", 8: b"ab"}, dict(taken=5, stack=500, caller=15)))
        self.assertEqual(self.asked, [("/api/v1/rally/read", {"when": "step", "ranges": [[64, 4], [8, 2]], "wait": 0x1000, "after": [64, "Bw=="]})])

    def test_answers_have_to_fit_the_question(self):
        for body, status, error in ((HEAD.pack(5, 500, 15) + b"\0\1\2", 200, SnapshotError), (HEAD.pack(5, 500, 15) + bytes(5), 200, SnapshotError),
                                    (b"The game is not there", 409, NotReady), (b"{}", 500, SnapshotError)):
            self.answer(body, status)
            with self.assertRaises(error):
                self.api.batch([(64, 4)], 0x1000)
        with self.assertRaises(SnapshotError):
            self.api.read(RAM_SIZE-2, 4)
        self.assertEqual(len(self.asked), 4)

    def test_a_closed_connection_is_opened_again(self):
        for closes in (True, False, True):
            self.answer(b'{"held": true}', closes=closes)
            self.assertTrue(self.api.hold(1.5))
        self.answer(b'{"ok": true}')
        self.api.keys({"up", "left"})
        self.assertEqual([body for _, body in self.asked], [{"milliseconds": 1500}]*3 + [{"down": ["left", "up"]}])

    def test_a_reading_has_a_time_of_its_own(self):
        self.assertEqual(sample_time_ns(dict(taken=15), 10, 20), 15)
        with self.assertRaises(SnapshotError):
            sample_time_ns(dict(taken=25), 10, 20)


def linear_executable():
    """A program of two pieces: the code calls something and names an address in the data."""
    page, head, table, pages, index, records, start = 64, 128, 0xB0, 0xE0, 0xE8, 0xF8, 512
    data = bytearray(start+2*page)
    struct.pack_into("<I", data, 0x3C, head)
    data[head:head+4] = b"LE\0\0"
    for offset, value in ((0x14, 2), (0x28, page), (0x40, table), (0x44, 2), (0x48, pages), (0x68, index), (0x6C, records), (0x80, start)):
        struct.pack_into("<I", data, head+offset, value)
    struct.pack_into("<6I", data, head+table, 48, 0x20000, 0, 1, 1, 0)
    struct.pack_into("<6I", data, head+table+24, 32, 0x110000, 0, 2, 1, 0)
    data[head+pages:head+pages+8] = bytes((0, 0, 1, 0, 0, 0, 2, 0))
    note = struct.pack("<BBhBH", 7, 0, 5, 2, 0x10)          # at 0x20005: 0x110010
    struct.pack_into("<3I", data, head+index, 0, len(note), len(note))
    data[head+records:head+records+len(note)] = note
    data[start:start+12] = bytes.fromhex("e811223344 00000000 909090")
    return bytes(data)


class ProgramTests(unittest.TestCase):
    def setUp(self):
        self.file = linear_executable()
        known = patch.object(game_program, "SUPPORTED_EXECUTABLES", {__import__("hashlib").sha256(self.file).hexdigest()})
        known.start()
        self.addCleanup(known.stop)
        self.program = game_program.Program(self.file)

    def test_places_and_addresses(self):
        self.assertEqual(self.program.place(0x20003), 515)
        self.assertEqual(self.program.addresses[0x20005][:2], (0x110010, 0x110000))
        with self.assertRaises(SnapshotError):
            self.program.place(0x20040)

    def test_changes_meet_exactly_what_they_expect(self):
        self.program.replace(0x20000, bytes.fromhex("e811223344"), b"\x90"*5)
        self.assertEqual(bytes(self.program.data[512:517]), b"\x90"*5)
        for address, old, new in ((0x20000, b"\xe8", b"\x90"), (0x20009, b"\x90", b"\x90\x90"), (0x20004, b"\x90\0", b"\1\1")):
            with self.assertRaises(SnapshotError):
                self.program.replace(address, old, new)

    def test_an_instruction_can_name_another_address(self):
        self.program.lead(0x20005, 0x110010, 0x110018)
        self.assertEqual({key: value[0] for key, value in self.program.read_addresses()}, {0x20005: 0x110018})
        with self.assertRaises(SnapshotError):
            self.program.lead(0x20005, 0x110020, 0x110018)

    def test_another_version_is_refused(self):
        with self.assertRaises(SnapshotError):
            game_program.Program(self.file+b"\0")


class SavedGameTests(unittest.TestCase):
    def test_there_and_back(self):
        block = bytes(range(256))*(saved_game.SIZE//256)
        self.assertEqual(saved_game.decoded(saved_game.encoded(block)), block)

    def test_first_start_and_later_ones(self):
        with tempfile.TemporaryDirectory() as folder:
            game = Path(folder)
            (game/"CONFIG").mkdir()
            self.assertFalse(saved_game.prepare(game))
            block = bytearray(saved_game.SIZE)
            saved_game.write(game, bytes(block))
            self.assertFalse(saved_game.prepare(game))          # nobody has a name yet
            block[saved_game.NAME:saved_game.NAME+3] = b"ANN"
            block[saved_game.DETAIL] = 0
            saved_game.write(game, bytes(block))
            self.assertTrue(saved_game.prepare(game))
            self.assertEqual(saved_game.decoded(saved_game.path(game).read_bytes())[saved_game.DETAIL], saved_game.BEST)
            self.assertEqual([path.name for path in (game/"CONFIG").iterdir()], ["CHOICE.DAT"])


class EngineTests(unittest.TestCase):
    def test_only_the_last_sessions_stay(self):
        with tempfile.TemporaryDirectory() as folder:
            sessions = Path(folder)/"Sessions"
            names = [f"0000000{n}-0000-4000-8000-000000000000" for n in range(6)]
            for n, name in enumerate((*names, "keep me")):
                (sessions/name).mkdir(parents=True)
                __import__("os").utime(sessions/name, (n, n))
            engine.Engine(None, None, Path(folder)/"GameData", sessions/names[5]).forget_old_sessions()
            self.assertEqual({path.name for path in sessions.iterdir()}, {*names[2:], "keep me"})


class Game:
    """What the bridge asks the original for, from a list."""

    def __init__(self, steps):
        self.steps, self.now, self.roster, self.idle_page = list(steps), None, None, None
        self.layout = SimpleNamespace(link=lambda address, size=1: address)

    def read(self, held=False):
        # While it stands still, the same step can be read again and again.
        step = self.now if held else self.steps.pop(0) if self.steps else None
        self.now = step
        if step is None:
            raise NotReady("between two steps")
        race = dict(clock=step.get("clock", 0), huds=step.get("huds", [{}]), light="day") if self.roster and step["phase"] == "race" else None
        return dict(dict(clock=0, key="the course and its cars"), **step, taken=time.monotonic_ns(), race=race)

    def capture(self, step):
        self.roster = SimpleNamespace(key=step["key"])

    def forget(self):
        self.roster = None

    def idle(self):
        return self.idle_page


MAIN = dict(phase="menu", menu=dict(screen="main", title="Main menu", track=1, night=True), track=1, light="day")
RACE = dict(phase="race", menu=None, track=1, light="night")


class SessionTests(unittest.TestCase):
    def session(self, *steps):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        args = SimpleNamespace(session_dir=Path(folder.name), content=Path(folder.name), data_dir=Path(folder.name), engine=None, silent=True, channel=None, seconds=0, parent_pid=0)
        session = Session(args)
        self.addCleanup(session.shelf.close)
        session.feed, session.holds, session.begun = Game(steps), [], time.monotonic()
        session.api = SimpleNamespace(hold=lambda seconds: session.holds.append(seconds) or True, read=lambda address, size: bytes(size))
        session.library = SimpleNamespace(path="/library", has=lambda track: self.ready, problem=None)
        self.ready = True
        return session

    def turn(self, session, times=1):
        for _ in range(times):
            session.turn(time.monotonic())
        return session.state()

    def test_before_the_first_page_there_is_nothing(self):
        session = self.session()
        state = self.turn(session)
        self.assertEqual((state["menu"], state["race"], state["library"], state["track"]), (None, None, None, None))

    def test_a_menu_in_the_language_of_the_app(self):
        session = self.session(MAIN)
        self.assertEqual(self.turn(session)["menu"]["title"], "Main menu")
        session.input.language = "de"
        state = session.state()
        self.assertEqual((state["menu"]["title"], state["track"], state["library"]), ("Hauptmenü", 1, "/library"))

    def test_a_race_stands_still_until_the_app_shows_it(self):
        session = self.session(MAIN, RACE, RACE)
        state = self.turn(session, 2)
        self.assertEqual((session.holds, state["held"], state["race"]["clock"], state["night"]), ([live_bridge.HOLD], True, 0, True))
        self.turn(session, 3)
        self.assertEqual((session.holds, len(session.feed.steps)), ([live_bridge.HOLD], 1))     # no step goes by
        session.input.painted = "an older race"
        self.assertTrue(self.turn(session)["held"])
        session.input.painted = state["race"]["id"]
        with patch("builtins.print"):
            self.assertFalse(self.turn(session)["held"])
        self.assertEqual(session.holds, [live_bridge.HOLD, 0])
        self.assertEqual(self.turn(session)["race"]["id"], state["race"]["id"])

    def test_a_race_goes_on_without_an_app_that_shows_it(self):
        session = self.session(RACE, RACE)
        self.turn(session)
        with patch("builtins.print"):
            session.held_since -= live_bridge.HOLD-.5
            self.assertFalse(self.turn(session)["held"])

    def test_a_race_waits_longer_for_its_course(self):
        session = self.session(RACE, RACE)
        self.ready = False
        self.assertIsNone(self.turn(session)["library"])
        session.held_since -= live_bridge.HOLD
        self.assertTrue(self.turn(session)["held"])
        self.assertEqual(session.holds, [live_bridge.HOLD, live_bridge.HOLD])
        with patch("builtins.print"):
            session.held_since -= live_bridge.LIBRARY_PATIENCE
            self.assertFalse(self.turn(session)["held"])

    def test_cars_that_are_not_there_yet(self):
        session = self.session(RACE, RACE)
        with patch.object(session.feed, "capture", side_effect=NotReady("Not all cars are there yet")):
            state = self.turn(session)
        self.assertEqual((session.holds, state["race"], state["held"]), ([live_bridge.HOLD, 0], None, False))
        self.assertTrue(self.turn(session)["held"])

    def race(self, *steps):
        session = self.session(MAIN, RACE, *steps)
        self.turn(session, 2)
        session.input.painted = session.race
        with patch("builtins.print"):
            self.turn(session)
        return session

    def pause(self, session, selected):
        session.feed.idle_page = dict(screen="pause", title="Pause", rows=[dict(text="Resume"), dict(text="Restart")], selected=selected, hints=[])
        return self.turn(session)

    def test_the_pause_lies_over_its_race(self):
        session = self.race(dict(RACE, clock=5))
        self.turn(session)
        state = self.pause(session, 1)
        self.assertEqual((state["menu"]["screen"], state["race"]["id"]), ("pause", session.race))
        # Restarting takes a while without any step.
        session.feed.idle_page, session.finished = "loading", session.finished-.2
        state = self.turn(session)
        self.assertEqual((state["menu"]["screen"], state["menu"]["title"], state["race"]), ("loading", "Sweden", None))

    def test_a_race_that_goes_on_is_the_same(self):
        session = self.race(dict(RACE, clock=5), None, None, None, dict(RACE, clock=5.03), dict(RACE, clock=5.06))
        first = session.race
        self.turn(session)
        self.pause(session, 0)
        session.feed.idle_page, session.finished = "loading", session.finished-.5
        self.assertEqual(self.turn(session)["race"]["id"], first)       # it may take its time
        session.finished -= 2
        self.assertIsNone(self.turn(session)["race"])
        state = self.turn(session, 2)
        self.assertEqual((state["race"]["id"], state["held"]), (first, False))
        self.assertEqual(session.holds, [live_bridge.HOLD, 0])

    def test_a_race_that_begins_again_is_another_one(self):
        session = self.race(dict(RACE, clock=5), None, None, dict(RACE, clock=.03))
        first = session.race
        self.turn(session)
        self.pause(session, 1)
        session.feed.idle_page, session.finished = "loading", session.finished-.5
        self.turn(session)
        state = self.turn(session)
        self.assertNotEqual(state["race"]["id"], first)
        self.assertTrue(state["held"])

    def test_a_quick_restart_is_another_race_too(self):
        session = self.race(dict(RACE, clock=5), dict(RACE, clock=0))
        first = session.race
        state = self.turn(session, 2)
        self.assertNotEqual(state["race"]["id"], first)
        self.assertTrue(state["held"])

    def test_the_first_steps_may_lack_the_instruments(self):
        session = self.session(dict(RACE, huds=[], clock=.03), dict(RACE, clock=.06), RACE)
        self.assertIsNone(self.turn(session)["race"])
        self.assertTrue(self.turn(session)["held"])
        session = self.session(dict(RACE, huds=[], clock=.5))           # there are none in this race
        self.assertTrue(self.turn(session)["held"])

    def test_another_drive_is_another_race(self):
        session = self.race(RACE, MAIN, RACE)
        first = session.race
        state = self.turn(session, 2)
        self.assertEqual((state["race"], state["menu"]["screen"]), (None, "main"))
        self.assertNotIn(self.turn(session)["race"]["id"], (first, ""))

    def test_an_error_is_told_once_and_not_the_end(self):
        session = self.session(MAIN, MAIN)
        with patch.object(session.feed, "read", side_effect=SnapshotError("another program")), patch("builtins.print") as said:
            self.assertEqual(self.turn(session, 3)["error"], "another program")
            self.assertEqual(said.call_count, 1)
        self.assertIsNone(self.turn(session)["error"])

    def test_names_and_times_are_kept_when_they_change(self):
        session = self.session()
        block = bytearray(saved_game.SIZE)
        block[saved_game.NAME:saved_game.NAME+3] = b"ANN"
        session.api.read = lambda address, size: bytes(block)
        with patch.object(saved_game, "write") as written:
            session.save()
            written.assert_not_called()
            block[200] = 1
            session.save()
            session.save()
            self.assertEqual(written.call_count, 1)


class FileTests(unittest.TestCase):
    def test_a_slow_disk_delays_no_step(self):
        with tempfile.TemporaryDirectory() as folder:
            slow, path = threading.Event(), Path(folder)/"state.json"
            def write(target, data):
                slow.wait(2)
                atomic_bytes(target, data)
            with patch("live_bridge.atomic_bytes", write):
                shelf = Shelf(path)
                began = time.monotonic()
                for n in range(100):
                    shelf.put(b"%d" % n)
                self.assertLess(time.monotonic()-began, .5)
                slow.set()
                shelf.close()
            self.assertEqual(path.read_bytes(), b"99")


if __name__ == "__main__":
    unittest.main()
