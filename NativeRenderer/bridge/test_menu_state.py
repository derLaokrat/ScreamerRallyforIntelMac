"""The menus, read from an authored memory: no game data here."""
import struct
import unittest

import menu_state as menu
from guest_memory import SnapshotError

# The code lies apart from the variables, as in the running game.
CODE, SHIFT = 0x20000, 0x1C1000


class Layout:
    @staticmethod
    def link(address, size=1):
        return address

    @staticmethod
    def to_link(address):
        if not CODE+SHIFT <= address < CODE+SHIFT+0xD0000:
            raise SnapshotError("outside the code")
        return address-SHIFT


class Game:
    """Memory with one menu that waits for its next frame."""

    def __init__(self, wait, depth):
        self.words, self.frame = {}, menu.OUTER-depth+4
        self.put(self.frame-4, wait+SHIFT)
        self.put(menu.OUTER, menu.MENU_LOOP+SHIFT)

    def put(self, address, *values, kind="<i"):
        for n, value in enumerate(values):
            self.words[address+4*n] = struct.pack("<I" if value > 0x7FFFFFFF else kind, value)
        return self

    def local(self, offset, *values):
        return self.put(self.frame+offset, *values)

    def data(self, ranges):
        out = {}
        for address, size in ranges:
            block = bytearray(size)
            for at, word in self.words.items():
                if address <= at < address+size:
                    block[at-address:at-address+4] = word
            out[address] = bytes(block)
        return out

    def read(self, reader=None):
        reader = reader or menu.Menus(Layout)
        for _ in range(2):          # the second reading has the tables that the first one asked for
            page = reader.read(self.data(reader.ranges()), self.frame-menu.WAIT_FRAME)
        return page


def text(page, key="rows"):
    return [row["text"] + ("*" if row.get("locked") else "") for row in page[key]]


