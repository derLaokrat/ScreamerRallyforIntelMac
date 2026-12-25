# SPDX-License-Identifier: GPL-3.0-only
"""A course of Screamer Rally, read from the files of the game.

Every course has an archive with its map (MMP), its models (UNR), their pictures
(MLB) and palettes (HIC). The map is a grid of cells with the things that stand
in them. This module puts it all together into one scene for the app, once and
for all: a race needs nothing of its course from the running game.

The original has no ground beyond the verges, and much of what stands there hangs
in the air. A landscape of our own for every course joins the scene here (.land),
with a list of the plants and people that come down to it and follow its slopes, of
trees that grow on it besides, and of banners that hang elsewhere now (.json). All
of it is made from the data of the course, so it comes with the player's private
pack. Without it a course ends where it always did. The stadium has a hall around
it instead of a landscape, which the app builds by itself.

The layouts of map and models follow the notes of Rick Barber in
ScreamerRally-Recomp (GPL-3.0), docs/re/native/world.md and extract.md.
"""
from array import array
from collections import Counter, defaultdict
from itertools import accumulate, chain
import json
import math
from pathlib import Path
import shutil
import struct
import tempfile
import zlib

import materials
import world_motion
from original_3dfx import RawAssets, archive_entry, require, rgb565, rotation, sha, transform, write_array

SCHEMA = 'screamer-scene/v1'
TITLE = 'Screamer Rally: course'
COURSES = 7
NOTHING = (0, 0xffffffff)
MOST_VERTICES = 3_000_000
OPAQUE, KEYED, FLAT, KEYED_LIGHT, ENVIRONMENT = 0, 1, 2, 3, 5
ROAD = 0                                        # the first list of a cell holds the road itself
LANDSCAPES = ('wales', 'sweden', 'china', 'canada', 'italy', 'arizona', 'stadium')
LAND = struct.Struct('<4s4I5d')                 # LAND, 1, rows of the grid, corners, triangles; left, top, cell, lowest, highest
STEP = 800.                                     # units between two points of the line along the road
HALVES = 400.                                   # units that the two halves of a tree overlap at most


def map_objects(data):
    """Everything that stands on a map: the road (listing 0) and the rest, cell by cell."""
    def words(at, count, kind='I'):
        require(0 <= at <= len(data) - 4*count, 'The map of a course ends too early')
        return struct.unpack_from(f'<{count}{kind}', data, at)

    for row, line in enumerate(words(0, 256)):
        if line in NOTHING:
            continue
        for column, cell in enumerate(words(line, 256)):
            if cell in NOTHING:
                continue
            lists, counts = words(cell, 2), words(cell + 0x14, 2)
            for listing, (at, count) in enumerate(zip(lists, counts)):
                require(count <= 100_000, 'A cell of a course holds too much')
                for index in range(count):
                    model, flags, *place = words(at + 0x40*index, 9, 'i')
                    yield {'name': f'{row}:{column}:{listing}:{index}', 'listing': listing, 'model': model, 'flags': flags,
                           'position': place[:3], 'angles': place[3:6], 'animation': place[6]}


def read_land(path):
    """The corners (place, place in the picture, normal, how much of it is there) and triangles of a landscape."""
    raw = Path(path).read_bytes()
    magic, version, rows, corners, triangles, left, top, cell, low, high = LAND.unpack_from(raw)
    require(magic == b'LAND' and version == 1 and 0 < corners < 1 << 20 and 0 < triangles < 1 << 21, 'Unknown landscape')
    data, at = zlib.decompress(raw[LAND.size:]), 0

    def take(kind, count):
        nonlocal at
        size = struct.calcsize(kind)*count
        values = struct.unpack_from(f'<{count}{kind}', data, at)
        at += size
        return values
    x, z, y = (take('H', corners) for _ in range(3))
    normals = [take('B', corners) for _ in range(3)]
    there, first = take('B', corners), list(accumulate(take('i', triangles)))
    second, third = take('i', triangles), take('i', triangles)
    require(at == len(data), 'A landscape of another size')
    vertices = array('f', chain.from_iterable(
        (left+a*cell, low+(high-low)*b/65535, top+c*cell, (a+.5)/rows, (c+.5)/rows, r/255, g/255, n/255, t/255)
        for a, b, c, r, g, n, t in zip(x, y, z, *normals, there)))
    indices = array('I', chain.from_iterable((a, a+b, a+c) for a, b, c in zip(first, second, third)))
    require(max(indices) < corners, 'A landscape without some of its corners')
    return vertices, indices


