# SPDX-License-Identifier: GPL-3.0-only
"""Validate private artwork recipes without game data or a GPU."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'RallyTextures'))
from compile_pack import plan


class KitTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.kit = Path(tmp.name).resolve() / 'kit'
        art = self.kit / 'Art'
        art.mkdir(parents=True)
        for name in ('impact', 'panel', 'cloud-detail'):
            (art / (name + '.png')).touch()
        self.sources = {'body': ['base.png', 16, 32, 1], 'lamp': ['lamp.png', 16, 32, 1],
                        'window': ['glass.rgba', 4, 8, 1], 'day': ['day.png', 32, 32, 'sky'],
                        'night': ['night.png', 32, 32, 'environment']}
        body = dict(art='panel', rect=[0, 0, .75, 1], mode='normal', flip=False, reference='body')
        self.layout = dict(body=body, lamp=dict(body, mode='lit'),
                           window=dict(body, mode='trim', art='', reference='window'))

    def compile(self):
        (self.kit / 'layout.json').write_text(json.dumps(self.layout))
        return plan(self.kit, self.sources)

    def test_layers(self):
        jobs = self.compile()
        self.assertEqual(jobs['lamp']['reference'], 'body')
        self.assertEqual(jobs['window']['mode'], 'glass')
        self.assertEqual((jobs['day']['variant'], jobs['night']['variant']), (1, 0))

    def test_bad_recipe(self):
        for field, value in [('art', '../panel'), ('art', 'missing'), ('rect', [.5, 0, .5, 1]),
                             ('rect', [0, 0, 1, 2]), ('reference', 'window'), ('mode', 'invalid'),
                             ('flip', 1)]:
            with self.subTest(field=field, value=value):
                body = self.layout['body']
                original = body[field]
                body[field] = value
                with self.assertRaises(ValueError):
                    self.compile()
                body[field] = original

    def test_link_outside_kit(self):
        target = self.kit.parent / 'outside.png'
        target.touch()
        (self.kit / 'Art/link.png').symlink_to(target)
        self.layout['body']['art'] = 'link'
        with self.assertRaises(ValueError):
            self.compile()


class SeamTests(unittest.TestCase):
    def test_reversed_uv_and_state_correspondence(self):
        from compile_pack import index_edges, match_edges, seam_plan
        a = {'vertices': [(0, 0, 0), (1, 0, 0), (0, 1, 0)], 'uv': [(0, 4), (8, 3), (4, 1)]}
        b = {'vertices': [(1, 0, 0), (0, 0, 0), (0, -1, 0)], 'uv': [(9, 0), (7, 0), (5, 5)]}
        edges = {}
        index_edges(edges, a, {'indices': [0, 1, 2]}, ('a', 'damaged'))
        index_edges(edges, b, {'indices': [0, 1, 2]}, ('b',))
        jobs = {key: {'reference': ref} for key, ref in [('a', 'a'), ('b', 'b'), ('damaged', 'a')]}
        result = seam_plan(set(match_edges(edges)), jobs)
        self.assertEqual(result['a'], [('b', 0, 4, 8, 3, 7, 0, 9, 0)])
        self.assertEqual(result['damaged'], result['a'])
        self.assertEqual(result['b'], [('a', 7, 0, 9, 0, 0, 4, 8, 3)])
        b['vertices'][2] = (0, 0, 1)
        index_edges(edges, b, {'indices': [0, 1, 2]}, ('ambiguous',))
        self.assertEqual(list(match_edges(edges)), [])


class TrackKitTests(unittest.TestCase):
    def test_atomic_tiles_and_allowlist(self):
        from track_pack import compile_tracks
        from original_3dfx import png
        with tempfile.TemporaryDirectory() as tmp:
            kit = Path(tmp) / 'kit'
            art = kit / 'Art'
            art.mkdir(parents=True)
            output = Path(tmp) / 'pack'
            (art / 'other.dat').write_bytes(b'ignored')
            (art / 'gravel.png').write_bytes(png(512, 512, bytes(512 * 512 * 4)))
            (art / 'verge.png').write_bytes(png(64, 32, bytes(64 * 32 * 4)))
            with self.assertRaises(ValueError):
                compile_tracks(kit, output)
            self.assertFalse(output.exists())
            (art / 'verge.png').write_bytes((art / 'gravel.png').read_bytes())
            compile_tracks(kit, output)
            self.assertEqual({f.name for f in output.iterdir()}, {'gravel.png', 'verge.png', 'manifest.json'})
            with self.assertRaises(ValueError):
                compile_tracks(kit, output)
