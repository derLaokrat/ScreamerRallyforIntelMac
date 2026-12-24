"""The pages after the finish, read from an authored memory: no game data here."""
import struct
import unittest

import menu_state as menu
import race_hud as hud
import race_result as result
from test_menu_state import Layout

COUNT = 6


class Race:
    """Six cars, of which the first is the player's."""

    def __init__(self, flags=result.ARCADE, course=2, laps=1):
        self.flags, self.words, self.cars, self.reader = flags, {}, bytearray(8*hud.CAR_SIZE), result.Results(Layout)
        self.put(result.OWN, 0).put(result.COURSE, course).put(result.DISTANCE, laps).put(result.TARGET, 3).put(result.PLACES, *[-1]*6)
        self.put(result.POINTS, 102, 10, 6, 3, 1, 0, 0)
        for n in range(COUNT):
            self.car(n, hud.PLACE, n+1).car(n, hud.TOTAL_TIME, 200.+n).car(n, result.BEST_LAP, 65.5+n)
            self.put(result.DRIVERS+n*result.DRIVER_SIZE, n, n % 5, struct.unpack("<i", b"AB%c\0" % (65+n))[0])

    def put(self, address, *values):
        for n, value in enumerate(values):
            self.words[address+4*n] = struct.pack("<f" if isinstance(value, float) else "<i", value)
        return self

    def car(self, number, offset, value):
        struct.pack_into("<f" if isinstance(value, float) else "<i", self.cars, number*hud.CAR_SIZE+offset, value)
        return self

    def finish(self, timer=0., place=0):
        """The player's car has crossed the line for the last time."""
        self.car(0, hud.FLAGS, hud.OUT_OF_RACE | 2).car(0, result.CROSSINGS, 3).car(0, hud.PLACE, place+1)
        return self.put(result.TIMER, float(timer))

    def score(self, mode, course, laps, place, seconds, letters, car):
        table = menu.TOTAL_TIMES + mode*0x20D0 + course*0x4B0 + laps*menu.RECORD_SIZE
        self.put(table+4*place, seconds).put(table+0x3C+4*place, struct.unpack("<i", letters)[0]).put(table+0xF0+4*place, car)
        return self

    def read(self, times=3):
        for _ in range(times):
            data = {}
            for address, size in self.reader.ranges():
                block = bytearray(size)
                for at, word in self.words.items():
                    if address <= at < address+size:
                        block[at-address:at-address+4] = word
                data[address] = bytes(block)
            page = self.reader.read(data, bytes(self.cars), COUNT, self.flags)
        return page


class ResultTests(unittest.TestCase):
    def test_nothing_shows_while_the_own_car_drives(self):
        race = Race()
        self.assertIsNone(race.read())
        race.car(3, hud.FLAGS, hud.OUT_OF_RACE)
        self.assertIsNone(race.read())
        self.assertEqual(race.reader.known, result.ALWAYS)

    def test_the_place_shows_from_the_very_first_frame(self):
        race = Race().finish(place=2)
        first = race.read(1)
        self.assertEqual((first["screen"], first["title"], first["over"]), ("finish", "3rd", "Finish"))
        self.assertEqual(first["facts"], [dict(label="Total time", value="3:20.00"), dict(label="Best lap", value="1:05.50")])
        self.assertEqual(race.read(), first)
        self.assertEqual(Race().finish().read()["over"], "Congratulations!")

    def test_the_table_of_an_arcade_race(self):
        race = Race().finish(5., place=1).put(result.PLACES, 1)
        race.score(1, 2, 1, 0, 190.25, b"ABC\0", 4).score(1, 2, 1, 1, 200., b"XYZ\0", 0)
        page = race.read()
        self.assertEqual((page["screen"], page["over"], page["track"]), ("result", "Arcade, China, 3 laps", 2))
        self.assertEqual(page["table"]["rows"][:3], [["1", "ABC", "Shield", "3:10.25"], ["2", "XYZ", "Motrail", "3:20.00"], ["3", "–", "–", "–:––.––"]])
        self.assertEqual((len(page["table"]["rows"]), page["table"]["selected"]), (menu.SCORES, 1))
        self.assertEqual(page["facts"][0], dict(label="Place", value="2nd of 6"))
        self.assertNotIn("note", page["facts"][1])
        self.assertEqual([row["text"] for row in page["choices"]], ["Race again", "Exit"])
        self.assertEqual(race.put(result.PLACES, 0).read()["facts"][1]["note"], "New record")
        self.assertIsNone(race.put(result.PLACES, -1).read()["table"]["selected"])

    def test_a_replay_is_offered_when_there_is_one(self):
        race = Race().finish(5.).put(result.RECORDED, 1)
        self.assertEqual([row["text"] for row in race.read()["choices"]], ["Race again", "Exit"])
        page = race.put(result.RECORDING, 1).put(result.CHOICE, 2).read()
        self.assertEqual(([row["text"] for row in page["choices"]], page["choice"]), (["Replay", "Race again", "Exit"], 2))
        race.put(result.RECORDING, 0).flags |= result.SHOWN_AGAIN                       # at the end of a replay
        self.assertEqual(len(race.read()["choices"]), 3)

    def test_a_key_skips_the_first_page(self):
        self.assertEqual(Race().finish(.5).put(result.STATE, result.SKIP).read()["screen"], "result")

    def test_a_race_against_the_clock_has_no_place(self):
        race = Race(result.CLOCK, course=0, laps=3).finish(1.)
        first = race.read()
        self.assertEqual((first["title"], first["over"], len(first["facts"])), ("3:20.00", "Total time", 1))
        page = race.put(result.PLACES, 0).score(2, 0, 1, 0, 200., b"ABC\0", 1).finish(5.).read()
        self.assertEqual((page["over"], page["table"]["rows"][0][3]), ("Time attack, Wales, 3 laps", "3:20.00"))
        self.assertEqual(page["facts"], [dict(label="Total time", value="3:20.00", note="New record"), dict(label="Best lap", value="1:05.50")])
        self.assertEqual([row["text"] for row in page["choices"]], ["Race again", "Exit"])

    def test_a_league_race_lists_who_has_arrived(self):
        race = Race(result.LEAGUE, course=4).finish(5., place=1).car(3, result.CROSSINGS, 3).car(3, hud.PLACE, 1).car(3, hud.TOTAL_TIME, 199.)
        page = race.read()
        self.assertEqual(page["table"], dict(rows=[["1", "ABD", "Sonell", "3:19.00", "10 pts"], ["2", "ABA", "Motrail", "3:20.00", "6 pts"]], selected=1))
        self.assertEqual((page["over"], [row["text"] for row in page["choices"]]), ("Championship, Italy", ["Continue"]))
        # A replay ends with the order of the race, whoever is where by then.
        race.put(result.REPLAY, 1).put(result.AGAIN+0x34, 5, 0, 1, 2, 3, 4).put(result.AGAIN+0x4C, *[float(100+n) for n in range(6)])
        again = race.read()["table"]
        self.assertEqual((again["selected"], [row[1] for row in again["rows"]]), (1, ["ABF", "ABA", "ABB", "ABC", "ABD", "ABE"]))
        self.assertEqual(again["rows"][0], ["1", "ABF", "Motrail", "1:40.00", "10 pts"])

    def test_other_races_keep_the_original_picture(self):
        for flags in (result.ARCADE | hud.SPLIT_SCREEN, result.ARCADE | hud.ATTRACT, result.LEAGUE | 0x10, 0, 3):
            race = Race(flags).finish(5.)
            self.assertIsNone(race.read(), flags)
        race = Race().finish(5.).put(result.COURSE, 9)
        self.assertEqual([race.read(1) and "page" for _ in range(6)], ["page"] + [None]*5)      # and no flicker
        self.assertIsNone(race.put(result.COURSE, 2).read())
        race.car(0, hud.FLAGS, 0).read()
        self.assertIsNotNone(race.finish(5.).read())


