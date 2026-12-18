# SPDX-License-Identifier: GPL-3.0-only
"""Synthetic regression cases for the shared Rally/S2 reader and car banks."""
import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import live_parts
from original_3dfx import RawAssets
from rally import prepare_live_cars


class CarPoseTests(unittest.TestCase):
    def setUp(self):
        self.root = {'id': 'scene:1', 'guest_address': 4096, 'name': 'auto2', 'model': 92}
        self.table = bytearray(56)
        struct.pack_into('<8s4xII4xI', self.table, 28, b'auto2', 4096, 4160, 1)
        self.layout = {'scene:1': ('body', None, 'flx', 'frx', 'brx', 'blx')}
        self.raw = bytearray(64 + 32 * 6)
        struct.pack_into('<i', self.raw, 32, -1)

    def read(self):
        result = dict(self.root)
        live_parts.apply_live_fields(result, self.raw, self.table, self.layout)
        return result

    def test_spin_steering_suspension_are_independent_of_root_motion(self):
        self.assertEqual(list(live_parts.ranges([self.root], self.layout)), [(4096, len(self.raw))])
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
        for key, value in self.root.items():
            self.assertEqual(second[key], value)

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

    def test_changed_scene_or_partial_read_cannot_retarget_a_wheel(self):
        for field, value in ((0, 0), (16, 4161), (24, 0xffffffff)):
            original = self.table[:]
            struct.pack_into('<I', self.table, 28 + field, value)
            with self.assertRaises(ValueError):
                self.read()
            self.table = original
        self.raw.pop()
        with self.assertRaises(ValueError):
            self.read()

    def test_identity_compares_actual_slots_across_visual_variants(self):
        first = self.read()
        identity = live_parts.identity({'dynamic_instances': [first]})
        first['parts'][1]['slot'] = 1
        self.assertNotEqual(identity, live_parts.identity({'dynamic_instances': [first]}))


class OriginalCarMaterialTests(unittest.TestCase):
    def test_state_table_preserves_aliases_and_last_frame(self):
        with tempfile.TemporaryDirectory() as work:
            mlb = bytearray(1024)
            struct.pack_into('<5I', mlb, 0, 0x10, 32, 1, 1, 0)
            struct.pack_into('<2I128I', mlb, 32, 128, 0, *([640] * 127 + [641]))
            assets = RawAssets(bytes(128), mlb, bytes(520), work, single_model=True)
            frames = assets.animation_textures(assets.material(0))
            self.assertEqual(frames, [0] * 127 + [1])
            self.assertEqual(len(assets.textures), 2)

    def test_archive_failure_leaves_original_capture_intact(self):
        with tempfile.TemporaryDirectory() as work:
            base = Path(work)
            (base / 'cars').mkdir()
            descriptor = base / 'cars/scene.json'
            descriptor.write_text('untouched')
            with patch('rally.export_night_cars', side_effect=ValueError('bad bank')), patch('builtins.print'):
                class Memory:
                    def link(self, address, size): return address
                    def rd32(self, address): return 0
                self.assertFalse(prepare_live_cars(base, base, Memory(), game='rally'))
            self.assertEqual(descriptor.read_text(), 'untouched')
            self.assertEqual(list(base.iterdir()), [base / 'cars'])


if __name__ == '__main__':
    unittest.main()
