# SPDX-License-Identifier: GPL-3.0-only
"""Dust and shadows from an authored memory."""
import struct
import unittest

from live_effects import DIRECTORY, ENTRY, LIST_BYTES, MODELS, EffectsSceneChanged, LiveEffects, library_name


class Capture:
    def __init__(self):
        self.data = bytearray(65536)
        self.addresses = {DIRECTORY - LIST_BYTES: 1024, MODELS: 80}
        # The original render list is indexed via entry +24. Exercise an
        # order differing from the directory, and a dormant smoke slot.
        self.pack(1024, '3I', 0x4000, 0xc0005000, 0x6000)
        self.pack(80, 'I', 0x2000)
        self.pack(0x2000, '2I', 0x3000, 0x3100)
        self.pack(0x3014, '2I', 1, 8)
        self.pack(0x3114, '3I', 2, 8, 16)
        for n, (name, ptr, index) in enumerate([(b'asmoke', 0x5000, 1), (b'ashadow', 0x4000, 0),
                                                (b'auto1', 0x6000, 2), (b'', 0, 0xffffffff)]):
            ENTRY.pack_into(self.data, 1024 + LIST_BYTES + n * ENTRY.size, name, ptr, ptr + 64, index)
        self.pack(0x5000, 'II7i', 0, 0x8001, 1, 2, 3, 0, -1, 0, -1)
        self.pack(0x4000, 'II7i', 1, 1, 30, 50, 80, 0, 512, 0, 123)
        self.pack(0x4048, '6i', 0, 0, 0, 5, 0, 0)
        self.pack(0x4068, '6i', 0, 0, 512, 0, 5, 0)

    def pack(self, at, fmt, *args):
        struct.pack_into('<' + fmt, self.data, at, *args)

    def link(self, address, length):
        return self.addresses[address]

    def rd32(self, at):
        return struct.unpack_from('<I', self.data, at)[0]

    pointer = rd32

    def readable(self, at, length):
        return 0 <= at <= len(self.data) - length

    def bytes(self, at, length):
        return bytes(self.data[at:at + length])

    def batch(self, fx):
        return {start: self.bytes(start, length) for start, length in fx.ranges()}


class EffectTests(unittest.TestCase):
    def test_live_activation_reuse_billboards_and_all_part_slots(self):
        memory = Capture()
        fx = LiveEffects(memory)
        self.assertEqual(fx.shadows, {1: ['fx:1:0', 'fx:1:1']})
        self.assertEqual(len(fx.ranges()), 2)
        left, right = fx.poses(memory.batch(fx))
        self.assertEqual([left['id'], right['id']], ['fx:1:0', 'fx:1:1'])
        self.assertEqual(left['position'], [30, 50, 85])
        self.assertEqual(right['position'], [30, 55, 80])
        self.assertAlmostEqual(right['rotation'][3], 1)
        self.assertNotIn('billboard_angles', left)
        self.assertEqual((left['animation'], left['effect']), (123, 'ashadow'))
        memory.pack(1028, 'I', 0x5000)
        smoke = fx.poses(memory.batch(fx))[-1]
        self.assertEqual(smoke['id'], 'fx:0:0')
        self.assertEqual(smoke['billboard_angles'], [0, 2047, 0])
        self.assertEqual(smoke['animation'], -1)
        memory.pack(0x5020, 'i', 32768)
        self.assertEqual(fx.poses(memory.batch(fx))[-1]['animation'], 32768)
        memory.pack(1028, 'I', 0x40005000)
        self.assertEqual(fx.poses(memory.batch(fx)), [left, right])

    def test_only_known_names_have_a_model(self):
        self.assertEqual([library_name(name) for name in ('asmoke', 'a2smoke3', 'az1tri', 'aztri', 'ashadow', 'auto1', 'marker', '')],
                         ['asmoke', 'a2smoke', 'az1tri', 'aztri', 'ashadow', None, None, None])

    def test_cars_outside_the_render_list_are_switched_off(self):
        memory = Capture()
        fx, cars = LiveEffects(memory), [{'id': 'scene:2', 'entry': 2}]
        self.assertEqual(fx.switched_off(memory.batch(fx), cars), [])
        memory.pack(1024 + 8, 'I', 0xc0006000)      # like the ghost before the first record
        self.assertEqual(fx.switched_off(memory.batch(fx), cars), ['scene:2'])
        for data, broken in (({}, cars), (memory.batch(fx), [{'id': 'scene:9', 'entry': 9}])):
            with self.assertRaises(EffectsSceneChanged):
                fx.switched_off(data, broken)

    def test_reject_replaced_pointer_model_and_incomplete_or_reordered_roster(self):
        for address, value in [(1024, 0x5000), (0x4000, 2), (0x4004, 0x8001),
                               (1024 + LIST_BYTES + 16, 0xffff0000),
                               (1024 + LIST_BYTES + 3 * ENTRY.size + 24, 3)]:
            memory = Capture()
            fx = LiveEffects(memory)
            memory.pack(address, 'I', value)
            with self.assertRaises(EffectsSceneChanged):
                fx.poses(memory.batch(fx))
        with self.assertRaises(EffectsSceneChanged):
            fx.poses({})
        memory = Capture()
        memory.pack(0x3014, 'I', 0x10000)
        with self.assertRaises(EffectsSceneChanged):
            LiveEffects(memory)
        memory = Capture()
        memory.pack(1024 + LIST_BYTES + ENTRY.size + 24, 'I', 1)
        with self.assertRaises(EffectsSceneChanged):
            LiveEffects(memory)


if __name__ == '__main__':
    unittest.main()
