# SPDX-License-Identifier: GPL-3.0-only
"""Things of a course that turn or swing, from authored numbers."""
from collections import Counter
import struct
import unittest

import world_motion


def mirrored_frames(data, address):
    # Swapping the local Y and Z columns is a reflection. Each forward pose
    # occupies half of a 48-byte frame, with the inverse deliberately blank.
    for index in range(2):
        struct.pack_into('<12h', data, address + 0x1c + 48 * index,
                         16384, 0, 0, 0, 0, 16384, 0, 16384, 0, 7 * index, 1, 2)


class WorldMotionTests(unittest.TestCase):
    def test_every_frame_is_a_place_and_a_turn(self):
        data = bytearray(128)
        mirrored_frames(data, 0)
        frames, mirrored = world_motion.transform_frames(2, lambda start, size: data[start:start+size], 0, [[1, 0, 0], [0, 1, 0], [0, 0, 1]], [100, 200, 300])
        self.assertTrue(mirrored)
        self.assertEqual(len(frames), 2)
        self.assertEqual([round(value) for value in frames[0][:9]], [1, 0, 0, 0, 0, 1, 0, 1, 0])
        self.assertEqual([round(b - a) for a, b in zip(frames[0][9:], frames[1][9:])], [7, 0, 0])

    def test_folded_fans_only_are_exempt_from_culling(self):
        vertices = [(0, 0, 0), (1, 0, 0), (0, 1, 0), (2, 0, 0)]
        self.assertTrue(world_motion.polygon_double_sided(vertices, [0, 1, 2, 3], (0, 0, -1)))
        self.assertFalse(world_motion.polygon_double_sided(vertices, [0, 1, 2], (0, 0, -1)))
        self.assertFalse(world_motion.polygon_double_sided(vertices, [0, 2, 1], (0, 0, 1)))

    def test_malformed_or_unbounded_placements_are_rejected(self):
        data = bytearray(128)
        mirrored_frames(data, 0)
        struct.pack_into('<h', data, 0x1c, -16384)
        for count in (0, 2, 3, 257):
            with self.subTest(count=count), self.assertRaises(ValueError):
                world_motion.transform_frames(count, lambda start, size: data[start:start+size],
                                              0, [[1,0,0], [0,1,0], [0,0,1]], [0,0,0])
        with self.assertRaises(ValueError):
            world_motion.motion_fields(Counter(placement_frames=65536), [[0]*12], [], 0)


if __name__ == '__main__':
    unittest.main()
