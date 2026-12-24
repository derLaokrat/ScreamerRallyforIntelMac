"""The entries that lead nowhere, taken out of an authored piece of code."""
import struct
import unittest

import menu_cleanup

SHIFT = 0x1C1000


class Layout:
    @staticmethod
    def link(address, size=1):
        return address+SHIFT


class Game:
    """Memory that writes only where the expected bytes stand, like the emulator."""

    def __init__(self, detail=0):
        self.memory, self.writes = bytearray(0x400000), 0
        for address, old, new in menu_cleanup.changes(Layout):
            self.memory[address:address+len(old)] = old
        struct.pack_into("<I", self.memory, menu_cleanup.DETAIL+SHIFT, detail)

    def read(self, address, size):
        return bytes(self.memory[address:address+size])

    def replace(self, address, expected, data):
        if self.read(address, len(expected)) != expected:
            return False
        self.memory[address:address+len(data)] = data
        self.writes += 1
        return True


class Cleanup(unittest.TestCase):
    def test_every_change_keeps_its_length_and_its_place(self):
        planned = menu_cleanup.changes(Layout)
        self.assertEqual(len(planned), 4+17)
        for address, old, new in planned:
            self.assertEqual(len(old), len(new))
            self.assertNotEqual(old, new)
        places = sorted((address, address+len(old)) for address, old, new in planned)
        self.assertTrue(all(end <= start for (_, end), (start, _) in zip(places, places[1:])))

    def test_the_new_short_jumps_end_where_the_old_ones_did(self):
        """Both reach a jump to 489DE, the end of the page."""
        up, down = menu_cleanup.changes(Layout)[1:3]
        for (address, old, new), jump, target in ((up, b"\x78", 0x488F1), (down, b"\x7d", 0x48925)):
            at = new.index(jump)
            self.assertEqual(address-SHIFT+at+2+new[at+1], target)

    def test_once_is_enough(self):
        game = Game()
        self.assertTrue(menu_cleanup.apply(game, Layout))
        for address, old, new in menu_cleanup.changes(Layout):
            self.assertEqual(game.read(address, len(new)), new)
        self.assertEqual(game.read(menu_cleanup.DETAIL+SHIFT, 4), struct.pack("<I", menu_cleanup.BEST))
        writes = game.writes
        self.assertTrue(menu_cleanup.apply(game, Layout))
        self.assertEqual(game.writes, writes)

    def test_another_version_of_the_game_stays_as_it_is(self):
        for number in range(len(menu_cleanup.changes(Layout))):
            game = Game()
            game.memory[menu_cleanup.changes(Layout)[number][0]] ^= 0xFF
            before = bytes(game.memory)
            self.assertFalse(menu_cleanup.apply(game, Layout))
            self.assertEqual(game.memory, before)


if __name__ == "__main__":
    unittest.main()
