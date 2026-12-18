"""Exercise S2's actual pose feed using an isolated synthetic wait snapshot."""
import struct
import unittest

import test_s2_live
from live_bridge import ANIMATION_CLOCK, NotReady


class AnimatedCarFeed(unittest.TestCase):
    def test_opponent_wheel_motion_and_slot_guard(self):
        feed, data = test_s2_live.Guards().cached_fixture()
        feed.cars[0]['name'] = 'auto3'
        feed.car_layout = {'scene:0': ('brx', 'body')}
        address = feed.cars[0]['guest_address']
        self.assertIn((address, 128), feed.ranges())
        table = bytearray(28)
        struct.pack_into('<8s4xII4xI', table, 0, b'auto3', address, address + 64, 0)
        data[feed.address['scene']] = table
        raw = bytearray(128)
        struct.pack_into('<II', raw, 0, 10, 1)
        data[address] = raw
        first = feed.read()['instances'][0]
        struct.pack_into('<i', raw, 32, 2048)
        struct.pack_into('<3fI', raw, 48, 2., 0., 5., 53210)
        struct.pack_into('<6i', raw, 72, 512, 0, 0, 0, 40, 0)
        data[feed.layout.link(ANIMATION_CLOCK)] = struct.pack('<I', 0x11605)
        current = feed.read()
        second = current['instances'][0]
        self.assertEqual(first['rotation'], second['rotation'])
        self.assertEqual(first['parts'][1], second['parts'][1])
        self.assertNotEqual(first['parts'][0]['rotation'], second['parts'][0]['rotation'])
        self.assertEqual(second['parts'][0]['position'], [0, 40, 0])
        self.assertEqual(second['animation'], 2048)
        self.assertEqual(second['reflection_phase'], 53210)
        self.assertEqual(current['animation_clock'], 0x1605)
        table[4] = ord('9')
        with self.assertRaises(NotReady):
            feed.read()
        self.assertFalse(feed.car_layout)
        self.assertIsNone(feed.epoch_key)
