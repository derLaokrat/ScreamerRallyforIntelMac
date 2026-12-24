"""The race instruments, read from an authored memory: no game data here."""
import struct
import unittest

import race_hud as hud
from guest_memory import MemoryReadError


class Layout:
    """Addresses of the original map onto themselves."""
    @staticmethod
    def link(address, size=1):
        return address


class Memory:
    """The two tables that give the length of a lap on each route."""
    TABLE, SEGMENTS = 0x1000, (0x2000, 0x3000)

    def __init__(self, counts=(4, 3), last=(1_189_700, 1_200_000)):
        self.words = {hud.ROUTES: self.TABLE}
        for route, (count, length) in enumerate(zip(counts, last)):
            self.words[self.TABLE + route*hud.ROUTE_SIZE] = self.SEGMENTS[route]
            self.words[self.TABLE + route*hud.ROUTE_SIZE + 0x1C] = count
            self.words[self.SEGMENTS[route] + (count-1)*hud.SEGMENT_SIZE + 0x34] = length

    link = staticmethod(Layout.link)

    def rd32(self, address):
        if address not in self.words:
            raise MemoryReadError("outside the authored memory")
        return self.words[address]

    pointer = i32 = rd32


def race(cars=6, viewed=0, flags=1, **changes):
    """A race in the first lap, as the values that the bridge reads."""
    numbers = {"laps": 3, "viewed": viewed, "ranked": 0, "state": 0, "replay": 0, "turn": 0}
    reals = {"best_lap": 3599.999, "best_total": 3599.999, "clock": 20., "gap_left": 0., "best_left": 0., "turn_left": 0.}
    # Where two play, each has an arrow: a tuple here.
    def words(kind, name, value):
        value = changes.get(name, value)
        values = value if isinstance(value, tuple) else (value, 0) if name in ("turn", "turn_left") else (value,)
        return struct.pack(f"<{len(values)}{kind}", *values)
    data = {hud.LINK[name]: words("I", name, value) for name, value in numbers.items()}
    data |= {hud.LINK[name]: words("f", name, value) for name, value in reals.items()}
    data[hud.DRIVERS] = b"".join(bytes(8) + name.ljust(4, b"\0") + bytes(32) for name in changes.get("names", (b"MAT", b"SAM")))
    data[hud.GAP_TEXT] = changes.get("gap", b"\1").ljust(12, b"\0")
    data[hud.SECTOR_TEXTS] = b"".join(t.ljust(11, b"\0") for t in changes.get("own", [b"\1--:--:--"]*5))
    data[hud.SECTOR_RECORDS] = b"".join(t.ljust(11, b"\0") for t in changes.get("best", [b"\1--:--:--"]*5))
    records = bytearray(8*hud.CAR_SIZE)
    for car in range(cars):
        def put(offset, value, kind="<f"):
            struct.pack_into(kind, records, car*hud.CAR_SIZE + offset, value)
        put(hud.ENGINE_LIMIT, 9000.);put(hud.ENGINE_SPEED, 6750.);put(hud.SPEED, 100.);put(hud.LAP_TIME, 41.26);put(hud.TOTAL_TIME, 41.26)
        put(hud.DIRECTION, 1.);put(hud.DISTANCE, 118_970.*(car+1));put(hud.PLACE, cars-car, "<i");put(hud.GEAR, 3, "<i");put(hud.BODY, 157+2*car, "<i")
        for (index, offset, value, kind) in changes.get("records", ()):
            if index == car:
                put(offset, value, kind)
    return data, bytes(records), cars, flags


def read(camera=3, lengths=(1_189_700, 1_200_000), **changes):
    data, records, cars, flags = race(**changes)
    return hud.read(Layout, data, records, cars, flags, camera, list(lengths))