def uprights(cards):
    """The planes of upright cut-outs seen from above: a point, the direction, both ends along it, and foot and top.
    A plane often consists of several cut-outs, so each one says which of them it is, or None."""
    planes, members = [], []
    for corners in cards:
        a, b, c = corners[:3]
        p, q = [b[n]-a[n] for n in range(3)], [c[n]-a[n] for n in range(3)]
        x, y, z = p[1]*q[2]-p[2]*q[1], p[2]*q[0]-p[0]*q[2], p[0]*q[1]-p[1]*q[0]
        flat = math.hypot(x, z)
        members.append(None)
        if flat < 1 or abs(y) > .4*flat:
            continue
        along, feet = (-z/flat, x/flat), [corner[1] for corner in corners]
        for number, plane in enumerate(planes):
            (px, pz), (ux, uz) = plane['at'], plane['along']
            if abs(ux*along[1]-uz*along[0]) < .06 and abs((a[0]-px)*uz-(a[2]-pz)*ux) < 40:
                break
        else:
            number = len(planes)
            planes.append({'at': (a[0], a[2]), 'along': along, 'ends': [0., 0.], 'heights': [min(feet), max(feet)]})
        plane = planes[number]
        (px, pz), (ux, uz) = plane['at'], plane['along']
        reached = [(corner[0]-px)*ux+(corner[2]-pz)*uz for corner in corners]
        plane['ends'] = [min(plane['ends'][0], *reached), max(plane['ends'][1], *reached)]
        plane['heights'] = [min(plane['heights'][0], *feet), max(plane['heights'][1], *feet)]
        members[-1] = number
    return planes, members


def across(cards):
    """Which of the cut-outs stand across another one, near the middle of both, like the two pictures of a tree."""
    planes, members = uprights(cards)
    found = set()
    for i, one in enumerate(planes):
        for j, two in enumerate(planes[:i]):
            (ax, az), (ux, uz), (bx, bz), (vx, vz) = one['at'], one['along'], two['at'], two['along']
            turned = ux*vz-uz*vx
            shared = min(one['heights'][1], two['heights'][1])-max(one['heights'][0], two['heights'][0])
            if abs(turned) < .5 or shared < .3*min(plane['heights'][1]-plane['heights'][0] for plane in (one, two)):
                continue
            meets = (((bx-ax)*vz-(bz-az)*vx)/turned, one['ends']), (((bx-ax)*uz-(bz-az)*ux)/turned, two['ends'])
            if all(low+.2*(high-low) < at < high-.2*(high-low) for at, (low, high) in meets):
                found |= {i, j}
    return [number in found for number in members]


def join_halves(vertices, corners):
    """A tall tree is one picture on two things, one above the other, and in the original they overlap by half a meter.
    No two points at the same depth can both be seen, so there the tree would flicker. A corner that both halves
    have at the same point of the picture becomes one corner, and the picture goes on without a break."""
    shared = defaultdict(list)
    for corner in corners:
        x, y, z, u, v = vertices[9*corner:9*corner+5]
        shared[round(x), round(z), u, v].append((y, corner))
    joined = 0
    for places in shared.values():
        places.sort()
        while places:
            near = [place for place in places if place[0] < places[0][0]+HALVES]
            del places[:len(near)]
            if near[-1][0] > near[0][0]:
                joined += 1
                for _, corner in near:
                    vertices[9*corner+1] = (near[0][0]+near[-1][0])/2
    return joined


