"""The turntable of the menus: authored shapes only, no game data."""
from array import array
import json
from pathlib import Path
import struct
import tempfile
import unittest

import show_cars


class Turntable(unittest.TestCase):
    def test_it_joins_the_cars_as_flat_effects(self):
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            scene = {'vertices': {'file': 'v', 'count': 3}, 'normals': {'file': 'n', 'count': 3}, 'indices': {'file': 'i', 'count': 3}, 'textures': [{}], 'batches': [{}]}
            for file, words in (('v', 27), ('n', 9), ('i', 3)):
                (folder / file).write_bytes(bytes(4*words))
            show_cars.turntable(scene, folder)
            count = {kind: scene[kind]['count'] for kind in ('vertices', 'normals', 'indices')}
            self.assertEqual(count['vertices'], count['normals'])
            for kind, words in (('vertices', 9), ('normals', 3), ('indices', 1)):
                self.assertEqual((folder / scene[kind]['file']).stat().st_size, 4*words*count[kind])
            indices = struct.unpack(f'<{count["indices"]}I', (folder / 'i').read_bytes())
            batches = scene['batches'][1:]
            # The dial first, then its lines, then the shadow of the car.
            self.assertEqual([batch['instance_id'] for batch in batches], ['table:0']*4 + ['shadow:0'])
            self.assertEqual([batch['texture'] for batch in batches], [None]*4 + [1])
            used = [indices[batch['first_index']:batch['first_index']+batch['index_count']] for batch in batches]
            self.assertTrue(all(3 <= min(part) and max(part) < count['vertices'] and len(part) % 3 == 0 for part in used))
            self.assertEqual(sum(map(len, used)), count['indices']-3)
            self.assertEqual({item['id'] for item in scene['effect_instances']}, {'table:0', 'shadow:0'})
            self.assertTrue(all(0 <= item['model'] < 4096 for item in scene['effect_instances']))      # more than that, the app refuses
            picture = scene['textures'][1]
            pixels = (folder / picture['rgba_file']).read_bytes()
            self.assertEqual(len(pixels), 4*picture['width']*picture['height'])
            middle = 4*(picture['width']*picture['height']//2 + picture['width']//2)
            self.assertTrue(pixels[3] == 0 and pixels[middle+3] > 200)

    def test_an_unknown_game_leaves_nothing_behind(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            (root / 'STRT3FX.EXE').write_bytes(b'something else')
            with self.assertRaises(ValueError):
                show_cars.export_show(root, root / 'show')
            self.assertEqual([path.name for path in root.iterdir()], ['STRT3FX.EXE'])

    def test_the_world_is_out_of_sight(self):
        with tempfile.TemporaryDirectory() as name:
            show_cars.empty_world(Path(name) / 'world')
            scene = json.loads((Path(name) / 'world/scene.json').read_text())
            values = array('f')
            values.frombytes((Path(name) / 'world/vertices.bin').read_bytes())
            self.assertEqual(len(values), 9*scene['vertices']['count'])
            self.assertTrue(all(height < -1000 for height in values[1::9]))


if __name__ == '__main__':
    unittest.main()