class Values(unittest.TestCase):
    def test_every_address_is_read(self):
        data, *_ = race()
        self.assertEqual({(address, len(value)) for address, value in data.items()}, set(hud.ranges(Layout)))

    def test_lap_lengths_end_at_the_first_missing_route(self):
        self.assertEqual(hud.lap_lengths(Memory()), [1_189_700, 1_200_000])
        self.assertEqual(hud.lap_lengths(Memory(counts=(4, 1))), [1_189_700])

    def test_a_race_in_the_first_lap(self):
        value = read()
        self.assertEqual([value[key] for key in ("lap", "laps", "cars", "place", "gear")], [1, 3, 6, 6, 3])
        self.assertAlmostEqual(value["speed_kmh"], 151.3, 3)
        self.assertAlmostEqual(value["engine"], .75)
        self.assertAlmostEqual(value["lap_time"], 41.26, 4)
        self.assertEqual((value["best_lap"], value["best_total"], value["sectors"]), (None, None, None))
        self.assertEqual([round(car["share"], 4) for car in value["course"]], [.1, .2, .3, .4, .5, .6])
        self.assertEqual([car["own"] for car in value["course"]], [True]+[False]*5)
        self.assertEqual(value["leader"], "scene:167")

    def test_laps_count_from_the_line_and_stop_at_the_last(self):
        lap = lambda done: read(records=[(0, hud.LAPS_DONE, done, "<i")])["lap"]
        self.assertEqual([lap(done) for done in (-1, 0, 1, 2, 3)], [1, 1, 2, 3, 3])

    def test_a_car_behind_the_line_or_in_a_later_lap_stays_on_the_bar(self):
        course = read(records=[(0, hud.DISTANCE, -900., "<f"), (1, hud.DISTANCE, 2.25*1_189_700, "<f")])["course"]
        self.assertEqual(course[0]["share"], 0)
        self.assertAlmostEqual(course[1]["share"], .25, 4)

    def test_the_first_car_has_no_label_for_itself(self):
        self.assertIsNone(read(viewed=5)["leader"])

    def test_nobody_to_race_against(self):
        alone = read(cars=1)
        self.assertEqual((alone["place"], alone["leader"], alone["course"]), (None, None, []))
        unranked = read(flags=hud.UNRANKED)
        self.assertEqual((unranked["place"], unranked["course"]), (None, []))
        self.assertEqual(read(flags=hud.UNRANKED, ranked=1)["place"], 6)

    def test_the_original_shows_nothing_here(self):
        for flags in (hud.SPLIT_SCREEN, hud.ATTRACT):
            self.assertIsNone(read(flags=flags))
        self.assertIsNone(read(camera=1))
        self.assertIsNone(read(records=[(0, hud.FLAGS, 1, "<i")]))

    def test_names_of_network_players_need_the_original_overlay(self):
        for flags in (0x10, 0x20):
            self.assertIsNone(read(flags=flags))

    def test_values_of_a_race_that_is_only_being_set_up(self):
        for offset, value, kind in ((hud.LAP_TIME, float("nan"), "<f"), (hud.SPEED, float("inf"), "<f"), (hud.PLACE, 0, "<i"),
                                    (hud.PLACE, 9, "<i"), (hud.GEAR, 77, "<i"), (hud.ENGINE_LIMIT, 0., "<f")):
            self.assertIsNone(read(records=[(0, offset, value, kind)]), (hex(offset), value))
        self.assertIsNone(read(laps=0))
        self.assertIsNone(read(viewed=0, records=[(0, hud.FLAGS, 1, "<i")]))


class Messages(unittest.TestCase):
    def test_nothing_to_say(self):
        self.assertEqual(read()["messages"], dict(countdown=None, turn=None, gap=None, new_best_lap=False, wrong_way=False))

    def test_countdown(self):
        self.assertEqual([read(clock=t)["messages"]["countdown"] for t in (0., .99, 1., 2.5, 3.99, 4.)], [3, 3, 2, 1, 0, None])

    def test_turns_only_while_they_are_announced(self):
        self.assertEqual([read(turn=n, turn_left=.5)["messages"]["turn"] for n in range(6)], [0, 1, 2, 3, 4, None])
        self.assertIsNone(read(turn=2)["messages"]["turn"])
        self.assertIsNone(read(turn=2, turn_left=.5, flags=0x101)["messages"]["turn"])

    def test_gap_to_the_car_ahead_or_behind(self):
        self.assertAlmostEqual(read(gap=b"\1+00:57:36", gap_left=2.)["messages"]["gap"], 57.36)
        self.assertAlmostEqual(read(gap=b"\1-01:17:67", gap_left=2.)["messages"]["gap"], -77.67)
        self.assertIsNone(read(gap=b"\1+00:57:36")["messages"]["gap"])
        self.assertIsNone(read(gap=b"\1--:--:--", gap_left=2.)["messages"]["gap"])

    def test_wrong_way_and_a_new_record(self):
        wrong = [(0, hud.DIRECTION, -1., "<f")]
        self.assertTrue(read(records=wrong)["messages"]["wrong_way"])
        self.assertFalse(read(records=wrong, state=hud.QUIET)["messages"]["wrong_way"])
        self.assertTrue(read(best_left=1.5)["messages"]["new_best_lap"])

    def test_sectors_against_the_clock(self):
        own, best = [b"\1" + b"00:12:31"] + [b"\1--:--:--"]*4, [b"\1 00:12:50"]*5
        sectors = read(cars=1, flags=hud.SECTORS, own=own, best=best)["sectors"]
        self.assertEqual([part["time"] for part in sectors], [12.31, None, None, None, None])
        self.assertEqual([part["best"] for part in sectors], [12.5]*5)

    def test_replay(self):
        self.assertTrue(read(replay=1)["replay"])
        ghost = read(cars=2, replay=1, flags=hud.UNRANKED, ranked=1)
        self.assertEqual((ghost["replay"], ghost["camera"], ghost["place"]), (False, None, 2))
        self.assertFalse(read()["replay"])

    def test_the_cameras_of_a_replay_have_names(self):
        names = {camera: read(camera=camera, replay=1)["camera"] for camera in range(1, 8)}
        self.assertEqual(names, {1: "External", 2: "In-car", 3: "Back", 4: "Bonnet", 5: None, 6: "Near", 7: None})
        self.assertIsNone(read()["camera"])

    def test_no_instruments_from_beside_the_course(self):
        self.assertFalse(read(camera=1, replay=1)["instruments"])
        self.assertTrue(read(camera=3, replay=1)["instruments"])
        self.assertTrue(read()["instruments"])
        self.assertIsNone(read(camera=1))


