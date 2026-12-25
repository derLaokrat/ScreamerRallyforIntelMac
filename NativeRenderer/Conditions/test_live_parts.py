# SPDX-License-Identifier: GPL-3.0-only
"""Wheels and doors from an authored memory."""
import struct
import unittest

import live_parts


class CarPoseTests(unittest.TestCase):
    def setUp(self):
        self.names = ('body', None, 'flx', 'frx', 'brx', 'blx')
        self.raw = bytearray(64 + 32 * 6)
        struct.pack_into('<i', self.raw, 32, -1)

    def read(self):
        return live_parts.pose_fields(self.raw, self.names)

    def test_spin_steering_suspension_are_independent_of_root_motion(self):
        first = self.read()
        struct.pack_into('<6i', self.raw, 64 + 8, 0, 0, 0, 0, 9, 0)
        for slot in range(2, 6):
            struct.pack_into('<6i', self.raw, 64 + slot * 32 + 8, 512, 64 if slot <= 3 else 0, 0, 24, 30, -80)
        second = self.read()
        self.assertEqual([part['slot'] for part in second['parts']], [0, 2, 3, 4, 5])
        self.assertEqual(second['parts'][0]['position'], [0, 9, 0])
        self.assertFalse(second['parts'][0]['wheel'])
        self.assertEqual(first['parts'][0]['rotation'], second['parts'][0]['rotation'])
        for before, after in zip(first['parts'][1:], second['parts'][1:]):
            self.assertTrue(after['wheel'])
            self.assertNotEqual(before['rotation'], after['rotation'])
            self.assertAlmostEqual(after['rotation'][5], -1)
            self.assertAlmostEqual(after['rotation'][6], .195090322 if after['slot'] <= 3 else 0)

    def test_signed_animation_and_live_environment_lookup(self):
        self.assertEqual(self.read()['animation'], -1)
        struct.pack_into('<i', self.raw, 32, 0x60400)
        struct.pack_into('<3fI', self.raw, 48, -1.5, 0., 257.5, 53000)
        current = self.read()
        self.assertEqual(current['animation'], 0x60400)
        self.assertEqual(current['reflection_phase'], 53000)
        self.assertEqual(current['reflection_scroll'], [254 / 256, 2 / 256])
        struct.pack_into('<3fI', self.raw, 48, float('nan'), 0., float('inf'), 0xffffffff)
        self.assertEqual(self.read()['reflection_scroll'], [0., 0.])
        self.assertEqual(self.read()['reflection_phase'], 0)

    def test_a_part_that_is_missing_in_the_reading_is_no_part(self):
        with self.assertRaises((ValueError, struct.error)):
            live_parts.pose_fields(self.raw[:-1], self.names)


class PartNameTests(unittest.TestCase):
    """What the original calls the parts of a car, whichever of its three shapes has them."""

    def setUp(self):
        self.data = bytearray(16384)
        put = lambda at, form, *values: struct.pack_into('<' + form, self.data, at, *values)
        put(80, 'I', 512)                                       # the table of models
        put(512 + 4 * 92, 'I', 4096)                            # the model of the car
        put(4096 + 0x14, 'I', 3)
        put(4096 + 0x18, '3I', 256, 0, 0)                       # the first shape has the first part only
        put(4096 + 0x18 + 0x34, '3I', 0, 512, 0)                # the second one the second
        put(4096 + 256 + 0x68, '16s', b'body')
        put(4096 + 512 + 0x68, '16s', b'flx')
        put(1024 + 28, '8s4xII4xI', b'auto2', 8192, 8192 + live_parts.ROOT_SIZE, 1)
        self.car = {'id': 'scene:1', 'entry': 1, 'address': 8192, 'model': 92}

    link = lambda self, address, size=1: address
    readable = lambda self, address, size: address + size <= len(self.data)
    bytes = lambda self, address, size: bytes(self.data[address:address + size])
    rd32 = pointer = lambda self, address: struct.unpack_from('<I', self.data, address)[0]

    def test_names_come_from_the_first_shape_that_has_the_part(self):
        self.assertEqual(live_parts.part_names(self, [self.car], 1024, 80), {'scene:1': ('body', 'flx', None)})

    def test_another_thing_in_that_place_is_refused(self):
        with self.assertRaises(ValueError):
            live_parts.part_names(self, [dict(self.car, address=8160)], 1024, 80)


if __name__ == '__main__':
    unittest.main()
