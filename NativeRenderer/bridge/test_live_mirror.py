# SPDX-License-Identifier: GPL-3.0-only
"""No game data or process required. Exercise a single completed frame."""
import struct
from types import SimpleNamespace
import unittest
from unittest.mock import Mock

import test_live_bridge
from live_bridge import LiveMirror, NotReady


class RearCameraTests(unittest.TestCase):
    def setUp(self):
        feed, data, info = test_live_bridge.BatchTests().wait_fixture()
        self.feed, self.data = feed, data
        feed.api = Mock(native_batch=True)
        feed.api.batch.return_value = data, info
        feed.owner, self.rear = 0x330000, 0x340000
        feed.camera_address = feed.owner + 0xa64
        feed.epoch_key = (2, 0, 2, 6, 0, 0)
        feed.cars = []
        shadows = {}
        table = bytearray(4 * 28)
        pool = bytearray(data[feed.address['cars']])
        for i in (0, 1):
            body, shadow = 2 * i + 1, 2 * i
            address = 0x420000 + i * 0x100
            feed.cars.append(dict(id=f'scene:{body}', name='auto1', guest_address=address, model=9))
            data[address] = struct.pack('<9I', 9, 1, 0, 0, 0, 0, 0, 0, 0)
            struct.pack_into('<8s4xII4xI', table, body * 28, b'auto1', address, address + 64, body)
            struct.pack_into('<I4xI', pool, i * 0xcc8 + 0xbf0, body, shadow)
            shadows[shadow] = [f'fx:{shadow}:0']
        memory = SimpleNamespace(link=feed.layout.link, pointer=lambda address: self.rear,
                                 readable=lambda address, size: address + size <= 16 * 1024**2)
        self.memory = memory
        self.effects = SimpleNamespace(shadows=shadows)
        feed.visibility.shadows = shadows
        feed.mirror = LiveMirror(memory, 'rally', feed.owner, feed.cars, self.effects)
        first = feed.visibility.followed = feed.address['cars']
        data[first] = pool
        data[first + 0xbf0] = struct.pack('<I4xI', 1, 0)
        data[feed.address['view']] = struct.pack('<I', feed.owner)
        data[feed.address['scene']] = table
        data[feed.address['mirror_enabled']] = struct.pack('<I', 1)
        data[feed.owner + 0xadc] = struct.pack('<I', first)
        data[feed.owner + 0xae4] = struct.pack('<I', 2)
        data[feed.mirror.slot] = struct.pack('<I', self.rear)
        data[self.rear + 0x1c] = struct.pack('<I', 70)
        for start, size in feed.ranges():
            data.setdefault(start, bytearray(size))
        raw = data[self.rear + 0xa64]
        struct.pack_into('<6i', raw, 0, 0, 1024, 0, 7, 11, 13)
        struct.pack_into('<I4xI', raw, 0x78, first + 0xcc8, 5)

    def test_each_camera_hides_its_own_body_and_shadow(self):
        pose = self.feed.read()
        self.assertEqual(pose['hidden_instance_ids'], ['scene:1', 'fx:0:0'])
        rear = pose['mirror_camera']
        self.assertEqual(rear['hidden_instance_ids'], ['scene:3', 'fx:2:0'])
        self.assertEqual(rear['angles'], [0, 1024, 0])
        self.assertEqual(rear['origin'], [7, 11, 13])
        self.assertAlmostEqual(rear['position'][2], 13 - 128)
        self.assertEqual(rear['projection'], dict(width=640, height=70, fx=256, fy=128,
                                                 cx=319, cy=45, near=128))
        self.assertEqual(pose['camera']['projection']['height'], 480)
        self.assertEqual(self.feed.api.batch.call_count, 1)
        self.data[self.feed.owner + 0xae4] = struct.pack('<I', 4)
        chase = self.feed.read()
        self.assertEqual(chase['hidden_instance_ids'], [])
        self.assertEqual(chase['mirror_camera'], rear)
        self.feed.invalidate()
        self.assertIsNone(self.feed.mirror)

    def test_opt_in_pair_uses_camera_slot_one_and_separate_visibility(self):
        feed, data = self.feed, self.data
        feed.allow_split = True
        second = feed.second_owner = 0x360000
        data[feed.address['view'] + 4] = struct.pack('<I', second)
        data[feed.address['flags']] = struct.pack('<I', 0x41)
        # Both views ask for half of the 400 rows.
        data[feed.owner + 0x1c] = data[second + 0x1c] = struct.pack('<I', 400)
        data[feed.owner + 0xae0] = struct.pack('<I', 0x29)
        raw = data[second + 0xa64] = bytearray(data[self.rear + 0xa64])
        struct.pack_into('<6i', raw, 0, 0, 512, 0, 23, 29, 31)
        struct.pack_into('<I', raw, 0x7c, 0x29)
        pose = feed.read()
        self.assertIsNone(pose['mirror_camera'])
        self.assertFalse(pose['mirror_enabled'])
        self.assertEqual(pose['hidden_instance_ids'], ['scene:1', 'fx:0:0'])
        lower = pose['second_camera']
        self.assertEqual(lower['origin'], [23, 29, 31])
        self.assertEqual(lower['hidden_instance_ids'], ['scene:3', 'fx:2:0'])
        self.assertEqual(lower['projection'], pose['camera']['projection'])
        self.assertEqual(lower['projection']['height'], 240)
        self.assertAlmostEqual(lower['projection']['cy'], 128 * 1.2)      # 65 % of 198 rows, without a fraction
        self.assertIn((second + 0xa64, len(raw)), feed.ranges())
        self.assertNotIn((self.rear + 0xa64, len(raw)), feed.ranges())
        struct.pack_into('<I', raw, 0x80, 6)
        self.assertEqual(feed.read()['second_camera']['hidden_instance_ids'], [])
        for options in (0x29, 0x09), (0x09, 0x29):
            data[feed.owner + 0xae0] = struct.pack('<I', options[0])
            struct.pack_into('<I', raw, 0x7c, options[1])
            self.assertIsNone(feed.read()['camera'])
        data[feed.owner + 0xae0] = struct.pack('<I', 0x29)
        self.assertIsNotNone(feed.read()['camera'])
        data[second + 0x1c] = struct.pack('<I', 70)
        self.assertIsNone(feed.read()['camera'])
        data[feed.address['view'] + 4] = struct.pack('<I', feed.owner)
        self.assertIsNone(feed.read()['camera'])
        self.assertIsNone(feed.second_owner)
        self.assertIsNone(feed.epoch_key)

    def test_split_screen_replaces_both_native_cameras_with_combined_frame(self):
        self.data[self.feed.address['flags']] = struct.pack('<I', 0x40)
        pose = self.feed.read()
        self.assertIsNone(pose['mirror_camera'])
        self.assertIsNone(pose['camera'])
        self.assertIsNone(self.feed.mirror)

    def test_disabled_offline_or_invalid_rear_record_keeps_primary_view(self):
        feed = self.feed
        for address, value in [(feed.address['mirror_enabled'], 0), (feed.owner + 0xae4, 1),
                               (feed.mirror.slot, self.rear + 4), (self.rear + 0x1c, 0),
                               (feed.address['flags'], 0x80)]:
            with self.subTest(address=address):
                old = self.data[address]
                self.data[address] = struct.pack('<I', value)
                pose = feed.read()
                self.assertIsNone(pose['mirror_camera'])
                self.assertIsNotNone(pose['camera'])
                self.data[address] = old
        raw = self.data[self.rear + 0xa64]
        for offset, value in [(0, 2048), (0x78, 0xffffffff), (0x80, 2)]:
            old = raw[:]
            struct.pack_into('<I', raw, offset, value)
            self.assertIsNone(feed.read()['mirror_camera'])
            raw[:] = old
        for invalid in (0, 0xffffffff, feed.owner):
            self.rear = invalid
            mirror = LiveMirror(self.memory, 'rally', feed.owner, feed.cars, self.effects)
            self.assertFalse(list(mirror.ranges()))

    def test_changing_primary_shadow_cannot_hide_an_arbitrary_effect(self):
        struct.pack_into('<I', self.data[self.feed.address['cars']], 0xbf8, 999)
        with self.assertRaises(NotReady):
            self.feed.read()

    def test_mismatched_but_valid_shadow_is_rejected(self):
        self.data[self.feed.address['cars'] + 0xbf0] = struct.pack('<I4xI', 1, 2)
        with self.assertRaises(NotReady):
            self.feed.read()

    def test_s2_mode_six_uses_s2_stride_and_current_followed_record(self):
        feed = self.feed
        mirror = LiveMirror(self.memory, 'screamer2', feed.owner, feed.cars, self.effects)
        self.assertIn((mirror.pool, 2 * 0xcc0), list(mirror.ranges()))
        struct.pack_into('<I4xI', self.data[mirror.pool], 0xcc0 + 0xbf0, 3, 2)
        self.data[feed.owner + 0xadc] = struct.pack('<I', mirror.pool + 0xcc0)
        pose = dict(camera_mode=6, mirror_enabled=False)
        mirror.update(pose, self.data)
        self.assertEqual(pose['hidden_instance_ids'], ['scene:3', 'fx:2:0'])
        self.data[feed.owner + 0xadc] = struct.pack('<I', mirror.pool + 0xcc8)
        with self.assertRaises(NotReady):
            mirror.update(pose, self.data)
