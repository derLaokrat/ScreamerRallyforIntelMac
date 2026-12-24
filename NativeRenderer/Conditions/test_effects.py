# SPDX-License-Identifier: GPL-3.0-only
"""Synthetic scene lists, actor poses and original material contracts."""
import json
from pathlib import Path
import struct
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from effect_meshes import _append_scene, _material
from live_effects import LiveEffects, EffectsSceneChanged, LINKS, ENTRY, LIST_BYTES
from original_3dfx import sha


class Capture:
    def __init__(self, game='rally'):
        self.data = bytearray(65536)
        self.addresses = {LINKS[game][0] - LIST_BYTES: 1024, LINKS[game][1]: 80}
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
        self.sha256 = sha(self.data)

    def pack(self, at, fmt, *args):
        struct.pack_into('<' + fmt, self.data, at, *args)

    def link(self, address, length):
        return self.addresses[address]

    def rd32(self, at):
        return struct.unpack_from('<I', self.data, at)[0]

    pointer = rd32

    def translate_pointer(self, value):
        return value

    def readable(self, at, length):
        return 0 <= at <= len(self.data) - length

    def bytes(self, at, length):
        return bytes(self.data[at:at + length])

    def batch(self, fx):
        return {start: self.bytes(start, length) for start, length in fx.ranges()}


class EffectTests(unittest.TestCase):
    def test_live_activation_reuse_billboards_and_all_part_slots(self):
        for game in LINKS:
            memory = Capture(game)
            fx = LiveEffects(memory, game)
            self.assertEqual(fx.shadows, {1: ['fx:1:0', 'fx:1:1']})
            self.assertEqual(len(fx.ranges()), 2)
            left, right = fx.poses(memory.batch(fx))
            self.assertEqual([left['id'], right['id']], ['fx:1:0', 'fx:1:1'])
            self.assertEqual(left['position'], [30, 50, 85])
            self.assertEqual(right['position'], [30, 55, 80])
            self.assertAlmostEqual(right['rotation'][3], 1)
            self.assertNotIn('billboard_angles', left)
            self.assertEqual(left['animation'], 123)
            memory.pack(1028, 'I', 0x5000)
            smoke = fx.poses(memory.batch(fx))[-1]
            self.assertEqual(smoke['id'], 'fx:0:0')
            self.assertEqual(smoke['billboard_angles'], [0, 2047, 0])
            self.assertEqual(smoke['animation'], -1)
            memory.pack(0x5020, 'i', 32768)
            self.assertEqual(fx.poses(memory.batch(fx))[-1]['animation'], 32768)
            memory.pack(1028, 'I', 0x40005000)
            self.assertEqual(fx.poses(memory.batch(fx)), [left, right])

    def test_cars_outside_the_render_list_are_switched_off(self):
        memory = Capture()
        fx, cars = LiveEffects(memory, 'rally'), [{'id': 'scene:2'}]
        self.assertEqual(fx.switched_off(memory.batch(fx), cars), [])
        memory.pack(1024 + 8, 'I', 0xc0006000)      # like the ghost before the first record
        self.assertEqual(fx.switched_off(memory.batch(fx), cars), ['scene:2'])
        for data, broken in (({}, cars), (memory.batch(fx), [{'id': 'scene:9'}])):
            with self.assertRaises(EffectsSceneChanged):
                fx.switched_off(data, broken)

    def test_reject_replaced_pointer_model_and_incomplete_or_reordered_roster(self):
        for address, value in [(1024, 0x5000), (0x4000, 2), (0x4004, 0x8001),
                               (1024 + LIST_BYTES + 16, 0xffff0000),
                               (1024 + LIST_BYTES + 3 * ENTRY.size + 24, 3)]:
            memory = Capture()
            fx = LiveEffects(memory, 'rally')
            memory.pack(address, 'I', value)
            with self.assertRaises(EffectsSceneChanged):
                fx.poses(memory.batch(fx))
        with self.assertRaises(EffectsSceneChanged):
            fx.poses({})
        memory = Capture()
        memory.pack(0x3014, 'I', 0x10000)
        with self.assertRaises(EffectsSceneChanged):
            LiveEffects(memory, 'rally')
        memory = Capture()
        memory.pack(1024 + LIST_BYTES + ENTRY.size + 24, 'I', 1)
        with self.assertRaises(EffectsSceneChanged):
            LiveEffects(memory, 'rally')

    def test_alpha_modulation_key_and_frame_aliases(self):
        bank = SimpleNamespace(resolve=lambda record, mode, textures: record)
        for mode, grey, expected in [(7, True, 'modulate2x'), (7, False, 'alpha'),
                                     (1, False, 'opaque'), (3, False, 'source_color')]:
            batch = _material(dict(mode=mode, type=0x120, texture_records=[1, 0, 1]),
                              bank, [{'grey_blend': grey}] * 2)
            self.assertEqual(batch['blend_mode'], expected)
            self.assertEqual(batch['alpha_test'], mode in (1, 3))
            self.assertEqual(batch['animation_textures'], [1, 0, 1])

    def test_append_preserves_existing_car_batches_and_normals(self):
        memory = Capture()
        fx = LiveEffects(memory, 'rally')
        extractor = SimpleNamespace(
            memory=memory, model=lambda index: {'levels': [[8, 16]]},
            part=lambda model, offset: dict(vertices=[[0, 0, 0], [1, 0, 0], [0, 1, 0]],
                                           uv=[[0., 0.]] * 3,
                                           polygons=[dict(material=5, vertices=[0, 1, 2])]),
            material=lambda model, offset: dict(mode=7, type=0x120, texture_records=[0]))
        bank = SimpleNamespace(resolve=lambda record, mode, textures: record)
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder)
            (base / 'effects').mkdir()
            path = base / 'scene.json'
            scene = dict(provenance={'ram_sha256': memory.sha256}, files_sha256={}, statistics={},
                         textures=[dict(grey_blend=False)], batches=[dict(instance_id='scene:2')],
                         dynamic_instances=[dict(id='scene:2', model=1)])
            for name, size in [('vertices', 36), ('indices', 4), ('normals', 12)]:
                file = name + '.bin'
                data = bytes(3 * size)
                (base / file).write_bytes(data)
                scene[name] = dict(file=file, count=3)
                scene['files_sha256'][file] = sha(data)
            path.write_text(json.dumps(scene))
            with patch.dict(sys.modules, {'extract_track': SimpleNamespace(color565=None)}):
                _append_scene(path, extractor, fx, bank)
            out = json.loads(path.read_text())
            self.assertEqual(out['batches'][:1], scene['batches'])
            self.assertEqual(out['dynamic_instances'], scene['dynamic_instances'])
            self.assertEqual(len(out['effect_instances']), 3)
            self.assertEqual(out['normals']['count'], out['vertices']['count'])
            self.assertEqual(out['vertices']['count'], 12)
            self.assertEqual(out['indices']['count'], 12)
            for name, digest in out['files_sha256'].items():
                self.assertEqual(sha((base / name).read_bytes()), digest)
            self.assertEqual([b['first_index'] for b in out['batches'][1:]], [3, 6, 9])
            indices = (base / out['indices']['file']).read_bytes()
            self.assertEqual(struct.unpack_from('<9I', indices, 12), tuple(range(3, 12)))


if __name__ == '__main__':
    unittest.main()