def way(data, step=STEP):
    """The line that the cars of the computer follow, as points from above with equal steps between them."""
    require(len(data) >= 4, 'A course without a way')
    count = struct.unpack_from('<I', data)[0]
    require(2 < count < 4096 and len(data) >= 8+56*count, 'A course without a way')
    # Each node: a flag, its place, an arrow, the next node, and the two handles of its curve.
    nodes = [struct.unpack_from('<14i', data, 8+56*n) for n in range(count)]
    curve = []
    for node, after in zip(nodes, nodes[1:]+nodes[:1]):
        p, q, a, b = node[1:3], node[8:10], after[5:7], after[1:3]
        for n in range(24):
            t = n/24
            curve.append(tuple((1-t)**3*p[k]+3*(1-t)**2*t*q[k]+3*(1-t)*t*t*a[k]+t**3*b[k] for k in (0, 1)))
    lengths = [math.dist(p, q) for p, q in zip(curve, curve[1:]+curve[:1])]
    total = sum(lengths)
    points, at, done = [], 0, 0.
    for n in range(max(3, round(total/step))):
        wanted = n*total/max(3, round(total/step))
        while done+lengths[at] < wanted:
            done += lengths[at]
            at += 1
        share, p, q = (wanted-done)/max(lengths[at], 1e-9), curve[at], curve[(at+1) % len(curve)]
        points.append((p[0]+(q[0]-p[0])*share, p[1]+(q[1]-p[1])*share))
    return points


class Ground:
    """How high the road is at a place, and what is drawn there. A bridge has two answers.

    Triangles: three corners each, and whatever is to be known about it."""
    CELL = 2048.

    def __init__(self, vertices, triangles):
        self.cells = defaultdict(list)
        for a, b, c, *about in triangles:
            corners = [tuple(vertices[9*n:9*n+3]) for n in (a, b, c)]
            (ax, _, az), (bx, _, bz), (cx, _, cz) = corners
            area = (bx-ax)*(cz-az)-(cx-ax)*(bz-az)
            if abs(area) < 1:
                continue
            for i in range(math.floor(min(ax, bx, cx)/self.CELL), math.floor(max(ax, bx, cx)/self.CELL)+1):
                for j in range(math.floor(min(az, bz, cz)/self.CELL), math.floor(max(az, bz, cz)/self.CELL)+1):
                    self.cells[i, j].append((corners, area, about))

    def at(self, x, z):
        for ((ax, ay, az), (bx, by, bz), (cx, cy, cz)), area, about in self.cells.get((math.floor(x/self.CELL), math.floor(z/self.CELL)), ()):
            u = ((x-ax)*(cz-az)-(cx-ax)*(z-az))/area
            v = ((bx-ax)*(z-az)-(x-ax)*(bz-az))/area
            if u > -1e-4 and v > -1e-4 and u+v < 1.0002:
                yield ay+u*(by-ay)+v*(cy-ay), *about

    def follow(self, points):
        """The points with their heights, which never jump from a bridge to the road below it."""
        line, last = [], None
        for x, z in points:
            known = sorted((height for height, *_ in self.at(x, z)), key=lambda y: abs(y-last) if last is not None else y)
            if known:
                last = known[0]
            line.append([x, last, z])
        first = next((p[1] for p in line if p[1] is not None), 0.)
        return [[round(x), round(first if y is None else y), round(z)] for x, y, z in line]


def of_the_road(batch):
    return batch['listing'] == ROAD and not batch['alpha_test'] and not batch.get('transform_frames')