class Pages(unittest.TestCase):
    def test_main_menu(self):
        page = Game(0x41AFC, 0x15C).put(menu.MAIN, 3).put(0x13B058, 4).read()
        self.assertEqual((page["screen"], page["selected"], page["track"], page["night"]), ("main", 3, 1, True))
        self.assertEqual([card["text"] for card in page["cards"]], ["Arcade", "Championship", "Time attack", "Multiplayer", "Settings"])

    def test_locked_tracks_and_records(self):
        game = Game(0x47E30, 0x100).local(0xD0, 3).put(0x13B058, 1).put(0x13B07C, 2)
        times = menu.TOTAL_TIMES + 1*0x20D0 + 3*0x4B0 + 2*menu.RECORD_SIZE
        game.put(times, 301.257, kind="<f")
        game.words[times+60] = b"ABC\0"
        page = game.read()
        self.assertEqual(text(page), ["China", "Canada", "Italy", "Arizona*", "Sweden*", "Wales*", "Stadium*"])
        self.assertEqual((page["selected"], page["track"], page["night"]), (1, 3, False))
        self.assertEqual(page["facts"][2], dict(label="Best time, 5 laps", value="5:01.25", note="ABC"))
        self.assertEqual(page["facts"][3]["value"], "–:––.––")

    def test_records_arrive_with_the_next_frame(self):
        game, reader = Game(0x47E30, 0x100).local(0xD0, 7), menu.Menus(Layout)
        first = reader.read(game.data(reader.ranges()), game.frame-menu.WAIT_FRAME)
        self.assertEqual([fact.get("value") for fact in first["facts"][2:]], ["", ""])
        self.assertEqual(len(reader.records), 2)

    def test_cars_and_transmission(self):
        game = Game(0x470C9, 0x1A0).local(0x17C, 2).put(0x13B104, 0)
        page = game.read()
        self.assertEqual((page["title"], page["stage"], text(page)), ("Car", 2, ["Motrail", "Skendell", "Kino", "Sonell", "Shield*"]))
        page = game.put(menu.STEPS, 1).put(0x13B048, 1).read()
        self.assertEqual((page["title"], page["over"], text(page), page["selected"]), ("Transmission", "Kino", ["Automatic", "Manual"], 1))

    def test_name(self):
        game = Game(0x46413, 0xAC).local(0x78, 1, 26, 2)
        for n, letter in enumerate("QXZ"):
            game.put(menu.LETTERS+n*menu.LETTER_SIZE, ord(letter)-65)
        page = game.read()
        self.assertEqual(page["grid"], dict(cursor=26, letters=["Q", "X", "Z"], typed=2))
        self.assertIsNone(page["dialog"])
        self.assertEqual(game.put(menu.STEPS, -1).read()["dialog"]["selected"], 1)

    def test_settings(self):
        page = Game(0x48846, 0x34).local(8, 8).put(0x13B074, 1, 2, 3, 0, 1, 1, 1, 1).read()
        self.assertEqual([row["value"] for row in page["rows"]], ["Manual", "High", "10", "Rookie", "On", "Off", "On", "Off", "Show"])
        self.assertEqual(page["selected"], 8)

    def test_settings_without_the_detail_level(self):
        for selected, shown in ((0, 0), (2, 1), (8, 7)):
            reader = menu.Menus(Layout)
            reader.tidy = True
            page = Game(0x48846, 0x34).local(8, selected).put(0x13B074, 1, 2, 3, 0, 1, 1, 1, 1).read(reader)
            self.assertNotIn("Detail level", text(page))
            self.assertEqual((len(page["rows"]), page["selected"]), (8, shown))

    def test_high_scores(self):
        game = Game(0x48C8D, 0x130).local(0xD8, 4).local(0x110, 1).put(0x13B094, 0, 2, 1, 4)
        table = menu.TOTAL_TIMES + 2*0x20D0 + 1*0x4B0 + 1*menu.RECORD_SIZE
        game.put(table, 200.5, 210., 3600., kind="<f")
        game.words[table+60], game.words[table+64] = b"AB\0\0", b"\xffCD\0"
        game.put(table+0xF0, 4, 1).put(table+0x7C, 77)
        page = game.read()
        self.assertEqual(text(page, "choices"), ["Total time", "Time attack", "3 laps", "Sweden", "Replay"])
        self.assertEqual(page["table"]["rows"][:3], [["1", "AB", "Shield", "3:20.50"], ["2", "–––", "Skendell", "3:30.00"], ["3", "–", "–", "–:––.––"]])
        self.assertEqual((page["choice"], page["table"]["selected"], len(page["table"]["rows"])), (4, 1, 15))

    def test_championship(self):
        page = Game(0x4970E, 0xE0).put(0x13B05C, 1).put(0x13B064, 1).read()
        self.assertEqual(text(page), ["League 1", "League 2", "League 3*", "League 4*"])
        self.assertEqual([fact["value"] for fact in page["facts"]], ["China", "Canada", "Italy", "Arizona", "Sweden"])
        game = Game(0x453A5, 0x12C).put(0x13B05C, 3).put(0x13B068, 6)
        page = game.read()
        self.assertEqual((page["title"], page["over"], page["track"], page["dialog"]), ("Stadium", "League 4, race 7 of 7", 6, None))
        self.assertEqual(game.put(menu.STEPS, 1).local(-20, 1).read()["dialog"]["selected"], 1)

    def test_standings(self):
        game = Game(0x4A2DF, 0x1B4).put(0x13B05C, 0).put(0x13B068, 1).put(menu.DRIVERS, 3).put(menu.PLAYER, 0)
        game.local(0x140, 10, 2, 8, 0, 6, 1)
        for n, name in enumerate((b"MIL\0", b"HORI\0ZON", b"SPARK\0")):
            game.words[menu.DRIVER_NAMES+12*n], game.words[menu.DRIVER_NAMES+12*n+4] = name[:4], name[4:8].ljust(4, b"\0")
        page = game.read()
        self.assertEqual(page["table"], dict(rows=[["1", "SPARK", "", "10"], ["2", "MIL", "", "8"], ["3", "HORI", "", "6"]], selected=1))
        self.assertEqual(page["facts"], [dict(label="Next race", value="Canada")])

    def test_garage(self):
        game = Game(0x4370A, 0x1AC).put(0x145608, 2).put(0x13B060, 0).put(0x13B058, 2).put(menu.PROFILE, 1)
        page = game.read()
        self.assertEqual((page["title"], page["selected"], page["stage"], page["across"], page["track"]), ("Car", 1, 1, True, 4))
        game.put(0x145600, 1).put(menu.MAIN+4, 2).put(menu.PROFILE+8+0x60+24, 4, 0, 1, 2, 3, 0)
        page = game.read()
        self.assertEqual([(fact["label"], fact["value"]) for fact in page["facts"]],
                         [("Handling", "5"), ("Brakes", "1"), ("Tire type", "B"), ("Tire pressure", "1"), ("Front suspension", "3"), ("Rear suspension", "4")])
        page = game.put(0x145600, 2).local(0x17C, 2).read()
        self.assertEqual((text(page, "choices"), page["choice"]), (["3 laps", "Free run", "Change setup"], 2))
        page = game.put(menu.PROFILE, 3).put(0x145608, 0).put(menu.MAIN+4, 0).local(0x17C, 0).read()
        self.assertEqual(text(page, "choices"), ["Race", "Change setup"])

    def test_tuning_shows_the_value_that_is_being_changed(self):
        game = Game(0x44873, 0x174).put(0x145614, 1).local(0x100, 2, 2, 0, 2, 2, 4).local(0x154, 1)
        self.assertEqual(game.read()["tiles"][1]["value"], "5")
        page = game.put(menu.STEPS, 1).local(0x150, 0).read()
        self.assertEqual((page["tiles"][1]["value"], page["tile"], page["editing"], page["over"]), ("1", 1, True, "Motrail, Custom 2"))

    def test_multiplayer(self):
        game = Game(0x42801, 0x28).local(-28, 1)
        self.assertEqual(game.read()["selected"], 1)
        self.assertEqual(game.put(menu.STEPS, 2).read()["screen"], "picture")

    def test_a_game_for_two_only_passes_its_menu(self):
        reader = menu.Menus(Layout)
        reader.tidy = True
        self.assertEqual(Game(0x42801, 0x28).local(-28, 0).read(reader)["screen"], "picture")

    def test_everything_else_keeps_the_original_picture(self):
        for game in (Game(0x46D01, 0x40), Game(0x41AFC, 0x15C).put(menu.MAIN, 9), Game(0x47E30, 0x100).local(0xD0, 3).put(0x13B058, 5),
                     Game(0x48C8D, 0x130).local(0x110, 40)):
            self.assertEqual(game.read(), menu.picture())
        game = Game(0x41AFC, 0x15C)
        self.assertEqual(menu.Menus(Layout).read(game.data(menu.Menus(Layout).ranges()), 0x1000), menu.picture())