class TwoPlayers(unittest.TestCase):
    FLAGS = 1 | hud.SPLIT_SCREEN

    def pair(self, duel=None, lengths=(1_189_700, 1_200_000), **changes):
        data, records, cars, flags = race(**{"flags": self.FLAGS, "cars": 2, **changes})
        return hud.pair(Layout, data, records, cars, flags, list(lengths), duel or hud.Duel())

    def test_each_half_has_the_figures_of_its_own_car(self):
        first, second = self.pair(records=[(1, hud.SPEED, 50., "<f"), (1, hud.GEAR, 2, "<i"), (1, hud.BEST_LAP, 70.5, "<f"), (0, hud.BEST_LAP, 3599.99, "<f")])
        self.assertEqual([(v["player"], v["name"], v["place"], v["gear"], v["best_lap"], v["finished"]) for v in (first, second)],
                         [(1, "MAT", 2, 3, None, None), (2, "SAM", 1, 2, 70.5, None)])
        self.assertAlmostEqual(second["speed_kmh"], 75.65, 3)
        # Both see both, each its own as the large marker, and the other one in its colour.
        self.assertEqual([[(c["player"], c["own"]) for c in v["course"]] for v in (first, second)], [[(1, True), (2, False)], [(1, False), (2, True)]])
        self.assertEqual((first["leader"], second["leader"]), ("scene:159", "scene:157"))
        self.assertAlmostEqual(first["course"][1]["metres"], 118_970/256, 3)

    def test_opponents_drive_along_without_a_colour(self):
        first, _ = self.pair(cars=6)
        self.assertEqual([c.get("player") for c in first["course"]], [1, 2, None, None, None, None])
        self.assertEqual(first["cars"], 6)

    def test_arrows_and_the_wrong_way_belong_to_one_of_them(self):
        first, second = self.pair(turn=(0, 3), turn_left=(0., .5), records=[(0, hud.DIRECTION, -1., "<f")])
        self.assertEqual([(v["messages"]["turn"], v["messages"]["wrong_way"]) for v in (first, second)], [(None, True), (3, False)])

    def test_who_has_arrived_keeps_the_place(self):
        first, second = self.pair(records=[(1, hud.FLAGS, 0x83, "<i")])
        self.assertEqual((first["finished"], second["finished"]), (None, 1))

    def test_only_a_split_screen_that_is_no_film(self):
        for changes in (dict(flags=1), dict(flags=self.FLAGS | hud.ATTRACT), dict(flags=self.FLAGS | 0x10), dict(cars=1),
                        dict(records=[(1, hud.PLACE, 0, "<i")]), dict(clock=float("nan"))):
            self.assertIsNone(self.pair(**changes))
        self.assertIsNone(read(flags=self.FLAGS))

    def test_equal_names_are_told_apart(self):
        layout = lambda names: hud.names(Layout, race(names=names)[0])
        self.assertEqual(layout((b"MAT", b"SAM")), ["MAT", "SAM"])
        self.assertEqual(layout((b"MIL", b"MIL")), ["MIL 1", "MIL 2"])
        self.assertEqual(layout((b"", b"")), ["P 1", "P 2"])
        self.assertEqual(layout((b"A\x01<", b"B C")), ["A", "BC"])

    def test_the_gap_is_the_time_since_the_leader_was_here(self):
        duel, shown = hud.Duel(), []
        for step in range(400):                 # 30 ms each; the second car follows 1.2 seconds later
            clock = 4+step*.03
            duel.note(clock, [clock/70, (clock-1.2)/70])
            shown.append(duel.shown)
        self.assertAlmostEqual(shown[-1], -1.2, 6)          # negative: the first player is ahead
        self.assertIsNone(shown[0])
        self.assertLess(len(set(shown[60:])), 25)           # renewed twice a second, not with every step
        first, second = self.pair(duel, clock=20.)
        self.assertIsNotNone(first["messages"]["gap"])
        self.assertEqual(first["messages"]["gap"], -second["messages"]["gap"])

    def test_the_gap_changes_sides_and_starts_again(self):
        duel = hud.Duel()
        for step in range(300):
            clock = 4+step*.03
            duel.note(clock, [clock/80, clock/70])          # the second player pulls away
        self.assertGreater(duel.shown, 0)
        duel.note(1., [.01, .02])                           # another race, still counting down
        self.assertIsNone(duel.shown)
        self.assertEqual(len(duel.trails[0][0]), 1)
        duel.note(5., [None, .3])
        self.assertIsNone(duel.shown)


if __name__ == "__main__":
    unittest.main()
