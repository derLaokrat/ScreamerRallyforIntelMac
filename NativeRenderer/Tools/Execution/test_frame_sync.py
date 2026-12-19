"""Exercise the three packaged bridge clients without a game or a network."""
import base64
import importlib.util
import json
from pathlib import Path
import unittest
from unittest.mock import Mock
from urllib.error import HTTPError


ROOT = Path(__file__).resolve().parents[2]
PROFILES = (("Games/screamer/Runtime/Tools", 0),
            ("Games/screamer2/Runtime/bridge", 1),
            ("bridge", 1))
HELPER = 0x201000


def clients():
    for folder, offset in PROFILES:
        spec = importlib.util.spec_from_file_location("live_api", ROOT / folder / "live_api.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        api = module.LiveAPI("http://127.0.0.1:9096")
        api.request = Mock()
        yield folder, offset, module, api


def response(**fields):
    result = dict(frame_sync=True, atomic_cpu_step=True, linear_eip=HELPER + 6,
                  registers={"eip": HELPER + 6}, capture_ns=159,
                  ranges=[dict(address=42, size=4, data=base64.b64encode(b"pose").decode())])
    result.update(fields)
    return json.dumps(result).encode(), {}


class FrameSyncTests(unittest.TestCase):
    def test_wait_uses_original_pcs_and_hit_time_even_after_a_long_wait(self):
        for folder, offset, module, api in clients():
            with self.subTest(folder=folder):
                api.request.return_value = response()
                data, info = api.batch([(42, 4)], HELPER)
                request = api.request.call_args.args[2]
                self.assertIs(request["frame_sync"], True)
                self.assertEqual(request["require_eip_ranges"],
                                 [dict(address=HELPER + i, size=1) for i in (offset, 6, 9)])
                self.assertEqual(data, {42: b"pose"})
                self.assertEqual(module.sample_time_ns(info, 100, 160), 159)

    def test_boot_reads_are_immediate_and_legacy_engines_keep_the_midpoint(self):
        for folder, _, module, api in clients():
            with self.subTest(folder=folder):
                payload, _ = response()
                legacy = json.loads(payload)
                del legacy["frame_sync"]
                api.request.return_value = json.dumps(legacy).encode(), {}
                api.batch([(42, 4)], 0, wait=False, full=True)
                self.assertEqual(set(api.request.call_args.args[2]), {"ranges"})
                _, info = api.batch([(42, 4)], HELPER)
                self.assertFalse(api.frame_sync)
                self.assertEqual(module.sample_time_ns(info, 100, 160), 130)

    def test_wrong_instruction_or_non_atomic_reply_fails_closed(self):
        for folder, _, module, api in clients():
            for fields in (dict(linear_eip=HELPER + 1), dict(registers={"eip": HELPER}),
                           dict(atomic_cpu_step=False)):
                with self.subTest(folder=folder, fields=fields):
                    api.request.return_value = response(**fields)
                    with self.assertRaises(module.SnapshotError):
                        api.batch([(42, 4)], HELPER)

    def test_stale_or_future_hit_never_becomes_a_fresh_pose(self):
        for folder, _, module, _ in clients():
            for timestamp in (None, True, 99, 161, 150.0):
                with self.subTest(folder=folder, timestamp=timestamp):
                    with self.assertRaises(module.SnapshotError):
                        module.sample_time_ns(dict(frame_sync=True, capture_ns=timestamp), 100, 160)

    def test_timeout_returns_no_pose_and_the_next_request_can_succeed(self):
        for folder, _, module, api in clients():
            with self.subTest(folder=folder):
                api.request.side_effect = [HTTPError(api.origin, 409, "No hit", {}, None), response()]
                with self.assertRaises(module.NotReady):
                    api.batch([(42, 4)], HELPER)
                self.assertEqual(api.batch([(42, 4)], HELPER)[0], {42: b"pose"})