class Idle(unittest.TestCase):
    def pause(self, items=(0, 1, 2, 3), count=4, selected=2, state=menu.QUIET, back=menu.PAUSE_RETURN_TO):
        game = Game(0x41AFC, 0x15C).put(menu.OUTER, menu.RACE_LOOP+SHIFT).put(menu.PAUSE_LOCALS, *items)
        game.put(menu.PAUSE_LOCALS+0x44, count, selected).put(menu.RACE_STATE, state).put(menu.PAUSE_RETURN, back+SHIFT)
        return menu.idle(Layout, game.data(menu.idle_ranges(Layout)))

    def test_pause(self):
        page = self.pause()
        self.assertEqual((page["screen"], text(page), page["selected"]), ("pause", ["Resume", "Restart", "CD player", "Exit"], 2))
        self.assertEqual(text(self.pause((0, 3, 0, 0), 2, 1)), ["Resume", "Exit"])

    def test_anything_else_is_loading(self):
        for changed in (dict(state=0), dict(back=0x36000), dict(selected=4), dict(count=5), dict(items=(1, 0, 2, 3)), dict(items=(0, 1, 2, 9))):
            self.assertEqual(self.pause(**changed), "loading")

    def test_no_race(self):
        game = Game(0x41AFC, 0x15C)
        self.assertIsNone(menu.idle(Layout, game.data(menu.idle_ranges(Layout))))
        self.assertIsNone(menu.idle(Layout, {address: bytes(size) for address, size in menu.idle_ranges(Layout)}))

    def test_loading_page(self):
        page = menu.loading(dict(track=1))
        self.assertEqual((page["screen"], page["title"], page["track"]), ("loading", "Sweden", 1))
        self.assertEqual(menu.loading(None)["title"], "China")


if __name__ == "__main__":
    unittest.main()
