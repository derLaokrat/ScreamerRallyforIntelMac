"""Rally frame-wait integration. All scene and animation bytes are synthetic."""
import struct
import unittest
from unittest.mock import Mock

import test_live_bridge
from live_bridge import ANIMATION_CLOCK, NotReady


class AnimatedCarFeed(unittest.TestCase):
    def test_body_fixed_during_opponent_steering_and_phase_change(self):
        feed, data, info = test_live_bridge.BatchTests().wait_fixture()
        owner, address = 0x330000, 0x401000
        feed.owner = owner
        feed.camera_address = owner + 0xa64
        feed.cars = [{'id': 'scene:0', 'name': 'auto2', 'guest_address': address, 'model': 2}]
        feed.car_layout = {'scene:0': ('body', 'flx')}
        feed.epoch_key = (2, 0, 2, 6, 0, 0)
        for at, size in feed.ranges():
            data.setdefault(at, bytes(size))
        self.assertIn((address, 128), feed.ranges())
        data[feed.address['view']] = struct.pack('<I', owner)
        data[owner + 0xae4] = struct.pack('<I', 4)
        table = bytearray(28)
        struct.pack_into('<8s4xII4xI', table, 0, b'auto2', address, address + 64, 0)
        data[feed.address['scene']] = table
        raw = bytearray(128)
        struct.pack_into('<II', raw, 0, 2, 1)
        data[address] = raw
        feed.api = Mock(native_batch=True)
        feed.api.batch.return_value = data, info
        first = feed.read()['instances'][0]
        struct.pack_into('<i', raw, 32, 8192)
        struct.pack_into('<3fI', raw, 48, 2., 0., 5., 32100)
        struct.pack_into('<6i', raw, 104, 512, 64, 0, 0, 40, 0)
        data[feed.layout.link(ANIMATION_CLOCK)] = struct.pack('<I', 0x12345)
        current = feed.read()
        second = current['instances'][0]
        self.assertEqual(first['rotation'], second['rotation'])
        self.assertEqual(first['parts'][0], second['parts'][0])
        self.assertNotEqual(first['parts'][1]['rotation'], second['parts'][1]['rotation'])
        self.assertEqual(second['parts'][1]['position'], [0, 40, 0])
        self.assertEqual(second['animation'], 8192)
        self.assertEqual(second['reflection_phase'], 32100)
        self.assertEqual(current['animation_clock'], 0x2345)
        self.assertEqual(feed.api.batch.call_count, 2)
        # A newly allocated slot cannot consume the previous pose array.
        struct.pack_into('<I', table, 16, address + 128)
        with self.assertRaises(NotReady):
            feed.read()
        self.assertFalse(feed.car_layout)
        self.assertIsNone(feed.epoch_key)
