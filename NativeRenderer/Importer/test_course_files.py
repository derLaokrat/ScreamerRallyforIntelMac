# SPDX-License-Identifier: GPL-3.0-only
"""The way of a course, the ground below it and the land around it, from authored numbers."""
from array import array
import json
import math
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
import zlib

import course_files
from course_files import LAND, Ground, across, join_halves, read_land, way


def circle(radius, count=12):
    """The nodes of a round course: every node with its place and two handles."""
    reach = 4/3*math.tan(math.pi/2/count)*radius
    data = struct.pack('<2I', count, 0)
    for n in range(count):
        angle = 2*math.pi*n/count
        x, z, ahead, aside = radius*math.cos(angle), radius*math.sin(angle), -math.sin(angle), math.cos(angle)
        before, after = (x-reach*ahead, z-reach*aside), (x+reach*ahead, z+reach*aside)
        data += struct.pack('<14i', 0, *map(round, (x, z, 0, 0, *before, 0, *after, 0, 0, 0, 0)))
    return data


def square(y, left=0., size=1000.):
    """Two triangles in a level square, with the nine numbers of each corner."""
    corners = [(left, y, 0.), (left+size, y, 0.), (left+size, y, size), (left, y, size)]
    return array('f', [value for corner in corners for value in (*corner, 0, 0, 1, 1, 1, 1)]), ((0, 1, 2), (0, 2, 3))


def land(corners=4, triangles=((0, 1, 2), (0, 2, 3)), magic=b'LAND'):
    places = [(0, 0, 0), (4, 0, 0), (4, 4, 65535), (0, 4, 65535)]       # column, row, height
    first = [t[0] for t in triangles]
    body = b''.join(struct.pack(f'<{corners}H', *(p[k] for p in places)) for k in range(3))
    body += struct.pack(f'<{4*corners}B', *[0]*corners, *[255]*corners, *[0]*corners, *[255]*corners)
    for values in ([b-a for a, b in zip([0]+first, first)], [t[1]-t[0] for t in triangles], [t[2]-t[0] for t in triangles]):
        body += struct.pack(f'<{len(triangles)}i', *values)
    return LAND.pack(magic, 1, 5, corners, len(triangles), -100., -200., 50., 10., 20.) + zlib.compress(body)


def card(x, z, angle, half=500., foot=0., high=1500., share=(0., 1.)):
    """An upright cut-out, or a piece of it, around a point."""
    ends = [half*(2*s-1) for s in share]
    (a, b), (c, d) = ((x+e*math.cos(angle), z+e*math.sin(angle)) for e in ends)
    return [(a, foot, b), (c, foot, d), (c, foot+high, d), (a, foot+high, b)]


