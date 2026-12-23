"""Optional original visual variants must keep this race's live pose guards."""
import copy
import json
from pathlib import Path
import subprocess
import tempfile
import time
import unittest

from asset_jobs import export_conditions, run_job, validate_conditions


class OriginalVariantPublication(unittest.TestCase):
    def scene(self, folder):
        folder.mkdir(parents=True)
        (folder / 'vertices.bin').write_bytes(bytes(36))
        (folder / 'indices.bin').write_bytes(bytes(12))
        value = {'schema': 'screamer-scene/v1', 'provenance': {'ram_sha256': 'a' * 64},
                 'vertices': {'file': 'vertices.bin', 'count': 1},
                 'indices': {'file': 'indices.bin', 'count': 3},
                 'dynamic_instances': [{'id': 'scene:157', 'model': 1590}]}
        path = folder / 'scene.json'
        path.write_text(json.dumps(value))
        return path, value

    def test_usable_night_and_exact_captured_model_identity(self):
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            world, _ = self.scene(folder / 'world')
            cars, base = self.scene(folder / 'night/cars')
            sky = folder / 'night/sky.png'
            sky.write_bytes(b'synthetic only')
            value = {'schema': 'screamer-original-conditions/v1', 'original': 'day',
                     'night': {'available': True, 'world_scene': str(world),
                               'cars_scene': str(cars), 'sky_texture': str(sky)}}
            self.assertTrue(validate_conditions(folder, value, 'a' * 64, base)['night']['available'])
            different = copy.deepcopy(base)
            different['dynamic_instances'][0]['model'] += 1
            rejected = validate_conditions(folder, value, 'a' * 64, different)
            self.assertFalse(rejected['night']['available'])
            self.assertIn('identities', rejected['night']['reason'])
            escaped = copy.deepcopy(value)
            escaped['night']['sky_texture'] = str(folder.parent / 'sky.png')
            self.assertFalse(validate_conditions(folder, escaped, 'a' * 64, base)['night']['available'])

    def test_original_fog_validates_independently_of_missing_night(self):
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            world, _ = self.scene(folder / 'world')
            cars, base = self.scene(folder / 'cars')
            sky = folder / 'sky.png'
            sky.write_bytes(b'synthetic only')
            fog = {'available': True, 'world_scene': str(world), 'cars_scene': str(cars), 'sky_texture': str(sky),
                   'sky': {'enabled': False}, 'glide_fog': {'color_rgb': [184,184,184], 'table': [0]*64,
                                                          'w_scale': 1, 'far_distance': 25000}}
            value = {'schema': 'screamer-original-conditions/v1', 'original': 'fog',
                     'night': {'available': False, 'reason': 'Stadium has no Night sky'}, 'fog': fog}
            result = validate_conditions(folder, value, 'a' * 64, base)
            self.assertEqual(result['original'], 'fog')
            self.assertTrue(result['fog']['available'])
            self.assertFalse(result['night']['available'])
            bad = copy.deepcopy(value)
            bad['fog']['glide_fog']['table'][2] = True
            self.assertFalse(validate_conditions(folder, bad, 'a' * 64, base)['fog']['available'])
            self.assertTrue(value['fog']['available'])  # Validation never mutates its input.

    def test_optional_asset_failure_does_not_modify_baseline(self):
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            world, _ = self.scene(folder / 'world')
            before = world.read_bytes()
            result = export_conditions(folder, None)
            self.assertFalse(result['night']['available'])
            self.assertEqual(world.read_bytes(), before)
            self.assertEqual(json.loads((folder / 'condition-variants.json').read_text()), result)


class ParallelJob(unittest.TestCase):
    """World and cars are prepared side by side, and one failure ends both."""
    WAITS = """import pathlib, sys, time
folder = pathlib.Path(sys.argv[sys.argv.index('--output') + 1]).parent
(folder / (pathlib.Path(__file__).stem + '.started')).touch()
other = folder / {other!r}
limit = time.monotonic() + 20
while not other.exists():
    if time.monotonic() > limit: sys.exit(9)
    time.sleep(.01)
{then}
"""

    def run_with(self, world, cars):
        with tempfile.TemporaryDirectory() as name:
            job, tools = Path(name) / 'job', Path(name) / 'tools'
            job.mkdir()
            tools.mkdir()
            for file in ('ram.bin', 'metadata.json'):
                (job / file).write_bytes(b'{}')
            (tools / 'extract_track.py').write_text(self.WAITS.format(other='extract_cars.started', then=world))
            (tools / 'extract_cars.py').write_text(self.WAITS.format(other='extract_track.started', then=cars))
            started = time.monotonic()
            run_job(job, tools)
            self.assertTrue((job / 'condition-variants.json').is_file())
            return time.monotonic() - started

    def test_both_halves_run_at_the_same_time(self):
        self.run_with('', '')

    def test_a_failed_half_fails_the_race(self):
        with self.assertRaises(subprocess.CalledProcessError):
            self.run_with('sys.exit(3)', '')
        started = time.monotonic()
        with self.assertRaises(subprocess.CalledProcessError):
            self.run_with('time.sleep(60)', 'sys.exit(3)')
        self.assertLess(time.monotonic() - started, 30, 'the world has to stop with the cars')


if __name__ == '__main__':
    unittest.main()
