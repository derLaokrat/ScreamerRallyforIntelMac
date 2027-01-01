#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""A small course and five cars, for tests. Nothing here is from the game.

library() writes what Importer/library.py makes of the game, and saved() the names,
times and settings of somebody who has already won everything.
"""
import json
import math
from pathlib import Path
import random
import struct
import sys
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'Importer'))
import drive_files

IDENTITY = [1., 0., 0., 0., 1., 0., 0., 0., 1.]
POINTS = 120                    # of the course, once around
PARTS = [('body', (0, 20, 0)), ('hatch', (0, 20, 0)), ('nose', (0, 20, 0)), ('fli', (230, 109, -403)), ('flx', (230, 109, -403)), ('fai', (0, 20, 0)),
         ('rli', (230, 109, 437)), ('blx', (230, 109, 437)), ('fri', (-232, 109, -403)), ('frx', (-232, 109, -403)), ('rri', (-232, 109, 437)), ('brx', (-232, 109, 437))]


STRAIGHT, RADIUS = 40000, 12000
LENGTH = 2 * STRAIGHT + 2 * math.pi * RADIUS


def on_the_way(way):
    """Two straights and two half circles to the left: where one is there, and where one looks."""
    half, way = divmod(way % LENGTH, LENGTH / 2)
    turn = max(way - STRAIGHT, 0) / RADIUS
    x, z = RADIUS - RADIUS * math.cos(turn), -min(way, STRAIGHT) - RADIUS * math.sin(turn)
    return (x, z, turn) if half == 0 else (2 * RADIUS - x, -STRAIGHT - z, turn - math.pi)


def oval(points):
    """Once around, back to the first point."""
    for n in range(points + 1):
        yield on_the_way(n % points / points * LENGTH)


def around(point):
    """From a straight road along -z, with x to the left, to the oval."""
    x, z, heading = on_the_way(-point[2])
    return x + point[0] * math.cos(heading), point[1], z + point[0] * math.sin(heading)


def png(path, width, height, pixel):
    rows = b''.join(b'\0' + b''.join(bytes(pixel(x, y)) for x in range(width)) for y in range(height))
    chunk = lambda name, data: struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>2I5B', width, height, 8, 6, 0, 0, 0))
                     + chunk(b'IDAT', zlib.compress(rows, 6)) + chunk(b'IEND', b''))


def checker(one, two, size=8, alpha=lambda x, y: 255):
    return lambda x, y: (*(one if (x // size + y // size) % 2 else two), alpha(x, y))


class Mesh:
    def __init__(self, folder, bend=lambda point: point):
        """bend: where a point goes that is given along a straight road."""
        self.folder, self.vertices, self.normals, self.indices, self.batches, self.textures = folder, [], [], [], [], []
        self.bend, self.plants, self.terrain = bend, None, None

    def texture(self, name, size, pixel, **fields):
        png(self.folder / f'textures/{name}.png', *size, pixel)
        self.textures.append({'path': f'textures/{name}.png', 'width': size[0], 'height': size[1], 'blend_mode': 'opaque',
                              'picture_sha256': f'{zlib.crc32(name.encode()):064x}', **fields})
        return len(self.textures) - 1

    def quad(self, corners, normal=(0, 1, 0), uv=((0, 1), (1, 1), (1, 0), (0, 0)), color=(1, 1, 1, 1)):
        first = len(self.vertices)
        for point, st in zip(corners, uv):
            self.vertices.append((*self.bend(point), *st, *color))
            self.normals.append(normal)
        self.indices += [first, first + 1, first + 2, first, first + 2, first + 3]

    def box(self, center, size, color=(1, 1, 1, 1)):
        x, y, z = center
        a, b, c = (value / 2 for value in size)
        for normal, corners in (((0, 0, 1), ((-a, -b, c), (a, -b, c), (a, b, c), (-a, b, c))), ((0, 0, -1), ((a, -b, -c), (-a, -b, -c), (-a, b, -c), (a, b, -c))),
                                ((1, 0, 0), ((a, -b, c), (a, -b, -c), (a, b, -c), (a, b, c))), ((-1, 0, 0), ((-a, -b, -c), (-a, -b, c), (-a, b, c), (-a, b, -c))),
                                ((0, 1, 0), ((-a, b, c), (a, b, c), (a, b, -c), (-a, b, -c)))):
            self.quad([(x + i, y + j, z + k) for i, j, k in corners], normal, color=color)

    def batch(self, first, **fields):
        self.batches.append({'first_index': first, 'index_count': len(self.indices) - first, 'texture': None, 'mode': 0, 'alpha_test': False,
                             'blend': False, 'blend_mode': 'opaque', 'double_sided': True, 'source_material_type': 16, **fields})

    def files(self):
        self.folder.mkdir(parents=True, exist_ok=True)
        (self.folder / 'vertices.bin').write_bytes(b''.join(struct.pack('<9f', *v) for v in self.vertices))
        (self.folder / 'indices.bin').write_bytes(struct.pack(f'<{len(self.indices)}I', *self.indices))

    def course(self, track, line, like):
        self.files()
        air = {'air': [.62, .72, .84, 400000], 'flecks': .9} if self.terrain else {}
        (self.folder / 'scene.json').write_text(json.dumps({'course': {'track': track, 'like': like, 'sky': {'horizon': 600, 'turns': 2}, **air}, 'batches': self.batches, 'textures': self.textures, 'line': line,
                                                            **({'plants': self.plants} if self.plants else {}), **({'terrain': self.terrain} if self.terrain else {})}))

    def model(self, places=({'slot': 0, 'position': [0, 0, 0], 'rotation': IDENTITY, 'wheel': False},), names=('all',)):
        self.files()
        (self.folder / 'normals.bin').write_bytes(b''.join(struct.pack('<3f', *n) for n in self.normals))
        (self.folder / 'model.json').write_text(json.dumps({'batches': self.batches, 'textures': self.textures, 'places': list(places), 'part_names': list(names)}))


def course(folder, track, like=None):
    """Road, land, buildings, fences, trees, every kind of glass, and things that move: once around the oval."""
    mesh, noise = Mesh(folder, around), random.Random(7)
    length = int(LENGTH)
    grey = lambda low, high: lambda x, y: (*[low + noise.randrange(high - low)] * 3, 255)
    china = lambda role: {'role': role} if track == 2 else {}
    road = mesh.texture('road', (64, 64), grey(90, 140), stuff='gravel', **china('road'))
    land = mesh.texture('land', (128, 128), lambda x, y: (70 + noise.randrange(20), 100 + noise.randrange(30), 50, 255))
    wall = mesh.texture('wall', (64, 64), checker((190, 120, 80), (150, 90, 60)), stuff='masonry', **china('brick'))
    fence = mesh.texture('fence', (64, 64), checker((60, 160, 60), (40, 110, 40), 4, lambda x, y: 255 if x % 16 < 5 or y % 16 < 5 else 0), **china('forest'))
    leaves = mesh.texture('leaves', (64, 64), checker((50, 130, 40), (30, 90, 30), 4, lambda x, y: 255 if math.hypot(x - 32, y - 26) < 26 or abs(x - 32) < 4 else 0), **china('forest'))
    glass = mesh.texture('glass', (32, 32), checker((80, 140, 255), (120, 180, 255), 8, lambda x, y: 120))
    glow = mesh.texture('glow', (32, 32), lambda x, y: (*[max(0, 255 - int(17 * math.hypot(x - 15.5, y - 15.5)))] * 3, 255))
    flags = [mesh.texture(f'flag{n}', (32, 32), checker((250, 220, 40), (200, 40, 40), 2 + 3 * n)) for n in range(4)]

    def ground(columns, texture, height, **fields):
        first, step = len(mesh.indices), 1000
        for row in range(length // step + 1):
            for column in columns:
                x, z = column * step, -row * step
                mesh.quad([(i, height(i, k), k) for i, k in ((x, z), (x + step, z), (x + step, z - step), (x, z - step))], uv=((0, 2), (2, 2), (2, 0), (0, 0)))
        mesh.batch(first, texture=texture, double_sided=False, **fields)
    ground(range(-3, 3), road, lambda x, z: 0)
    hill = lambda x, z: max(abs(x) - 3000, 0) * (.35 + .12 * math.sin(z / 5300))
    ground([*range(-24, -3), *range(3, 12)], land, hill, land=True)
    first = len(mesh.indices)
    for n in range(length // 3000):
        for side in (-1, 1):
            tall = 1200 + noise.randrange(1800)
            mesh.box((side * 4300, 700 + tall / 2, -1500 - n * 3000), (1400, tall + 1400, 1900))
    mesh.batch(first, texture=wall)
    first = len(mesh.indices)
    for n in range(length // 1500):
        for x in (-2600, 2600):
            z = -n * 1500
            mesh.quad([(x, 0, z), (x, 0, z - 1400), (x, 600, z - 1400), (x, 600, z)], (1, 0, 0), uv=((0, 1), (3, 1), (3, 0), (0, 0)))
    mesh.batch(first, texture=fence, alpha_test=True)
    first = len(mesh.indices)
    for n in range(length // 2900):
        for x in (-3300, 3300):
            z = -400 - n * 2900
            y = hill(x, z)
            for a, b in ((900, 0), (0, 900)):
                mesh.quad([(x - a, y, z - b), (x + a, y, z + b), (x + a, y + 2400, z + b), (x - a, y + 2400, z - b)], (0, 0, 1))
    mesh.batch(first, texture=leaves, alpha_test=True, across=True)
    # Two walls far away, one of them seen from behind, where it has no picture of its own.
    first = len(mesh.indices)
    for left, right in ((-3000, -1900), (3000, 1900)):
        mesh.quad([(left, 0, -31000), (right, 0, -31000), (right, 2600, -31000), (left, 2600, -31000)], (0, 0, 1))
    mesh.batch(first, texture=wall, double_sided=False)
    for index, (mode, texture) in enumerate((('alpha', glass), ('modulate2x', glow), ('source_color', glow), ('additive', glow), ('multiply', wall))):
        first = len(mesh.indices)
        for n in range(length // 7000):
            z = -300 - index * 1300 - n * 7000
            mesh.quad([(-2500, 500, z), (-1900, 500, z), (-1900, 1300, z), (-2500, 1300, z)], (0, 0, 1))
        mesh.batch(first, texture=texture, blend=True, blend_mode=mode)
    first = len(mesh.indices)
    for n in range(length // 5500):
        z = -1500 - n * 5500
        mesh.quad([(1900, 700, z), (2500, 700, z), (2500, 1300, z), (1900, 1300, z)], (0, 0, 1))
    mesh.batch(first, texture=flags[0], animation_textures=flags, animation=-1)
    first = len(mesh.indices)
    mesh.quad([(-400, -400, 0), (400, -400, 0), (400, 400, 0), (-400, 400, 0)], (0, 0, 1))
    turns = [(math.cos(a), math.sin(a)) for a in (2 * math.pi * n / 32 for n in range(32))]
    mesh.batch(first, texture=flags[1], transform_frames=[[c, -s, 0, s, c, 0, 0, 0, 1, 0, 1900, -9000] for c, s in turns])
    if like is not None:
        plants(mesh, wall, length, hill)
        crumbs = mesh.texture('crumbs', (64, 64), lambda x, y: (*[100 + noise.randrange(40)] * 3, noise.randrange(256)), stuff='gravel')
        first = len(mesh.indices)
        for row in range(length // 1000 + 1):
            for inside, outside in ((2700, 3900), (-2700, -3900)):
                z, start = -1000 * row, len(mesh.vertices)
                mesh.quad([(x, 12 + hill(x, k), k) for x, k in ((inside, z), (outside, z), (outside, z - 1000), (inside, z - 1000))], uv=((0, 2), (2, 2), (2, 0), (0, 0)))
                for corner in (1, 2):
                    mesh.vertices[start + corner] = (*mesh.vertices[start + corner][:-1], 0)          # there it has ended
        mesh.batch(first, texture=crumbs, alpha_test=True, edge=True)
        matters(mesh, length, hill)
    mesh.course(track, [[x, 0, z] for x, z, _ in list(oval(POINTS))[:-1]], track if like is None else like)


def matters(mesh, length, hill):
    """Beyond the meadow on the right the land goes on as a meadow, a wood, scree, rock and snow, one after the other."""
    def packed(*values):
        return struct.unpack('<I', bytes(round(value) & 255 for value in values))[0]
    corners, triangles, patches = [], [], []
    columns, rows = range(-34, -23), length // 1000 + 1
    for row in range(rows + 1):
        for column in columns:
            x, z = column * 1000, -row * 1000
            slope = (hill(x - 500, z) - hill(x + 500, z)) / 1000
            size = math.hypot(slope, 1)
            foot, tip = (mesh.bend((x + a * slope / size, 0, z)) for a in (0, 1000))
            normal = [(b - a) / 1000 for a, b in zip(foot, tip)]
            cover = [255 * (row // 9 % 5 == n + 1) for n in range(4)]
            corners.append(struct.pack('<3f3I', *mesh.bend((x, hill(x, z), z)), packed(127 * normal[0], 127 / size, 127 * normal[2], 0), packed(*cover), packed(200, 230, 255 * (row // 45 % 2), 0)))
    wide = len(columns)
    for start in range(0, rows, 20):
        first = len(triangles)
        for row in range(start, min(start + 20, rows)):
            for n in range(row * wide, row * wide + wide - 1):
                triangles += [n, n + 1, n + wide + 1, n, n + wide + 1, n + wide]
        patches.append(len(triangles) - first)
    mesh.folder.mkdir(parents=True, exist_ok=True)
    (mesh.folder / 'terrain.bin').write_bytes(b''.join(corners))
    (mesh.folder / 'terrain-triangles.bin').write_bytes(struct.pack(f'<{len(triangles)}I', *triangles))
    noise = random.Random(12)
    names = []
    for name, tone in (('meadow', (90, 130, 50)), ('alp', (120, 130, 80)), ('wood', (70, 60, 40)), ('scree', (150, 145, 135)), ('rock', (120, 120, 125)), ('snow', (235, 240, 248))):
        names.append(f'textures/{name}.png')
        png(mesh.folder / names[-1], 64, 64, lambda x, y: (*[max(0, min(255, value + noise.randrange(-14, 15))) for value in tone], 255))
    png(mesh.folder / 'textures/noise.png', 64, 64, lambda x, y: (*[max(0, min(255, round(noise.gauss(128, 32))))] * 3, 255))
    look = [1 / 2100, 1 / 3800, 1 / 1700, 1 / 2500, 1 / 6000, 1 / 7000, 1 / 9800, 1 / 380000,
            .05, .05, .05, 1, .05, .05, .05, 1, .05, .05, .05, 1, .05, .05, .05, 1,
            1, .97, .9, 0, .3, .33, .4, 0, .05, .1, .09, 0, 0, 0, 0, 0]
    mesh.terrain = {'corners': 'terrain.bin', 'triangles': 'terrain-triangles.bin', 'patches': patches, 'matters': names, 'noise': 'textures/noise.png', 'look': look}


def plants(mesh, wood, length, hill):
    """Trees with a stem and three crossed crowns, which are balls from afar, one color for each of their eight sides; tufts of grass; and people."""
    def part(build, texture, **fields):
        first = len(mesh.indices)
        build()
        return {'first_index': first, 'index_count': len(mesh.indices) - first, 'texture': texture, **fields}

    def corner(place, st, normal, open_):
        mesh.vertices.append((*place, *st, *normal, open_))
        mesh.normals.append(normal)

    def crossed(count, half, low, high):
        for n in range(count):
            x, z, first = half * math.cos(math.pi * n / count), half * math.sin(math.pi * n / count), len(mesh.vertices)
            for i, y, st in ((-1, low, (0, 1)), (1, low, (1, 1)), (1, high, (1, 0)), (-1, high, (0, 0))):
                corner((i * x, y, i * z), st, (i * x / half * .8, .6 if y == high else -.2, i * z / half * .8), 1 if y == high else .6)
            mesh.indices += [first, first + 1, first + 2, first, first + 2, first + 3]
    crown = mesh.texture('crown', (64, 64), checker((70, 150, 50), (40, 100, 30), 8, lambda x, y: 255 if math.hypot(x - 31.5, y - 31.5) < 30 else 0))
    sides = [(200, 60, 60), (200, 140, 60), (190, 200, 60), (90, 200, 60), (60, 200, 170), (60, 120, 200), (110, 60, 200), (200, 60, 170)]
    afar = mesh.texture('crown-sides', (128, 64), lambda x, y: (*sides[x // 32 + y // 32 * 4], 255 if math.hypot(x % 32 - 15.5, y % 32 - 12) < 11 or abs(x % 32 - 15.5) < 2 else 0))
    blades = mesh.texture('blades', (64, 32), lambda x, y: (190, 160, 80, 255 if (x * 7 + y // 3) % 5 < 2 else 0))
    tree = {'parts': [part(lambda: crossed(2, 90, 0, 1300), wood), part(lambda: crossed(3, 1100, 700, 2900), crown, alpha_test=True)],
            'afar': afar, 'near': 9000, 'half': 1130, 'top': 2950, 'foot': 0}
    grass = {'parts': [part(lambda: crossed(2, 260, 0, 380), blades, alpha_test=True)], 'near': 6000, 'end': 6000, 'half': 270, 'top': 390, 'foot': 0}
    # One arm of each is up, so that one sees who stands the other way round.
    shape = lambda x, y: math.hypot(x - 15.5, y - 6) < 5 or (abs(x - 15.5) < 5 and 10 < y < 62) or (20 <= x < 28 and abs(y - 34 + 2 * x - 40) < 6)
    crowd = mesh.texture('crowd', (128, 128), lambda x, y: (*sides[x // 32 + y // 64 * 4], 255 if shape(x % 32, y % 64) else 0))
    people = {'parts': [], 'crowd': True, 'afar': crowd, 'half': 190, 'top': 770, 'foot': 0}
    places = []
    for n in range(length // 700):
        for side in (-1, 1):
            for kind, x in ((0, 6200 + 900 * (n % 3)), (1, 3050 + 330 * (n % 2)), (2, 2900)):
                if kind == 0 and n % 5 or kind == 2 and n % 7 > 3:
                    continue
                at = mesh.bend((side * x, hill(side * x, -n * 700), -n * 700))
                places.append((*at, .8 + .05 * (n % 9), n % 16 if kind == 2 else n * .7 + side, 1, .02 * side, kind))
    mesh.folder.mkdir(parents=True, exist_ok=True)
    (mesh.folder / 'plants.bin').write_bytes(b''.join(struct.pack('<8f', *p) for p in places))
    mesh.plants = {'file': 'plants.bin', 'kinds': [tree, grass, people]}


def parts(spin=0.):
    turn = [1, 0, 0, 0, math.cos(spin), -math.sin(spin), 0, math.sin(spin), math.cos(spin)]
    return [{'slot': slot, 'position': list(at), 'rotation': turn if name.endswith('x') else IDENTITY, 'wheel': name.endswith('x')} for slot, (name, at) in enumerate(PARTS)]


def car(folder, number, night):
    mesh = Mesh(folder)
    size, color = (((64, 64), (220, 30, 30)), ((254, 48), (30, 120, 40)), ((70, 70), (40, 60, 200)), ((84, 40), (240, 150, 20)), ((80, 42), (120, 40, 160)))[number]
    paint = mesh.texture('paint', size, checker(color, (240, 240, 240), 16))
    hub = [mesh.texture(f'wheel{n}', (32, 32), lambda x, y, n=n: (
        *((210, 210, 210) if (math.atan2(y - 15.5, x - 15.5) * 5 / math.pi + n / 2) % 2 < 1 else (70, 70, 70)), 255 if math.hypot(x - 15.5, y - 15.5) < 15 else 0)) for n in range(4)]
    pane = mesh.texture('pane', (16, 16), lambda x, y: (20, 40, 60, 150))

    def part(slot, build, **fields):
        first = len(mesh.indices)
        build()
        mesh.batch(first, part_slot=slot, **fields)
    part(0, lambda: mesh.box((0, 150, 0), (560, 180, 1400)), texture=paint)
    part(0, lambda: mesh.box((0, 330, 60), (470, 170, 640)), source_material_type=160, texgen='original-reflection')
    part(0, lambda: mesh.box((0, 330, 60), (472, 172, 642)), texture=pane, blend=True, blend_mode='alpha', source_material_type=256)
    part(1, lambda: mesh.box((0, 230, 600), (500, 40, 200), (.1, .1, .1, 1)), source_material_type=128)
    if night:
        beam = mesh.texture('beam', (64, 140), lambda x, y: (*[128 + max(0, 110 - int(4 * abs(x - 31.5)) - y // 2)] * 3, 255))
        part(0, lambda: mesh.quad([(-260, 12, -700), (260, 12, -700), (900, 12, -4200), (-900, 12, -4200)]),
             texture=beam, blend=True, blend_mode='modulate2x', source_material_type=288)
    for slot, (name, at) in enumerate(PARTS):
        if name.endswith('x'):
            side = 45 if at[0] > 0 else -45
            part(slot, lambda: mesh.quad([(side, -110, -110), (side, -110, 110), (side, 110, 110), (side, 110, -110)], (1, 0, 0)),
                 texture=hub[0], alpha_test=True, animation_textures=hub, source_material_type=64)
            part(slot - 1, lambda: mesh.box((0, 0, 0), (80, 200, 200), (.05, .05, .05, 1)), source_material_type=128)
    mesh.model(parts(), [name for name, _ in PARTS])


def splinter(folder):
    mesh = Mesh(folder)
    mesh.quad([(-14, 0, 12), (14, 0, 12), (14, 0, -12), (-14, 0, -12)])
    mesh.batch(0, part_slot=0, texture=mesh.texture('splinter', (8, 8), lambda x, y: (40, 40, 40, 255)))
    mesh.model()


def drive(folder, track, half=3000):
    """The road for the wheels, with a wall on both sides, and the way of the computer drivers."""
    middle = [(round(x), round(z), turn) for x, z, turn in oval(POINTS)]
    line = middle[::4][:-1]
    cell = lambda x, z: (math.floor((z + drive_files.MIDDLE) / drive_files.CELL), math.floor((x + drive_files.MIDDLE) / drive_files.CELL))
    beside = lambda point, far: (round(point[0] + far * math.cos(point[2])), 0, round(point[1] + far * math.sin(point[2])))
    road, cells = drive_files.Road(), {}
    for number, (a, b) in enumerate(zip(middle, middle[1:])):
        between = (a[0] + b[0]) / 2, (a[1] + b[1]) / 2, a[2] + math.remainder(b[2] - a[2], 2 * math.pi) / 2
        x, z = round(between[0]), round(between[1])
        corners = [(p[0] - x, 0, p[2] - z) for p in (beside(a, -half), beside(a, half), beside(b, half), beside(b, -half))]
        shape = road.shape((math.ceil(max(math.hypot(p[0], p[2]) for p in corners)), 0, 0), [corners])
        here = cells.setdefault(cell(x, z), ([], [], []))
        here[0].append((shape, x, 0, z, 0, (number + 8) % 16 // 8))
        here[2].append((between[2], x, z))
        for far in (-.9 * half, .9 * half):
            at, _, to = beside(between, far)
            cells.setdefault(cell(at, to), ([], [], []))[1].append((math.pi - between[2], at, to))     # borders count the other way round
    for place, lists in sorted(cells.items()):
        road.cell(*place, *lists)
    ways = []
    for number, (x, z, heading) in enumerate(line):
        further = (number + 1) % len(line)
        onward = math.dist((x, z), line[further][:2]) / 2
        ways.append((1, x, z, 0, further, x, z, 0, round(x + onward * math.sin(heading)), round(z - onward * math.cos(heading)), 0, 0, 0, 0))
    bends = [value for node, far in zip(ways, drive_files.distances(ways)) for value in (*node[5:7], *node[8:10], node[3], far)]
    # Asphalt, and dirt that raises dust: grip on three kinds of tyres, roughness, dust, its spread, two sounds, a color.
    kinds = struct.pack('<3f5iI', 1.4, 1.3, 1.2, 0, 1, 63, 0, 1, 0x505050) + struct.pack('<3f5iI', 1.2, 1.6, 1.5, 2, 5, 63, 0, 3, 0x8a7046)
    stands = b''.join(struct.pack('<6fif', x, 900, -4000 - 6000 * n, 0, 0, 0, 0, 0) for n, x in enumerate((1800, -1800) * 4))
    # The notes of the stadium are those of another course.
    notes = (1, struct.pack('<2fi', 300000, 0, 0)) if track == 6 else (2, struct.pack('<2fi2fi', 0, -20000, 0, 0, -40000, 3))
    drive_files.write(folder / 'course.rally', (drive_files.COURSE, track), (3, struct.pack('<3i', 2, 1, 0)), (2, kinds), *road.lists(),
                      (1, struct.pack('<3f', 0, 0, -1000)), (len(bends) // 6, struct.pack(f'<{len(bends)}f', *bends)),
                      notes, (8, stands))


def garage(folder):
    """Five cars that are all alike."""
    place = {name: (slot, at) for slot, (name, at) in enumerate(PARTS)}
    one = struct.pack('<16f', 140, 9000, 1, .9, .5, 30, -10, 550, 1, .96, 1, .96, .5, .5, .5, .5)
    one += b''.join(struct.pack('<3f', *place[wheel][1]) for wheel, _ in drive_files.WHEELS) + struct.pack('<2i', 4, 40)
    one += struct.pack('<8i', *(place[wheel][0] for wheel, _ in drive_files.WHEELS), *(place[axle][0] for _, axle in drive_files.WHEELS))
    body = [place[name] for name in ('body', 'hatch', 'nose', 'fai')]
    one += struct.pack('<6i', *(slot for slot, _ in body), -1, -1) + b''.join(struct.pack('<3f', *at) for _, at in body) + bytes(24)
    drive_files.write(folder / 'cars.rally', (drive_files.CARS,), (5, b''.join(name.encode().ljust(16, b'\0') + one for name in drive_files.NAMES)
                                                                 + drive_files.how_hard([0, .2, .5, .8, 1.2, 1.8, 2.5]*3, [.2, 1, 20], [5, 2.5, 1])))


def library(root, tracks=range(7)):
    for track in tracks:
        course(root / f'course-{track}', track)
        drive(root / f'course-{track}', track)
        splinter(root / f'effects/{track}/aztri')
        for night in (0, 1):
            folder = root / f'environments/{track}-{night}'
            mesh = Mesh(folder)
            mesh.texture('around', (64, 64), lambda x, y: (100 + y * 2, 140 + y, 255, 255) if not night else (10, 12, 30 + y, 255))
            (folder / 'model.json').write_text(json.dumps({'textures': mesh.textures, 'frames': [0]}))
    # A guest from another game, which resembles Italy. By day it has a sky of its own: yellow, and red below the horizon.
    course(root / 'course-7', 7, 4)
    png(root / 'course-7/sky-day.jpg', 128, 64, lambda x, y: (250, 220, 40 + x, 255) if y < 38 else (180, 40, 30, 255))
    drive(root / 'course-7', 7)
    (root / 'guests.txt').write_text('7\t4\t2\tRing\tAsphalt, dirt\tAnother game\n')
    for number in range(5):
        for night in (0, 1):
            car(root / f'cars/{number}-{night}', number, night)
    garage(root / 'cars')
    return root


def saved(path, name=b'EVA', other=b'MAX'):
    """What the game keeps: every championship, course and car is open."""
    first, words = 0x13B03C, [0] * (0x8500 // 4)
    values = {0x13B040: int.from_bytes(name, 'little'), 0x13B044: int.from_bytes(other, 'little'), 0x13B054: 2, 0x13B060: 4, 0x13B064: 3, 0x13B078: 2, 0x13B080: 1, 0x13B0A8: 0x7fff, 0x13B0AC: 0x7fff, 0x13B104: 1}
    for address, value in values.items():
        words[(address - first) // 4] = value
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(struct.pack(f'<{len(words)}I', *((value + n * (0x1B + 0x104F1) ^ n) & 0xffffffff for n, value in enumerate(words))))
