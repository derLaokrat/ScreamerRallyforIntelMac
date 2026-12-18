# SPDX-License-Identifier: GPL-3.0-only
"""Synthetic geometry only. Exercise the archive and both RAM extraction paths."""
from collections import Counter
import hashlib
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

import world_motion
from s2 import NightWorld
from test_s2 import FakeAssets, grid_fixture

ROOT = Path(__file__).resolve().parents[1]


def mirrored_frames(data, address):
    # Swapping the local Y and Z columns is a reflection. Each forward pose
    # occupies half of a 48-byte frame, with the inverse deliberately blank.
    for index in range(2):
        struct.pack_into('<12h', data, address + 0x1c + 48 * index,
                         16384, 0, 0, 0, 0, 16384, 0, 16384, 0, 7 * index, 1, 2)


class WorldMotionTests(unittest.TestCase):
    def test_ram_world_placement_and_texture_animation_are_independent(self):
        for directory in (ROOT/'extractor', ROOT/'Games/screamer2/Runtime/extractor'):
            # The two tools use the same module names for different profiles.
            with self.subTest(directory=directory), patch.dict(sys.modules), \
                    patch.object(sys, 'path', [str(directory)] + sys.path), tempfile.TemporaryDirectory() as tmp:
                for name in ('extract_track', 'guest_memory', 'test_extract_track', 'texture_decode'):
                    sys.modules.pop(name, None)
                from extract_track import LINKS, SETUP_MODES, TrackExtractor
                from guest_memory import Snapshot
                from test_extract_track import ExtractionFixture
                _, ram, metadata = ExtractionFixture().fixture()
                # The low sixteen bits select placement 1. The low fourteen
                # bits select texture 0, followed by a deliberate repeated slot.
                struct.pack_into('<I', ram, LINKS['clock'], 0x18000)
                struct.pack_into('<i', ram, 0x403020, -1)
                struct.pack_into('<I', ram, 0x405010, 2)
                mirrored_frames(ram, 0x405200)
                struct.pack_into('<3i', ram, 0x4051b0 + 0x14, 0, 16384, 0)
                routine = next(address for address, mode in SETUP_MODES.items() if mode == 1)
                struct.pack_into('<I', ram, LINKS['dispatch'] + 0x40, routine)
                struct.pack_into('<2I', ram, 0x406000, 0x40, 0x100)
                struct.pack_into('<5I', ram, 0x406100, 3, 0, 0, 0, 1)
                for index in range(2):
                    record = LINKS['textures'] + index * 0x38
                    struct.pack_into('<I', ram, record, 1)
                    struct.pack_into('<5I', ram, record + 0x18, 8, 8, 3, 10, 0x408000 + 2*index)
                struct.pack_into('<2H', ram, 0x408000, 0, 0xffff)
                metadata['ram_sha256'] = hashlib.sha256(ram).hexdigest()
                out = Path(tmp)/'scene'
                scene = TrackExtractor(Snapshot(bytes(ram), metadata), with_textures=True).extract(out, {})
                batch, = scene['batches']
                self.assertFalse(batch['double_sided'])
                self.assertEqual(batch['animation'], -1)
                self.assertEqual(scene['animation_clock'], 0x8000)
                self.assertEqual(batch['animation_textures'], [2, 2, 3])
                self.assertEqual(batch['texture'], 2)
                for texture in scene['textures'][2:]:
                    self.assertEqual(texture['variant'], 'chroma-key')
                first, second = batch['transform_frames']
                self.assertEqual([round(v) for v in first], [0,-1,0, 0,0,1, 1,0,0, 8,21,30])
                self.assertEqual([round(v) for v in second[9:]], [8, 21, 37])
                self.assertAlmostEqual(scene['bounds']['min'][2], 37)
                self.assertEqual(struct.unpack_from('<3f', (out/'vertices.bin').read_bytes()), (0, 0, 0))
                self.assertEqual(struct.unpack('<6I', (out/'indices.bin').read_bytes()), (0, 2, 1, 0, 3, 2))

    def test_s2_alternate_bank_keeps_local_vertices_and_culling_per_polygon(self):
        class Animated(FakeAssets):
            def __init__(self):
                super().__init__()
                self.bank = bytearray(256)
                struct.pack_into('<I', self.bank, 20 + 12, 64)
                mirrored_frames(self.bank, 64)
                self.light.update(frames=[1, 2])
                self.textures *= 2

            def model(self, index):
                return dict(base=0, parts=1, levels=[[20], [0], [0]], animation_frames=2)

            def part(self, model, offset):
                part = super().part(model, offset)
                polygon, = part['polygons']
                polygon['record_normal'] = (0, 0, -1)
                part['polygons'].append(dict(polygon, record_normal=(0, 0, 0)))
                return part

            def animation_textures(self, material):
                return [0, 1]

        with tempfile.TemporaryDirectory() as tmp:
            scene = NightWorld(Animated(), grid_fixture(), tmp, clock=0x8000).export()
            self.assertEqual([b['double_sided'] for b in scene['batches']], [False, True])
            for batch in scene['batches']:
                self.assertEqual(batch['animation_textures'], [0, 1])
                self.assertEqual(batch['animation'], 0)
                self.assertEqual(batch['transform_frames'][1][9:], [17, 21, 32])
            self.assertEqual(scene['bounds']['min'], [17, 21, 32])
            self.assertEqual(struct.unpack_from('<3f', (Path(tmp)/'vertices.bin').read_bytes()), (0, 0, 0))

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