class CourseTests(unittest.TestCase):
    def test_the_two_pictures_of_a_tree_stand_across_each_other(self):
        for turn in (0., .7, 2.):
            tree = [card(9000, -4000, turn), card(9000, -4000, turn+math.pi/2)]
            self.assertEqual(across(tree), [True, True])
            # each of them in two pieces, and a hedge beside it
            pieces = [card(9000, -4000, turn, share=share) for share in ((0, .5), (.5, 1))] + tree[1:]
            self.assertEqual(across([*pieces, card(9900, -4000, turn+1)]), [True, True, True, False])
        level = [(0, 0, 0), (900, 0, 0), (900, 0, 900), (0, 0, 900)]
        fence = [card(0, 500, 0), card(500, 0, math.pi/2), card(0, -500, 0), card(-500, 0, math.pi/2)]
        self.assertEqual(across([*fence, level]), [False]*5)
        self.assertEqual(across([card(0, 0, 0), card(0, 0, 1.5, foot=1400)]), [False, False])       # one above the other
        self.assertEqual(across([card(0, 0, 0), card(0, 0, .2)]), [False, False])                   # nearly the same
        self.assertEqual(across([]), [])

    def test_the_two_halves_of_a_tree_become_one(self):
        def half(foot, high, top, bottom, x=7000.):
            return [value for (a, y, b), u, v in zip(card(x, 300, 0, foot=foot, high=high), (0, 1, 1, 0), (bottom, bottom, top, top))
                    for value in (a, y, b, u, v, 1, 1, 1, 1)]
        tree = array('f', half(0., 1250., .5, 1.) + half(1000., 1250., 0., .5) + half(5000., 1000., 0., .5))
        self.assertEqual(join_halves(tree, range(12)), 2)
        heights = [tree[9*n+1] for n in range(12)]
        self.assertEqual(heights, [0, 0, 1125, 1125, 1125, 1125, 2250, 2250, 5000, 5000, 6000, 6000])     # and a leaf far above stays
        beside = array('f', half(0., 1250., .5, 1.) + half(1000., 1250., 0., .5, x=7050.))
        self.assertEqual(join_halves(beside, range(8)), 0)

    def test_the_way_has_equal_steps_and_closes(self):
        points = way(circle(10_000), step=500)
        steps = [math.dist(p, q) for p, q in zip(points, points[1:]+points[:1])]
        self.assertAlmostEqual(sum(steps), 2*math.pi*10_000, delta=60)
        self.assertLess(max(steps)-min(steps), 8)
        self.assertTrue(all(abs(math.hypot(*p)-10_000) < 25 for p in points))
        with self.assertRaises(ValueError):
            way(b'\x02\0\0\0' + bytes(4))

    def test_a_line_stays_on_its_own_level(self):
        low, triangles = square(100.)
        high, _ = square(900.)
        vertices = low + high
        ground = Ground(vertices, [*triangles, *(tuple(n+4 for n in t) for t in triangles)])
        self.assertEqual(sorted(ground.at(300, 700)), [(100.,), (900.,)])
        self.assertEqual([p[1] for p in ground.follow([(5000, 0), (100, 100), (400, 500), (5000, 0)])], [100, 100, 100, 100])

    def test_land_becomes_corners_and_triangles(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'somewhere.land'
            path.write_bytes(land())
            vertices, indices = read_land(path)
            self.assertEqual(list(indices), [0, 1, 2, 0, 2, 3])
            self.assertEqual([tuple(vertices[9*n:9*n+3]) for n in range(4)], [(-100, 10, -200), (100, 10, -200), (100, 20, 0), (-100, 20, 0)])
            self.assertEqual(tuple(vertices[5:9]), (0, 1, 0, 1))
            for damaged in (land(magic=b'SAND'), land(triangles=((0, 1, 7),)), land()[:LAND.size] + zlib.compress(b'short')):
                path.write_bytes(damaged)
                with self.assertRaises((ValueError, struct.error)):
                    read_land(path)

    def test_things_come_down_to_the_land_and_trees_grow_on_it(self):
        things = [{'name': '1:2:1:0', 'position': [10, 500, 30], 'angles': [1, 2, 3]}, {'name': '1:2:1:1', 'position': [40, 80, 60], 'angles': [0, 0, 0]}]
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / 'wales.json').write_text(json.dumps({'moved': {'1:2:1:0': [-420, .25, -.5]}, 'added': [[7, 1, 2, 3, 900], [7, 4, 5, 6, 0, .1, .2]]}))
            course = object.__new__(course_files.Course)
            course.landscape, course.map = Path(folder) / 'wales', b''
            with patch.object(course_files, 'map_objects', lambda data: iter(json.loads(json.dumps(things)))):
                placed = list(course.things())
                self.assertEqual([(t['name'], t['position'], t['slope']) for t in placed],
                                 [('1:2:1:0', [10, 80, 30], [.25, -.5]), ('1:2:1:1', [40, 80, 60], []), ('added:0', [1, 2, 3], []), ('added:1', [4, 5, 6], [.1, .2])])
                self.assertEqual((placed[2]['model'], placed[2]['angles'], placed[2]['listing']), (7, [0, 900, 0], 1))
                (Path(folder) / 'stadium.json').write_text(json.dumps({'hung': {'1:2:1:0': [70, 800, 90, 512]}}))
                course.landscape = Path(folder) / 'stadium'
                self.assertEqual([(t['position'], t['angles']) for t in course.things()], [([70, 800, 90], [0, 512, 0]), ([40, 80, 60], [0, 0, 0])])
                course.landscape = Path(folder) / 'sweden'
                self.assertEqual(list(course.things()), [{**thing, 'slope': []} for thing in things])

    def test_every_course_has_a_landscape_name(self):
        self.assertEqual(len(course_files.LANDSCAPES), course_files.COURSES)

    def test_guests_from_other_games(self):
        import library
        with tempfile.TemporaryDirectory() as folder:
            guests, root = Path(folder) / 'Guests', Path(folder) / 'library'
            (guests / 'course-7/textures').mkdir(parents=True)
            (guests / 'course-7/course.rally').write_bytes(b'road')
            (guests / 'guests.txt').write_text('7\t4\t2\tRing\tAsphalt\tAnother game\n')
            # Other looks for one of ours, and another one with a road of its own.
            for course in ('course-1', 'course-5'):
                (guests / course).mkdir()
                (guests / course / 'scene.json').write_text('painted anew')
                (root / course).mkdir(parents=True)
                (root / course / 'scene.json').write_text('as it was')
                (root / course / 'course.rally').write_bytes(b'the road of the game')
            (guests / 'course-5/course.rally').write_bytes(b'another road')
            # A third one, whose second kind of road is white now.
            road = struct.pack('<4sI4I', b'RSE4', 2, 3, 3, 2, 1) + struct.pack('<I', 2) + bytes(72) + b'pieces'
            (guests / 'course-2').mkdir()
            (guests / 'course-2/grounds.json').write_text('{"1": "F1ECDF"}')
            (root / 'course-2').mkdir()
            (root / 'course-2/course.rally').write_bytes(road)
            with patch.object(library, 'guests', return_value=guests):
                library.add_guests(root)
                library.add_guests(root)
            self.assertEqual((root / 'course-7/course.rally').read_bytes(), b'road')
            self.assertEqual((root / 'course-1/scene.json').read_text(), 'painted anew')
            self.assertEqual((root / 'course-1/course.rally').read_bytes(), b'the road of the game')
            self.assertEqual((root / 'course-5/course.rally').read_bytes(), b'another road')
            self.assertEqual((root / 'course-2/course.rally').read_bytes(), road[:96] + bytes.fromhex('dfecf100') + road[100:])
            self.assertTrue((root / 'guests.txt').is_file())


if __name__ == '__main__':
    unittest.main()