class TwoPlayers(unittest.TestCase):
    """The original only offers another race. The app says who has won, too."""

    def race(self, first=0, second=3, choice=0, cars=COUNT):
        race = Race(flags=result.ARCADE | hud.SPLIT_SCREEN).put(result.CHOICE, choice)
        for n, letters in enumerate((b"MAT\0", b"SAM\0")):
            race.put(result.DRIVERS+n*result.DRIVER_SIZE+8, struct.unpack("<i", letters)[0])
        others = [place for place in range(COUNT) if place not in (first, second)]
        for n, place in enumerate([first, second]+others):
            race.car(n, hud.PLACE, place+1).car(n, hud.TOTAL_TIME, 200.+place)
        return race

    def arrive(self, race, *cars):
        for n in cars:
            race.car(n, hud.FLAGS, hud.OUT_OF_RACE | 2).car(n, result.CROSSINGS, 3)
        return race

    def test_nothing_covers_whoever_still_drives(self):
        self.assertIsNone(self.race().read())
        for early in (0, 1):
            self.assertIsNone(self.arrive(self.race(), early).read())

    def test_both_have_arrived(self):
        race = self.arrive(self.race(choice=1), 0, 1, 2)
        page = race.read()
        self.assertEqual((page["screen"], page["title"], page["over"]), ("result", "MAT wins", "Two players, China, 3 laps"))
        # Only who has crossed the line is in the table.
        self.assertEqual([row[:2] for row in page["table"]["rows"]], [["1", "MAT"], ["2", "ABC"], ["4", "SAM"]])
        self.assertEqual((page["table"]["players"], page["table"]["selected"]), ([1, 0, 2], None))
        self.assertEqual(page["facts"], [dict(label="Best lap MAT", value="1:05.50"), dict(label="Best lap SAM", value="1:06.50")])
        self.assertEqual(([choice["text"] for choice in page["choices"]], page["choice"]), (["Race again", "Exit"], 1))

    def test_opponents_in_front_leave_a_winner_of_the_duel(self):
        self.assertEqual(self.arrive(self.race(first=4, second=2), 0, 1).read()["title"], "SAM ahead of MAT")

    def test_opponents_without_letters_have_a_number(self):
        race = self.arrive(self.race(), 0, 1, 2).put(result.DRIVERS+2*result.DRIVER_SIZE+8, 0)
        self.assertEqual(race.read()["table"]["rows"][1][1], "CP1")

    def test_another_race_begins_from_the_start(self):
        race = self.arrive(self.race(), 0, 1)
        self.assertIsNotNone(race.read())
        for n in range(2):
            race.car(n, hud.FLAGS, 0)
        self.assertIsNone(race.read())
        self.assertEqual(race.reader.known, result.ALWAYS)


if __name__ == "__main__":
    unittest.main()
