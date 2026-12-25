# SPDX-License-Identifier: GPL-3.0-only
"""A course of Screamer Rally, read from the files of the game.

Every course has an archive with its map (MMP), its models (UNR), their pictures
(MLB) and palettes (HIC). The map is a grid of cells with the things that stand
in them. This module puts it all together into one scene for the app, once and
for all: a race needs nothing of its course from the running game.

The original has no ground beyond the verges, and much of what stands there hangs
in the air. A landscape of our own for every course joins the scene here (.land),
with a list of the trees and people that come down to it, and of trees that grow on
it besides (.json). All of it is made from the data of the course, so it comes with
the player's private pack. Without it a course ends where it always did.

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
    """How high the road is at a place. A bridge has two answers."""
    CELL = 2048.

    def __init__(self, vertices, triangles):
        self.cells = defaultdict(list)
        for a, b, c in triangles:
            corners = [tuple(vertices[9*n:9*n+3]) for n in (a, b, c)]
            (ax, _, az), (bx, _, bz), (cx, _, cz) = corners
            area = (bx-ax)*(cz-az)-(cx-ax)*(bz-az)
            if abs(area) < 1:
                continue
            for i in range(math.floor(min(ax, bx, cx)/self.CELL), math.floor(max(ax, bx, cx)/self.CELL)+1):
                for j in range(math.floor(min(az, bz, cz)/self.CELL), math.floor(max(az, bz, cz)/self.CELL)+1):
                    self.cells[i, j].append((corners, area))

    def heights(self, x, z):
        for ((ax, ay, az), (bx, by, bz), (cx, cy, cz)), area in self.cells.get((math.floor(x/self.CELL), math.floor(z/self.CELL)), ()):
            u = ((x-ax)*(cz-az)-(cx-ax)*(z-az))/area
            v = ((bx-ax)*(z-az)-(x-ax)*(bz-az))/area
            if u > -1e-4 and v > -1e-4 and u+v < 1.0002:
                yield ay+u*(by-ay)+v*(cy-ay)

    def follow(self, points):
        """The points with their heights, which never jump from a bridge to the road below it."""
        line, last = [], None
        for x, z in points:
            known = sorted(self.heights(x, z), key=lambda y: abs(y-last) if last is not None else y)
            if known:
                last = known[0]
            line.append([x, last, z])
        first = next((p[1] for p in line if p[1] is not None), 0.)
        return [[round(x), round(first if y is None else y), round(z)] for x, y, z in line]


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
        for slot in range(model['parts']):
            offset = next((level[slot] for level in model['levels'] if level[slot]), None)
            if not offset:
                continue
            part = assets.part(model, offset)
            inner, shift = assets.placement(model, slot)
            points = [transform(turned, thing['position'], transform(inner, shift, point)) for point in part['vertices']]
            frames, mirrored = None, False
            if model['animation_frames'] > 0:
                at = model['base'] + struct.unpack_from('<I', bank, model['base'] + model['levels'][0][slot] + 0xc)[0]
                frames, mirrored = world_motion.transform_frames(model['animation_frames'], lambda a, n: bank[a:a+n], at, turned, thing['position'])
            used = {index for polygon in part['polygons'] for index in polygon['indices']}
            for index in used:
                for axis, value in enumerate(points[index]):
                    require(math.isfinite(value) and abs(value) < 1e7, 'A course has an impossible corner')
                    self.low[axis], self.high[axis] = min(self.low[axis], value), max(self.high[axis], value)
            corners = part['vertices'] if frames else points
            for polygon in part['polygons']:
                self.polygon(thing, slot, part, corners, polygon, frames, mirrored)
        self.counts['things'] += 1

    def polygon(self, thing, slot, part, corners, polygon, frames, mirrored):
        material = self.assets.material(polygon['material'])
        texture, pictures, blend = self.surface(material, thing)
        mode, both = material['mode'], world_motion.polygon_double_sided(part['vertices'], polygon['indices'], polygon['record_normal'])
        color = [value/255 for value in rgb565(polygon['color'])] + [1.] if mode == FLAT else [1.]*4
        key = (polygon['material'], texture, both, (thing['name'], slot) if frames else None, thing['animation'] if pictures else None)
        if key not in self.batches:
            batch = {'texture': texture, 'mode': mode, 'alpha_test': mode in (KEYED, KEYED_LIGHT), 'blend': blend != 'opaque', 'blend_mode': blend,
                     'double_sided': both, 'listing': thing['listing']}
            batch.update(world_motion.motion_fields(self.counts, frames, pictures, thing['animation']))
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
        parts = [self.indices[key] for key, batch in self.batches.items() if batch['listing'] == ROAD and not batch['alpha_test'] and not batch.get('transform_frames')]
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
        changes = json.loads(path.read_text()) if path.is_file() else {'moved': {}, 'added': []}
        for thing in map_objects(self.map):
            thing['position'][1] += changes['moved'].get(thing['name'], 0)
            yield thing
        for number, (model, x, y, z, turn) in enumerate(changes['added']):
            yield {'name': f'added:{number}', 'listing': 1, 'model': model, 'position': [x, y, z], 'angles': [0, turn, 0], 'animation': -1}

    def write(self):
        for thing in self.things():
            self.add(thing)
        require(self.batches, 'A course without anything in it')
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
