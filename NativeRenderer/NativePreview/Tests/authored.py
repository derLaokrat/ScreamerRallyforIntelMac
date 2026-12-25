#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""A small course, five cars and a race of their own, for tests. Nothing here is from the game.

library() writes what Conditions/library.py makes of the game, moment() describes one
moment as bridge/live_bridge.py does, and play() is a bridge that drives a race.
"""
import argparse
import json
import math
import os
from pathlib import Path
import random
import struct
import sys
import time
import zlib

sys.path[:0] = [str(Path(__file__).resolve().parents[2] / name) for name in ('bridge', 'Conditions')]
from clock_shared import now_ns
import drive_files
from game_scene import camera, projection, rotation
import german
import menu_state

IDENTITY = [1., 0., 0., 0., 1., 0., 0., 0., 1.]
SPEED, LENGTH = 3000, 48000
PARTS = [('body', (0, 20, 0)), ('hatch', (0, 20, 0)), ('nose', (0, 20, 0)), ('fli', (230, 109, -403)), ('flx', (230, 109, -403)), ('fai', (0, 20, 0)),
         ('rli', (230, 109, 437)), ('blx', (230, 109, 437)), ('fri', (-232, 109, -403)), ('frx', (-232, 109, -403)), ('rri', (-232, 109, 437)), ('brx', (-232, 109, 437))]


def png(path, width, height, pixel):
    rows = b''.join(b'\0' + b''.join(bytes(pixel(x, y)) for x in range(width)) for y in range(height))
    chunk = lambda name, data: struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>2I5B', width, height, 8, 6, 0, 0, 0))
                     + chunk(b'IDAT', zlib.compress(rows, 6)) + chunk(b'IEND', b''))


def checker(one, two, size=8, alpha=lambda x, y: 255):
    return lambda x, y: (*(one if (x // size + y // size) % 2 else two), alpha(x, y))


class Mesh:
    def __init__(self, folder):
        self.folder, self.vertices, self.normals, self.indices, self.batches, self.textures = folder, [], [], [], [], []

    def texture(self, name, size, pixel, **fields):
        png(self.folder / f'textures/{name}.png', *size, pixel)
        self.textures.append({'path': f'textures/{name}.png', 'width': size[0], 'height': size[1], 'blend_mode': 'opaque',
                              'picture_sha256': f'{zlib.crc32(name.encode()):064x}', **fields})
        return len(self.textures) - 1

    def quad(self, corners, normal=(0, 1, 0), uv=((0, 1), (1, 1), (1, 0), (0, 0)), color=(1, 1, 1, 1)):
        first = len(self.vertices)
        for point, st in zip(corners, uv):
            self.vertices.append((*point, *st, *color))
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

    def course(self, track, line):
        self.files()
        (self.folder / 'scene.json').write_text(json.dumps({'course': {'track': track}, 'batches': self.batches, 'textures': self.textures, 'line': line}))

    def model(self, places=({'slot': 0, 'position': [0, 0, 0], 'rotation': IDENTITY, 'wheel': False},), names=('all',)):
        self.files()
        (self.folder / 'normals.bin').write_bytes(b''.join(struct.pack('<3f', *n) for n in self.normals))
        (self.folder / 'model.json').write_text(json.dumps({'batches': self.batches, 'textures': self.textures, 'places': list(places), 'part_names': list(names)}))


def course(folder, track):
    """Road, land, buildings, fences, trees, every kind of glass, and things that move."""
    mesh, noise = Mesh(folder), random.Random(7)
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
        for row in range(-8, 60):
            for column in columns:
                x, z = column * step, -row * step
                mesh.quad([(i, height(i, k), k) for i, k in ((x, z), (x + step, z), (x + step, z - step), (x, z - step))], uv=((0, 2), (2, 2), (2, 0), (0, 0)))
        mesh.batch(first, texture=texture, double_sided=False, **fields)
    ground(range(-3, 3), road, lambda x, z: 0)
    hill = lambda x, z: max(abs(x) - 3000, 0) * (.35 + .12 * math.sin(z / 5300))
    ground([*range(-24, -3), *range(3, 24)], land, hill, land=True)
    first = len(mesh.indices)
    for n in range(20):
        for side in (-1, 1):
            tall = 1200 + noise.randrange(1800)
            mesh.box((side * 4300, 700 + tall / 2, 4000 - n * 3000), (1400, tall + 1400, 1900))
    mesh.batch(first, texture=wall)
    first = len(mesh.indices)
    for n in range(40):
        for x in (-2600, 2600):
            z = 6000 - n * 1500
            mesh.quad([(x, 0, z), (x, 0, z - 1400), (x, 600, z - 1400), (x, 600, z)], (1, 0, 0), uv=((0, 1), (3, 1), (3, 0), (0, 0)))
    mesh.batch(first, texture=fence, alpha_test=True)
    first = len(mesh.indices)
    for n in range(14):
        for x in (-3300, 3300):
            z = 2500 - n * 2900
            y = hill(x, z)
            for a, b in ((900, 0), (0, 900)):
                mesh.quad([(x - a, y, z - b), (x + a, y, z + b), (x + a, y + 2400, z + b), (x - a, y + 2400, z - b)], (0, 0, 1))
    mesh.batch(first, texture=leaves, alpha_test=True, across=True)
    # Two walls far away, one of them seen from behind, where it has no picture of its own.
    first = len(mesh.indices)
    for left, right in ((-2500, -900), (2500, 900)):
        mesh.quad([(left, 0, -31000), (right, 0, -31000), (right, 2600, -31000), (left, 2600, -31000)], (0, 0, 1))
    mesh.batch(first, texture=wall, double_sided=False)
    for index, (mode, texture) in enumerate((('alpha', glass), ('modulate2x', glow), ('source_color', glow), ('additive', glow), ('multiply', wall))):
        first = len(mesh.indices)
        for n in range(6):
            z = 1000 - index * 1300 - n * 7000
            mesh.quad([(-1900, 500, z), (-1100, 500, z), (-1100, 1300, z), (-1900, 1300, z)], (0, 0, 1))
        mesh.batch(first, texture=texture, blend=True, blend_mode=mode)
    first = len(mesh.indices)
    for n in range(8):
        z = -1500 - n * 5500
        mesh.quad([(1500, 700, z), (2300, 700, z), (2300, 1300, z), (1500, 1300, z)], (0, 0, 1))
    mesh.batch(first, texture=flags[0], animation_textures=flags, animation=-1)
    first = len(mesh.indices)
    mesh.quad([(-400, -400, 0), (400, -400, 0), (400, 400, 0), (-400, 400, 0)], (0, 0, 1))
    turns = [(math.cos(a), math.sin(a)) for a in (2 * math.pi * n / 32 for n in range(32))]
    mesh.batch(first, texture=flags[1], transform_frames=[[c, -s, 0, s, c, 0, 0, 0, 1, 0, 1900, -9000] for c, s in turns])
    mesh.course(track, [[2000 * math.sin(n * math.tau / 120), 0, -26000 + 25000 * math.cos(n * math.tau / 120)] for n in range(120)])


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


def effects(folder):
    for name in ('asmoke', 'a2smoke', 'aztri', 'az1tri', 'ashadow'):
        mesh = Mesh(folder / name)
        if 'smoke' in name:
            cloud = [mesh.texture(f'smoke{n}', (64, 64), lambda x, y, n=n: (210, 200, 180, max(0, 200 - n * 40 - int(7 * math.hypot(x - 31.5, y - 31.5))))) for n in range(4)]
            mesh.quad([(-150, -150, 0), (150, -150, 0), (150, 150, 0), (-150, 150, 0)], (0, 0, 1))
            mesh.batch(0, part_slot=0, texture=cloud[0], animation_textures=cloud, blend=True, blend_mode='alpha', source_material_type=288)
        elif 'shadow' in name:
            mesh.quad([(-330, 6, 760), (330, 6, 760), (330, 6, -760), (-330, 6, -760)])
            mesh.batch(0, part_slot=0, texture=mesh.texture('shadow', (64, 64), lambda x, y: (0, 0, 0, 130)), blend=True, blend_mode='alpha', source_material_type=288)
        else:
            mesh.quad([(-60, 4, 300), (60, 4, 300), (60, 4, -300), (-60, 4, -300)])
            mesh.batch(0, part_slot=0, texture=mesh.texture('mark', (8, 8), lambda x, y: (40, 40, 40, 255)))
        mesh.model()


def drive(folder, track, middle=None, line=None, half=3000):
    """A road for the wheels along these points (x, z, heading), with a wall on both sides. Without points
    it is the one that the pictures show: straight on, and for the computer out and back again."""
    middle = middle or [(0, -1000 * row, 0.) for row in range(-8, 61)]
    line = line or [(300, -6400 - 1800 * n, 0.) for n in range(28)] + [(-300, -55000 + 1800 * n, math.pi) for n in range(28)]
    road = drive_files.Road.__new__(drive_files.Road)
    road.triangles, road.bounds, road.pieces, road.borders, road.ways = [], [], {}, {}, {}
    cell = lambda x, z: (math.floor((x + drive_files.MIDDLE) / drive_files.CELL), math.floor((z + drive_files.MIDDLE) / drive_files.CELL))
    beside = lambda point, far: (round(point[0] + far * math.cos(point[2])), 0, round(point[1] + far * math.sin(point[2])))
    for number, (a, b) in enumerate(zip(middle, middle[1:])):
        begin = len(road.triangles)
        right, left, right_too, left_too = beside(a, -half), beside(a, half), beside(b, -half), beside(b, half)
        for corners in ((right, left, left_too), (right, left_too, right_too)):
            road.triangles.append((corners, (number + 8) % 16 // 8, number))
            across, along = [p[0] for p in corners], [p[2] for p in corners]
            road.bounds.append((min(across), max(across), min(along), max(along)))
        between = (a[0] + b[0]) / 2, (a[1] + b[1]) / 2, a[2] + math.remainder(b[2] - a[2], 2 * math.pi) / 2
        road.pieces.setdefault(cell(*between[:2]), []).append(range(begin, begin + 2))
        road.ways.setdefault(cell(*between[:2]), []).append((between[2], round(between[0]), round(between[1])))
        for far in (-.9 * half, .9 * half):
            x, _, z = beside(between, far)
            road.borders.setdefault(cell(x, z), []).append((between[2], x, z))
    ways = []
    for number, (x, z, heading) in enumerate(line):
        further = (number + 1) % len(line)
        onward = math.dist((x, z), line[further][:2]) / 2
        ways.append((1, x, z, 0, further, x, z, 0, round(x + onward * math.sin(heading)), round(z - onward * math.cos(heading)), 0, 0, 0, 0))
    bends = [value for node, far in zip(ways, drive_files.distances(ways)) for value in (*node[5:7], *node[8:10], node[3], far)]
    order, borders, directions, cells, grid = road.grid()
    faces = b''.join(struct.pack('<9f2i', *(p[axis] for axis in range(3) for p in corners), kind, piece) for corners, kind, piece in road.triangles)
    # Asphalt, and dirt that raises dust: grip on three kinds of tyres, roughness, dust, its spread, two sounds.
    kinds = struct.pack('<3f6i', 1.4, 1.3, 1.2, 0, 1, 63, 0, 1, 0) + struct.pack('<3f6i', 1.2, 1.6, 1.5, 2, 5, 63, 0, 3, 0)
    stands = b''.join(struct.pack('<6fif', x, 900, -4000 - 6000 * n, 0, 0, 0, 0, 0) for n, x in enumerate((1800, -1800) * 4))
    drive_files.write(folder / 'course.rally', (drive_files.COURSE, track), (3, struct.pack('<3i', 2, 1, 0)), (2, kinds), (len(road.triangles), faces),
                      (len(order), order.tobytes()), (len(borders) // 3, borders.tobytes()), (len(directions) // 3, directions.tobytes()), (len(cells) // 6, cells.tobytes()),
                      (len(grid), grid.tobytes()), (1, struct.pack('<3f', 0, 0, -1000)), (len(bends) // 6, struct.pack(f'<{len(bends)}f', *bends)),
                      (2, struct.pack('<2fi2fi', 0, -20000, 0, 0, -40000, 3)), (8, stands))


def oval(points, straight=40000, radius=12000):
    """Once around to the left, back to the first point: two straights and two half circles."""
    around = 2 * straight + 2 * math.pi * radius
    for n in range(points + 1):
        way = n / points * around
        half, way = divmod(way, around / 2) if n < points else (0, 0)
        turn = max(way - straight, 0) / radius
        x, z = radius - radius * math.cos(turn), -min(way, straight) - radius * math.sin(turn)
        yield (x, z, turn) if half == 0 else (2 * radius - x, -straight - z, turn - math.pi)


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


def library(root, tracks):
    for track in tracks:
        course(root / f'course-{track}', track)
        drive(root / f'course-{track}', track)
        effects(root / f'effects/{track}')
        for night in (0, 1):
            folder = root / f'environments/{track}-{night}'
            mesh = Mesh(folder)
            mesh.texture('around', (64, 64), lambda x, y: (100 + y * 2, 140 + y, 255, 255) if not night else (10, 12, 30 + y, 255))
            (folder / 'model.json').write_text(json.dumps({'textures': mesh.textures, 'frames': [0]}))
    for number in range(5):
        for night in (0, 1):
            car(root / f'cars/{number}-{night}', number, night)
    garage(root / 'cars')
    return root


# ---- one moment --------------------------------------------------------------
def figures(t, player=None):
    gaps = [0, 38, 74, 122, 160, -40]
    laps = t * SPEED / LENGTH
    return {'lap': 1 + int(laps), 'laps': 3, 'cars': 6, 'place': 2, 'lap_time': t % 16, 'total_time': t, 'speed_kmh': 96 + 40 * math.sin(t), 'engine': .5 + .4 * math.sin(3 * t),
            'revs': 5200., 'gear': 1 + int(t) % 5, 'best_lap': 58.42, 'best_total': 176.9, 'sectors': None, 'leader': 'scene:161', 'replay': False, 'camera': None, 'instruments': True,
            'course': [{'share': (laps + gap / 400) % 1, 'laps': laps + gap / 400, 'own': n == 0, 'metres': abs(gap) * 1.} for n, gap in enumerate(gaps)],
            'messages': {'countdown': max(0, 3 - int(t)) if t < 4 else None, 'turn': [None, 0, 1, None][int(t / 2) % 4], 'gap': 1.24 if int(t) % 6 == 5 else None, 'new_best_lap': False, 'wrong_way': False},
            **({'player': player, 'name': ('ANN', 'BEN')[player - 1], 'finished': None} if player else {})}


def things(t):
    result = []
    travelled = SPEED * t
    for n in range(6):
        x, z = (0, -900, 850, -300, 1200, -1300)[n], -(travelled % LENGTH) - (0, 1500, 2600, 4200, 5200, -1600)[n]
        at, turned = [x, 0, z], rotation((0, 30 * math.sin(t + n), 0))
        result.append({'id': f'scene:{157 + 2 * n}', 'car': (4, 0, 1, 2, 3, 0)[n], 'position': at, 'rotation': turned, 'parts': parts(-travelled / 110), 'animation': int(t * 30) % 4,
                       'reflection_scroll': [0, travelled / 4000 % 1], 'reflection_phase': 0})
        result.append({'id': f'fx:{n}:0', 'effect': 'ashadow', 'position': at, 'rotation': turned, 'animation': -1})
        result.append({'id': f'fx:{20 + n}:0', 'effect': 'aztri', 'position': [x + 230, 0, z + 900], 'rotation': IDENTITY, 'animation': -1})
        for k in range(3):
            result.append({'id': f'fx:{40 + n}:{k}', 'effect': 'asmoke', 'position': [x, 60 + 40 * k, z + 800 + 300 * k], 'rotation': IDENTITY, 'animation': int(t * 10 + k) % 4, 'billboard_angles': [0, 0, 0]})
    return result


def race(t, kind='race', light='day'):
    """kind: race, mirror, cockpit, split"""
    z = -(SPEED * t % LENGTH)
    behind = lambda x, back=900, height=420: ((x, height, z + back), (-60, 0, 0))
    result = {'id': f'{kind}-{light}', 'clock': t, 'light': light, 'camera_mode': 3, 'hidden': [], 'things': things(t), 'animation_clock': int(t * 256) & 0xFFFF, 'huds': [figures(t)]}
    result['camera'] = camera(*behind(0))
    if kind == 'mirror':
        result['mirror'] = {**camera((0, 330, z), (0, 1024, 0), projection(70, 70, 128., 45.)), 'camera_mode': 5, 'hidden': ['scene:157', 'fx:0:0']}
    elif kind == 'cockpit':
        result.update(camera=camera((0, 330, z), (0, 0, 0)), camera_mode=2, hidden=['scene:157', 'fx:0:0'])
    elif kind == 'split':
        half = projection(198, 240)
        result.update(camera={**camera(*behind(0)), 'projection': half}, second={**camera(*behind(-900, -600)), 'projection': half, 'camera_mode': 3, 'hidden': []},
                      huds=[figures(t, 1), figures(t, 2)])
    return result


def pages(track):
    """A page of every kind that the menus have (bridge/menu_state.py)."""
    choose, back = [('left', 'right', 'Choose'), ('enter', 'Select'), ('escape', 'Back')], ('escape', 'Back')
    facts = [dict(label='Surface', value='Snow, ice'), dict(label='Difficulty', stars=3), dict(label='Best time, 3 laps', value='3:12.40', note='ANN'), dict(label='Best lap', value='–:––.––')]
    rows = [dict(text=item[0], locked=n > 4) for n, item in enumerate(menu_state.TRACKS)]
    place = dict(track=track, night=False)
    return {
        'main': dict(screen='main', title='Main menu', selected=0, cards=[dict(icon=icon, text=text, note=note) for icon, text, note in menu_state.MODES], hints=choose, track=track, night=True),
        'name': dict(screen='name', title='Your name', grid=dict(cursor=3, letters=['A', 'N', 'N'], typed=2), dialog=None, hints=[back], track=track, night=True),
        'tracks': dict(screen='tracks', title='Track', over='Arcade', rows=rows, selected=1, facts=facts, course=True, hints=choose, **place),
        'cars': dict(screen='cars', title='Car', over='Arcade', stage=1, rows=[dict(text=item[0], locked=n == 4) for n, item in enumerate(menu_state.CARS)], selected=1, facts=facts[:2], hints=choose, **place),
        'garage': dict(screen='garage', title='Motrail', over='Time attack', stage=0, choices=[dict(text='3 laps'), dict(text='Free run'), dict(text='Change setup')], choice=1, facts=facts[:2], hints=choose, **place),
        'tuning': dict(screen='tuning', title='Setup', over='Motrail, Custom 1', stage=0, tiles=[dict(label=label, value='3', level=.6) for label, _ in menu_state.PARTS] + [dict(label='', value='Save'), dict(label='', value='Back')],
                       tile=2, editing=True, hints=choose, **place),
        'settings': dict(screen='settings', title='Settings', rows=[dict(text=label, value=values[0]) for label, values in filter(None, menu_state.SETTINGS)], selected=2, hints=choose, track=track, night=True),
        'scores': dict(screen='scores', title='High scores', choices=[dict(text=text) for text in ('Total time', 'Arcade', '3 laps', 'Sweden', 'Replay')], choice=1,
                       table=dict(rows=[[str(n + 1), 'ANN', 'Kino', f'3:{12 + n}.40'] for n in range(15)], selected=2), hints=choose, track=track, night=True),
        'league_report': dict(screen='league_report', title='Standings', over='League 1, 2 of 4 races', table=dict(rows=[[str(n + 1), name, '', str(20 - 3 * n)] for n, name in enumerate(('ANN', 'BEN', 'CAT', 'DAN'))], selected=0),
                              facts=[dict(label='Next race', value='Italy')], hints=[('enter', 'Continue')], **place),
        'loading': menu_state.loading(track),
        'pause': dict(screen='pause', title='Pause', rows=[dict(text=text) for text in ('Resume', 'Restart', 'Exit')], selected=0, hints=choose),
        'finish': dict(screen='finish', title='1st', place=1, facts=facts[2:], hints=[('enter', 'Continue')], **place),
        'result': dict(screen='result', title='Result', over='Arcade, Sweden, 3 laps', table=dict(rows=[[str(n + 1), 'ANN', 'Kino', f'3:{12 + n}.40'] for n in range(10)], selected=3), facts=facts[2:],
                       choices=[dict(text='Replay'), dict(text='Race again'), dict(text='Exit')], choice=1, hints=choose, **place)}


def moment(root, track, name, t=6., seq=1, epoch='authored'):
    """name: start, a page, RACE-LIGHT such as mirror-day, or RACE-LIGHT+PAGE for a page over a race."""
    kind, _, page = name.partition('+')
    drive, _, light = kind.partition('-')
    now = now_ns()
    menu = pages(track).get(page or kind)
    scene = race(t, drive, light) if light else None
    if page == 'result':
        scene['huds'] = []      # the table takes the place of the instruments
    return {'schema': 'screamer-rally/1', 'epoch': epoch, 'seq': seq, 'published_monotonic_ns': now, 'sample_monotonic_ns': now, 'running': True, 'held': False, 'error': None,
            'library': str(root), 'track': None if name == 'start' else track, 'night': light == 'night' and track != 6,
            'menu': german.page(menu) if menu else None, 'race': scene}


def write(path, value):
    temporary = path.with_name('.' + path.name)
    temporary.write_text(json.dumps(value))
    os.replace(temporary, path)


SCRIPT = ('start', 'main', 'tracks', 'cars', 'loading', 'race-day', 'mirror-day', 'cockpit-day', 'mirror-day+pause', 'mirror-day', 'race-day+finish', 'race-day+result',
          'tracks', 'loading', 'split-day', 'split-day+pause', 'main')


def play(root, track, session, seconds):
    """A bridge without a game: every three seconds something else, thirty-three steps a second."""
    began, seq, painted = time.monotonic(), 0, {}
    while (now := time.monotonic() - began) < seconds:
        name = SCRIPT[min(int(now / 3), len(SCRIPT) - 1)]
        seq += 1
        state = moment(root, track, name, now, seq)
        write(session / 'state.json', state)
        try:
            shown = json.loads((session / 'input.json').read_text())['painted']
            if state['race'] and shown == state['race']['id'] and shown not in painted:
                painted[shown] = round(now % 3, 2)
                write(session / 'painted.json', painted)
        except (OSError, ValueError, KeyError):
            pass
        time.sleep(max(0., .03 - (time.monotonic() - began - now)))


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--library', type=Path, required=True, help='Made on the first use')
    parser.add_argument('--track', type=int, default=1)
    parser.add_argument('--play', type=Path, help='A folder: be a bridge for a while')
    parser.add_argument('--seconds', type=float, default=60)
    parser.add_argument('--moment', help='Write this one moment to --state')
    parser.add_argument('--state', type=Path)
    args = parser.parse_args()
    if not (args.library / f'course-{args.track}/scene.json').is_file():
        library(args.library, [args.track])
    if args.moment:
        write(args.state, moment(args.library, args.track, args.moment))
    if args.play:
        args.play.mkdir(parents=True, exist_ok=True)
        play(args.library, args.track, args.play, args.seconds)


if __name__ == '__main__':
    main()