class Course:
    """Collects the triangles of a course by what they are made of."""

    def __init__(self, game_root, track, output, landscapes):
        require(type(track) is int and 0 <= track < COURSES, 'Unknown course')
        self.track, self.output, self.landscape = track, Path(output), Path(landscapes) / LANDSCAPES[track]
        archive, name = Path(game_root) / f'GFX/MAP{track+1}2.DAT', f'MAP{track+1}'
        self.sources = {}
        self.map, models, pictures, palettes = (self.entry(archive, name + part) for part in ('H.MMP', 'H.UNR', '.MLB', '.HIC'))
        self.way = way(self.entry(Path(game_root) / f'DATA/MAP{track+1}.DAT', name + 'OPP.SPL'))
        self.assets = RawAssets(models, pictures, palettes, self.output)
        self.vertices, self.indices, self.batches = array('f'), {}, {}
        self.counts = Counter()
        self.low, self.high = [math.inf]*3, [-math.inf]*3

    def entry(self, archive, name):
        data, self.sources[name] = archive_entry(archive, name)
        return data

    def surface(self, material, thing):
        """The picture of a material and how to draw it. Pictures that move bring all of theirs."""
        mode = material['mode']
        if mode == FLAT:
            return None, [], 'opaque'
        texture = self.assets.texture(material, thing['animation'])
        frames = self.assets.animation_textures(material) if len(material['frames']) > 1 and mode != ENVIRONMENT else []
        return texture, frames, material['blend_mode']

    def add(self, thing):
        assets, bank = self.assets, self.assets.bank
        model, turned = assets.model(thing['model']), rotation(thing['angles'])
        (east, south), place = thing.get('slope') or (0, 0), thing['position']
        found = []
        for slot in range(model['parts']):
            offset = next((level[slot] for level in model['levels'] if level[slot]), None)
            if not offset:
                continue
            part = assets.part(model, offset)
            inner, shift = assets.placement(model, slot)
            points = [transform(turned, place, transform(inner, shift, point)) for point in part['vertices']]
            for point in points if east or south else ():
                point[1] += east*(point[0]-place[0])+south*(point[2]-place[2])
            frames, mirrored = None, False
            if model['animation_frames'] > 0:
                at = model['base'] + struct.unpack_from('<I', bank, model['base'] + model['levels'][0][slot] + 0xc)[0]
                frames, mirrored = world_motion.transform_frames(model['animation_frames'], lambda a, n: bank[a:a+n], at, turned, place)
            used = {index for polygon in part['polygons'] for index in polygon['indices']}
            for index in used:
                for axis, value in enumerate(points[index]):
                    require(math.isfinite(value) and abs(value) < 1e7, 'A course has an impossible corner')
                    self.low[axis], self.high[axis] = min(self.low[axis], value), max(self.high[axis], value)
            corners = part['vertices'] if frames else points
            found += [(slot, part, corners, polygon, frames, mirrored) for polygon in part['polygons']]
        cards = [n for n, (_, _, _, polygon, frames, _) in enumerate(found) if not frames and assets.material(polygon['material'])['mode'] in (KEYED, KEYED_LIGHT)]
        crossed = across([[found[n][2][index] for index in found[n][3]['indices']] for n in cards])
        crossed = {n for n, yes in zip(cards, crossed) if yes}
        for n, piece in enumerate(found):
            self.polygon(thing, *piece, n in crossed)
        self.counts['things'] += 1

    def polygon(self, thing, slot, part, corners, polygon, frames, mirrored, crossed):
        material = self.assets.material(polygon['material'])
        texture, pictures, blend = self.surface(material, thing)
        mode, both = material['mode'], world_motion.polygon_double_sided(part['vertices'], polygon['indices'], polygon['record_normal'])
        color = [value/255 for value in rgb565(polygon['color'])] + [1.] if mode == FLAT else [1.]*4
        key = (polygon['material'], texture, both, (thing['name'], slot) if frames else None, thing['animation'] if pictures else None, crossed)
        if key not in self.batches:
            batch = {'texture': texture, 'mode': mode, 'alpha_test': mode in (KEYED, KEYED_LIGHT), 'blend': blend != 'opaque', 'blend_mode': blend,
                     'double_sided': both, 'listing': thing['listing']}
            batch.update(world_motion.motion_fields(self.counts, frames, pictures, thing['animation']))
            if crossed:
                batch['across'] = True
            self.batches[key], self.indices[key] = batch, array('I')
        first = len(self.vertices)//9
        require(first + len(polygon['indices']) <= MOST_VERTICES, 'A course has too many corners')
        for index in polygon['indices']:
            u, v = part['uv'][index]
            self.vertices.extend((*corners[index], u/256, v/256, *color))
        for corner in range(1, len(polygon['indices']) - 1):
            b, c = first + corner, first + corner + 1
            self.indices[key].extend((first, c, b) if mirrored else (first, b, c))

    def road(self):
        """The line along the road, on its surface."""
        parts = [self.indices[key] for key, batch in self.batches.items() if of_the_road(batch)]
        return Ground(self.vertices, (triangle for part in parts for triangle in zip(part[::3], part[1::3], part[2::3]))).follow(self.way)

    def add_land(self):
        vertices, indices = read_land(self.landscape.with_suffix('.land'))
        shutil.copyfile(self.landscape.with_suffix('.jpg'), self.output / 'textures/land.jpg')
        first = len(self.vertices)//9
        self.vertices.extend(vertices)
        self.batches['land'] = {'texture': len(self.assets.textures), 'mode': OPAQUE, 'alpha_test': False, 'blend': False, 'blend_mode': 'opaque',
                                'double_sided': False, 'listing': 1, 'land': True}
        self.indices['land'] = array('I', (first+index for index in indices))
        self.assets.textures.append({'path': 'textures/land.jpg'})
        self.counts['land'] = len(indices)//3

    def things(self):
        """What stands on the map, on the ground of the landscape, and the trees that grow there besides."""
        path = self.landscape.with_suffix('.json')
        changes = {'moved': {}, 'added': [], 'hung': {}, **(json.loads(path.read_text()) if path.is_file() else {})}
        for thing in map_objects(self.map):
            if thing['name'] in changes['hung']:
                *thing['position'], turn = changes['hung'][thing['name']]
                thing['angles'] = [0, turn, 0]
            fall, *slope = changes['moved'].get(thing['name'], [0])     # by how much, and what it rises to the east and to the south
            thing['position'][1] += fall
            yield {**thing, 'slope': slope}
        for number, (model, x, y, z, turn, *slope) in enumerate(changes['added']):
            yield {'name': f'added:{number}', 'listing': 1, 'model': model, 'position': [x, y, z], 'angles': [0, turn, 0], 'animation': -1, 'slope': slope}

    def write(self):
        for thing in self.things():
            self.add(thing)
        require(self.batches, 'A course without anything in it')
        for key, batch in self.batches.items():
            if batch['alpha_test'] and not batch.get('transform_frames'):
                self.counts['joined'] += join_halves(self.vertices, set(self.indices[key]))
        line = self.road()
        if self.landscape.with_suffix('.land').is_file():
            self.add_land()
        indices, batches = array('I'), []
        for key, batch in self.batches.items():
            batches.append({**batch, 'first_index': len(indices), 'index_count': len(self.indices[key])})
            indices.extend(self.indices[key])
        scene = {'schema': SCHEMA, 'title': TITLE, 'course': {'track': self.track}, 'cull_back_faces': True,
                 'vertices': {'file': 'vertices.bin', 'count': len(self.vertices)//9, 'stride': 36, 'format': 'float32-le'},
                 'indices': {'file': 'indices.bin', 'count': len(indices), 'format': 'uint32-le'},
                 'batches': batches, 'textures': [materials.describe(self.track, texture) for texture in self.assets.textures],
                 'line': line, 'bounds': {'min': self.low, 'max': self.high},
                 'statistics': {**self.counts, 'triangles': len(indices)//3}, 'sources': self.sources}
        write_array(self.output / 'vertices.bin', self.vertices)
        write_array(self.output / 'indices.bin', indices)
        (self.output / 'scene.json').write_text(json.dumps(scene, separators=(',', ':')) + '\n')
        return scene


def export_course(game_root, track, output, landscapes):
    """Write one course into a new folder, or raise without leaving anything half done."""
    output = Path(output)
    require(not output.exists(), 'Refusing to overwrite a course')
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent, prefix='.course-') as folder:
        made = Path(folder) / 'course'
        made.mkdir()
        Course(game_root, track, made, landscapes).write()
        made.rename(output)
    return output
