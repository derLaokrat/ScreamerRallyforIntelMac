#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""An authored Rally race for renderer tests. It contains no game data.

write_assets() builds a small world, six cars, effects and skies in the formats
the extractors produce. publish() then plays the part of the live bridge: menu,
race, rear-view mirror, cockpit, pause and race again.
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
import german
import menu_state
import show_cars
import show_stage

IDENTITY = [1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0]
SPEED = 3000
LENGTH = 48000


def png(path, width, height, pixel):
    kind = {1: 0, 4: 6}[len(pixel(0, 0))]      # shades of gray, or colors with opacity
    rows = b''.join(b'\0' + b''.join(bytes(pixel(x, y)) for x in range(width)) for y in range(height))
    chunk = lambda name, data: struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>2I5B', width, height, 8, kind, 0, 0, 0))
                     + chunk(b'IDAT', zlib.compress(rows, 6)) + chunk(b'IEND', b''))


class Mesh:
    def __init__(self):
        self.vertices, self.normals, self.indices, self.batches, self.textures = [], [], [], [], []

    def texture(self, folder, name, size, pixel, digest=None, straight=False):
        """straight adds the raw RGBA copy that masks need, since PNG loaders premultiply."""
        width, height = size
        png(folder / name, width, height, pixel)
        entry = {'path': name, 'width': width, 'height': height,
                 'picture_sha256': digest or f'{len(self.textures):064x}', 'blend_mode': 'opaque'}
        if straight:
            entry['rgba_file'] = str(Path(name).with_suffix('.rgba'))
            (folder / entry['rgba_file']).write_bytes(b''.join(bytes(pixel(x, y)) for y in range(height) for x in range(width)))
        self.textures.append(entry)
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
        for normal, corners in (
                ((0, 0, 1), ((-a, -b, c), (a, -b, c), (a, b, c), (-a, b, c))),
                ((0, 0, -1), ((a, -b, -c), (-a, -b, -c), (-a, b, -c), (a, b, -c))),
                ((1, 0, 0), ((a, -b, c), (a, -b, -c), (a, b, -c), (a, b, c))),
                ((-1, 0, 0), ((-a, -b, -c), (-a, -b, c), (-a, b, c), (-a, b, -c))),
                ((0, 1, 0), ((-a, b, c), (a, b, c), (a, b, -c), (-a, b, -c)))):
            self.quad([(x + i, y + j, z + k) for i, j, k in corners], normal, color=color)

    def batch(self, first, **fields):
        self.batches.append({'first_index': first, 'index_count': len(self.indices) - first, 'texture': -1,
                             'mode': 0, 'alpha_test': False, 'blend': False, 'blend_mode': 'opaque',
                             'double_sided': True, 'source_material_type': 16, **fields})

    def write(self, folder, title, **fields):
        folder.mkdir(parents=True, exist_ok=True)
        (folder / 'vertices.bin').write_bytes(b''.join(struct.pack('<9f', *v) for v in self.vertices))
        (folder / 'normals.bin').write_bytes(b''.join(struct.pack('<3f', *n) for n in self.normals))
        (folder / 'indices.bin').write_bytes(struct.pack(f'<{len(self.indices)}I', *self.indices))
        axes = list(zip(*self.vertices))[:3]
        (folder / 'scene.json').write_text(json.dumps({
            'schema': 'screamer-scene/v1', 'title': title, 'animation_clock': 0,
            'vertices': {'file': 'vertices.bin', 'count': len(self.vertices), 'stride': 36, 'format': 'float32-le'},
            'normals': {'file': 'normals.bin', 'count': len(self.normals), 'stride': 12, 'format': 'float32-le',
                        'space': 'vertex-local'},
            'indices': {'file': 'indices.bin', 'count': len(self.indices), 'format': 'uint32-le'},
            'bounds': {'min': [min(a) for a in axes], 'max': [max(a) for a in axes]},
            'batches': self.batches, 'textures': self.textures, **fields}))


def checker(one, two, size=8, alpha=lambda x, y: 255):
    return lambda x, y: (*(one if (x // size + y // size) % 2 else two), alpha(x, y))


def world(folder, track, digests, large=False):
    """Road, buildings, fences, every blend equation, texture and placement animation.

    large adds as many triangles, materials and images as a real course has.
    """
    mesh, noise = Mesh(), random.Random(7)
    digest = iter(digests).__next__ if digests else lambda: None
    road = mesh.texture(folder, 'textures/road.png', (64, 64), lambda x, y: (*[90 + noise.randrange(50)] * 3, 255), digest())
    wall = mesh.texture(folder, 'textures/wall.png', (64, 64), checker((190, 120, 80), (150, 90, 60)), digest())
    fence = mesh.texture(folder, 'textures/fence.png', (64, 64),
                         checker((60, 160, 60), (40, 110, 40), 4, lambda x, y: 255 if x % 16 < 5 or y % 16 < 5 else 0), digest())
    crowd = mesh.texture(folder, 'textures/crowd.png', (128, 64), checker((220, 60, 60), (60, 60, 220), 4), digest())
    glass = mesh.texture(folder, 'textures/glass.png', (32, 32), checker((80, 140, 255), (120, 180, 255), 8, lambda x, y: 120))
    glow = mesh.texture(folder, 'textures/glow.png', (32, 32), lambda x, y: (
        *[max(0, 255 - int(17 * math.hypot(x - 15.5, y - 15.5)))] * 3, max(0, 255 - int(17 * math.hypot(x - 15.5, y - 15.5)))))
    frames = [mesh.texture(folder, f'textures/flag{n}.png', (32, 32), checker((250, 220, 40), (200, 40, 40), 2 + 3 * n)) for n in range(4)]
    first = len(mesh.indices)
    step = 250 if large else 2000
    for row in range(68000 // step):
        for column in range(-12000 // step, 12000 // step):
            x, z = column * step, 8000 - row * step
            height = lambda i, k: 0 if abs(i) <= 2000 else 120 * math.sin(i / 3100 + k / 5300)
            mesh.quad([(i, height(i, k), k) for i, k in ((x, z), (x + step, z), (x + step, z - step), (x, z - step))],
                      uv=((0, step / 500), (step / 500, step / 500), (step / 500, 0), (0, 0)))
    mesh.batch(first, texture=road)
    first = len(mesh.indices)
    for n in range(20):
        for side in (-1, 1):
            tall = 1200 + noise.randrange(1800)
            mesh.box((side * (4300 + noise.randrange(900)), tall / 2, 4000 - n * 3000), (1400, tall, 1900))
    mesh.batch(first, texture=wall)
    first = len(mesh.indices)
    for n in range(40):
        for x in (-2600, 2600):
            z = 6000 - n * 1500
            mesh.quad([(x, 0, z), (x, 0, z - 1400), (x, 600, z - 1400), (x, 600, z)], (1, 0, 0), uv=((0, 1), (3, 1), (3, 0), (0, 0)))
    mesh.batch(first, texture=fence, alpha_test=True)
    first = len(mesh.indices)
    for n in range(6):
        mesh.quad([(3000, 0, -n * 8000), (3000, 0, -n * 8000 - 2500), (3700, 900, -n * 8000 - 2500), (3700, 900, -n * 8000)], (-.7, .7, 0))
    mesh.batch(first, texture=crowd, source_track=track, source_material_offset={1: 1312, 2: 848, 3: 1936, 4: 1312, 6: 432}.get(track, 0))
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
    mesh.batch(first, texture=frames[0], animation_textures=frames, animation=-1)
    for index in range(380 if large else 0):
        size = ((64, 64), (64, 32), (128, 128), (32, 32), (128, 64), (128, 32), (256, 32), (64, 16), (16, 32), (8, 8))[index % 10]
        color = [noise.randrange(60, 220) for _ in range(3)]
        image = mesh.texture(folder, f'textures/block{index}.png', size, checker(color, [c // 2 for c in color], 4))
        if index % 2 == 0:  # the other images are only loaded, like most of a real course's
            first = len(mesh.indices)
            for n in range(12):
                mesh.box((noise.choice((-1, 1)) * (6200 + noise.randrange(5000)), 500, 5000 - (index * 12 + n) % 230 * 260), (500, 1000, 200))
            mesh.batch(first, texture=image)
    first = len(mesh.indices)
    mesh.quad([(-400, -400, 0), (400, -400, 0), (400, 400, 0), (-400, 400, 0)], (0, 0, 1))
    turns = [(math.cos(a), math.sin(a)) for a in (2 * math.pi * n / 32 for n in range(32))]
    mesh.batch(first, texture=crowd, transform_frames=[[c, -s, 0, s, c, 0, 0, 0, 1, 0, 1900, -9000] for c, s in turns])
    mesh.write(folder, 'Screamer Rally: captured original track', cull_back_faces=True,
               sky={'source': 'original-owned-Rally-DAT-BCK-low16', 'track_id': track})


PARTS = [('body', (0, 20, 0), False), ('hatch', (0, 20, 0), False), ('nose', (0, 20, 0), False),
         ('fli', (230, 109, -403), False), ('flx', (230, 109, -403), True), ('fai', (0, 20, 0), False),
         ('rli', (230, 109, 437), False), ('blx', (230, 109, 437), True), ('fri', (-232, 109, -403), False),
         ('frx', (-232, 109, -403), True), ('rri', (-232, 109, 437), False), ('brx', (-232, 109, 437), True)]


def parts(spin=0.0):
    turn = [1, 0, 0, 0, math.cos(spin), -math.sin(spin), 0, math.sin(spin), math.cos(spin)]
    return [{'slot': slot, 'position': list(at), 'rotation': turn if wheel else IDENTITY, 'wheel': wheel}
            for slot, (_, at, wheel) in enumerate(PARTS)]


def cars(folder, title, lights=False, large=False):
    mesh, instances, effects = Mesh(), [], []
    # Original car images come in many sizes, few of them powers of two.
    paint = [mesh.texture(folder, f'car-{n}/textures/paint.png', size, checker(color, (240, 240, 240), 16), straight=n % 2 == 1)
             for n, (color, size) in enumerate((((220, 30, 30), (64, 64)), ((30, 120, 40), (254, 48)), ((40, 60, 200), (70, 70)),
                                                ((240, 150, 20), (84, 40)), ((120, 40, 160), (80, 42)), ((30, 160, 170), (128, 22))))]
    hub = [mesh.texture(folder, f'car-0/textures/wheel{n}.png', (32, 32), lambda x, y, n=n: (
        *((210, 210, 210) if (math.atan2(y - 15.5, x - 15.5) * 5 / math.pi + n / 2) % 2 < 1 else (70, 70, 70)),
        255 if math.hypot(x - 15.5, y - 15.5) < 15 else 0)) for n in range(4)]
    pane = mesh.texture(folder, 'car-0/textures/pane.png', (16, 16), lambda x, y: (20, 40, 60, 150), straight=True)
    beam = mesh.texture(folder, 'car-0/textures/beam.png', (64, 140), lambda x, y: (
        *[128 + max(0, 110 - int(4 * abs(x - 31.5)) - y // 2)] * 3, 255), straight=True) if lights else -1
    shine = mesh.texture(folder, 'car-0/environment/textures/sky.png', (64, 64), lambda x, y: (100 + y * 2, 140 + y, 255, 255))
    smoke = [mesh.texture(folder, f'effects/textures/smoke{n}.png', (64, 64), lambda x, y, n=n: (
        210, 200, 180, max(0, 200 - n * 40 - int(7 * math.hypot(x - 31.5, y - 31.5)))), straight=True) for n in range(4)]
    shade = mesh.texture(folder, 'effects/textures/shadow.png', (64, 64), lambda x, y: (0, 0, 0, 130))
    mark = mesh.texture(folder, 'effects/textures/mark.png', (8, 8), lambda x, y: (40, 40, 40, 255))
    for n in range(6):
        name = f'scene:{157 + n}'
        def part(slot, build, **fields):
            first = len(mesh.indices)
            build()
            mesh.batch(first, instance_id=name, part_slot=slot, **fields)
        part(0, lambda: mesh.box((0, 150, 0), (560, 180, 1400)), texture=paint[n])
        part(0, lambda: mesh.box((0, 330, 60), (470, 170, 640)), texture=shine, source_material_type=160,
             texgen='original-reflection', reflection_textures=[shine])
        part(0, lambda: mesh.box((0, 330, 60), (472, 172, 642)), texture=pane, blend=True, blend_mode='alpha', source_material_type=256)
        part(1, lambda: mesh.box((0, 230, 600), (500, 40, 200), (.1, .1, .1, 1)), source_material_type=128)
        if lights:
            part(0, lambda: mesh.quad([(-260, 12, -700), (260, 12, -700), (900, 12, -4200), (-900, 12, -4200)]),
                 texture=beam, blend=True, blend_mode='modulate2x', source_material_type=288)
        for slot, (_, _, wheel) in enumerate(PARTS):
            if wheel:
                side = 45 if PARTS[slot][1][0] > 0 else -45
                part(slot, lambda: mesh.quad([(side, -110, -110), (side, -110, 110), (side, 110, 110), (side, 110, -110)], (1, 0, 0)),
                     texture=hub[0], alpha_test=True, animation_textures=hub, source_material_type=64)
                part(slot - 1, lambda: mesh.box((0, 0, 0), (80, 200, 200), (.05, .05, .05, 1)), source_material_type=128)
        instances.append({'id': name, 'name': f'auto{n + 1}', 'model': 1590 + n, 'position': [0, 0, 0], 'rotation': IDENTITY,
                          'part_names': [p[0] for p in PARTS], 'parts': parts()})
    def effect(kind, number, build, **fields):
        first, name = len(mesh.indices), f'{kind}:{number}'
        build()
        mesh.batch(first, instance_id=name, effect=kind, **fields)
        pose = {'id': name, 'model': 1500 + len(effects), 'animation': -1, 'position': [0, 0, 0], 'rotation': IDENTITY, 'effect': kind}
        if kind == 'smoke':
            pose['billboard_angles'] = [0, 0, 0]
        effects.append(pose)
    for n in range(96 if large else 24):
        effect('smoke', n, lambda: mesh.quad([(-150, -150, 0), (150, -150, 0), (150, 150, 0), (-150, 150, 0)], (0, 0, 1)),
               texture=smoke[0], animation_textures=smoke, blend=True, blend_mode='alpha', source_material_type=288)
    for n in range(6):
        effect('shadow', n, lambda: mesh.quad([(-330, 6, 760), (330, 6, 760), (330, 6, -760), (-330, 6, -760)]),
               texture=shade, blend=True, blend_mode='alpha', source_material_type=288)
    for n in range(60 if large else 12):
        effect('mark', n, lambda: mesh.quad([(-60, 4, 300), (60, 4, 300), (60, 4, -300), (-60, 4, -300)]), texture=mark)
    mesh.write(folder, title, dynamic_instances=instances, effect_instances=effects, statistics={'car_instances': 6})


def show(root):
    """The authored cars on the stage that the menus show them on."""
    cars(root / 'cars', 'Screamer Rally: original show cars')
    path = root / 'cars/scene.json'
    text = path.read_text()
    for n in range(6):
        text = text.replace(f'"scene:{157 + n}"', f'"show:{n}"')
    scene = json.loads(text)
    scene.update(effect_instances=[], batches=[batch for batch in scene['batches'] if 'effect' not in batch])
    show_cars.turntable(scene, root / 'cars')
    path.write_text(json.dumps(scene))
    show_cars.empty_world(root / 'world')


def china_digest(role):
    """The first original image that the renderer's table gives this role on China's course."""
    table = (Path(__file__).resolve().parents[1] / 'Sources/ChinaMaterials.inc').read_text()
    return next(line.split('"')[1] for line in table.splitlines() if line.strip().startswith('{"') and f'ChinaRole::{role}}}' in line)


def write_assets(root, track=2, large=False):
    """track selects the HD course; 2 also exercises its hand-mapped materials."""
    digests = [china_digest(role) for role in ('Road', 'Brick', 'Forest', 'Crowd')] if track == 2 else []
    world(root / 'world', track, digests, large)
    cars(root / 'cars', 'Screamer Rally: original Day cars', large=large)
    cars(root / 'night/cars', 'Screamer Rally: original Night cars and light geometry', lights=True, large=large)
    png(root / 'sky.png', 256, 256, lambda x, y: (70 + y // 4, 120 + y // 3, 235, 255) if (x // 32 + y // 32) % 5 else (245, 245, 250, 255))
    png(root / 'night/sky.png', 256, 256, lambda x, y: (255, 255, 230, 255) if (x * 37 + y * 91) % 397 == 0 else (8, 10, 40 + y // 8, 255))
    show(root / 'show')


def hud(folder):
    """One centred layer with position strip, text blocks and the round dial's landmarks."""
    x0, y0, width, height = 16, 6, 611, 455
    data = bytearray(width * height * 4)
    def fill(x, y, w, h, bgr):
        for row in range(y - y0, y - y0 + h):
            data[(row * width + x - x0) * 4:(row * width + x - x0 + w) * 4] = bytes((*bgr, 255)) * w
    fill(216, 29, 209, 3, (40, 200, 240))
    for n in range(5):
        fill(250 + n * 34, 18, 7, 10, (60, 220, 60))
    fill(20, 20, 70, 40, (210, 210, 210)); fill(560, 20, 50, 50, (210, 210, 210)); fill(20, 140, 90, 12, (40, 60, 240))
    fill(530, 414, 88, 42, (20, 20, 20)); fill(540, 422, 40, 16, (60, 230, 60))
    fill(474, 396, 12, 12, (230, 230, 230)); fill(515, 326, 12, 12, (230, 230, 230))
    fill(579, 346, 12, 12, (40, 60, 230)); fill(597, 384, 12, 12, (40, 60, 230)); fill(600, 440, 18, 14, (200, 200, 200))
    (folder / 'hud-center.bgra').write_bytes(data)
    (folder / 'hud-stretch.bgra').write_bytes(bytes((10, 10, 10, 255)) * 640)
    layer = lambda x, y, w, h, name, anchor: {'x': x, 'y': y, 'width': w, 'height': h, 'stride': w * 4, 'format': 'bgra8',
                                              'anchor': anchor, 'premultiplied': True, 'path': str(folder / name)}
    return [layer(x0, y0, width, height, 'hud-center.bgra', 'center'), layer(0, 479, 640, 1, 'hud-stretch.bgra', 'stretch')]


def frame(number, race):
    """The original picture: stripes for menus, a marked rear-view mirror for races."""
    base = (90, 60, 30) if race else (150, 40, 40)
    rows = []
    for y in range(480):
        shade = (y + number * 3) % 120
        row = bytearray(bytes((min(255, base[0] + shade), min(255, base[1] + shade // 2), base[2], 255)) * 640)
        if race and 34 <= y < 118:
            row[161 * 4:481 * 4] = b''.join(bytes((60, 230, 60, 255) if (x // 20 + y // 20) % 2 else (230, 60, 230, 255)) for x in range(320))
        if not race and 200 <= y < 280:
            row[170 * 4:470 * 4] = bytes((40, 200, 250, 255)) * 300
        rows.append(bytes(row))
    return b''.join(rows)


def atomic(path, data):
    temporary = path.with_name('.' + path.name)
    temporary.write_bytes(data)
    os.replace(temporary, path)


def camera(position, heading, pitch, projection, **fields):
    forward = (math.sin(heading) * math.cos(pitch), math.sin(pitch), -math.cos(heading) * math.cos(pitch))
    right = (math.cos(heading), 0.0, math.sin(heading))
    up = (right[1] * forward[2] - right[2] * forward[1], right[2] * forward[0] - right[0] * forward[2], right[0] * forward[1] - right[1] * forward[0])
    return {'position': list(position), 'rotation': [*[-v for v in right], *[-v for v in up], *forward],
            'projection': projection, 'original_draw_distance': 50000, **fields}


MAIN = {'width': 640, 'height': 480, 'fx': 256.0, 'fy': 307.2, 'cx': 319.0, 'cy': 312.0, 'near': 128.0}
REAR = {'width': 640, 'height': 70, 'fx': 256.0, 'fy': 128.0, 'cx': 319.0, 'cy': 45.0, 'near': 128.0}
HALF = {**MAIN, 'height': 240, 'cy': 153.6}


def poses(t, smoke, marks):
    result = []
    travelled = SPEED * t
    for n in range(6):
        x = 0 if n == 0 else (-900, 850, -300, 1200, -1300)[n - 1]
        z = -(travelled % LENGTH) - (0, 1500, 2600, 4200, 5200, -1600)[n]
        yaw = .06 * math.sin(t * 1.3 + n)
        turn = [math.cos(yaw), 0, math.sin(yaw), 0, 1, 0, -math.sin(yaw), 0, math.cos(yaw)]
        result.append({'id': f'scene:{157 + n}', 'name': f'auto{n + 1}', 'model': 1590 + n, 'position': [x, 0, z], 'rotation': turn,
                       'animation': int(t * 9000) % 65536, 'parts': parts(-travelled / 110), 'reflection_scroll': [(t * .3) % 1, (t * .1) % 1],
                       'reflection_phase': 0})
        result.append({'id': f'shadow:{n}', 'model': 1524 + n, 'position': [x, 0, z], 'rotation': turn, 'animation': -1})
    for n in range(smoke):
        age = (t * 1.5 + n / smoke) % 1
        car = result[(n % 6) * 2]['position']
        result.append({'id': f'smoke:{n}', 'model': 1500 + n, 'position': [car[0] + 200 * (-1) ** n, 60 + age * 300, car[2] + 500 + age * 900],
                       'rotation': IDENTITY, 'billboard_angles': [0, 0, 0], 'animation': int(age * 65535)})
    for n in range(marks):
        result.append({'id': f'mark:{n}', 'model': 1530 + n, 'position': [230 * (-1) ** n, 0, -(travelled % LENGTH) + 900 + n * 350],
                       'rotation': IDENTITY, 'animation': -1})
    return result


# seconds, status, mode, camera mode, mirror (or 'split' for two players)
SCRIPT = [(1.0, 'loading', None, 0, False), (3.0, 'menu', 'framebuffer', 0, False), (7.0, 'race', 'race', 2, False),
          (4.0, 'race', 'race', 2, True), (3.0, 'race', 'race', 1, False), (2.0, 'paused', 'framebuffer', 2, False),
          (1e9, 'race', 'race', 2, True)]


def pages():
    """One menu of every kind, as the bridge words them, but without a game behind them."""
    track = lambda n: menu_state.TRACKS[n]
    rows = lambda names, free=99: [{'text': name, 'locked': n >= free} for n, name in enumerate(names)]
    keys = [menu_state.CHOOSE, menu_state.SELECT, menu_state.BACK]
    names, cars_ = [course[0] for course in menu_state.TRACKS], [car[0] for car in menu_state.CARS]
    facts = [{'label': 'Surface', 'value': track(1)[2]}, {'label': 'Difficulty', 'stars': 2}, {'label': 'Best time, 3 laps', 'value': '3:41.07', 'note': 'ABC'},
             {'label': 'Best lap', 'value': menu_state.clock(0.)}]
    parts = [{'label': label, 'value': str(n % 5 + 1), 'level': (n % 5 + 1) / 5} for n, (label, _) in enumerate(menu_state.PARTS)]
    main = {'screen': 'main', 'title': 'Main menu', 'track': 5, 'night': True, 'selected': 1, 'hints': keys,
            'cards': [{'icon': icon, 'text': text, 'note': note} for icon, text, note in (*menu_state.MODES[:3], menu_state.TWO_PLAYERS, menu_state.MODES[4])]}
    return [
        main,
        {'screen': 'tracks', 'title': 'Track', 'over': 'Arcade', 'track': 3, 'night': False, 'rows': rows(names, 3), 'selected': 1, 'facts': facts,
         'picture': menu_state.PHOTO, 'hints': keys},
        {'screen': 'cars', 'title': 'Car', 'over': 'Arcade', 'track': 4, 'night': False, 'stage': 1, 'rows': rows(cars_, 4), 'selected': 1,
         'picture': menu_state.CAR, 'facts': menu_state.Menus.car_facts(1), 'hints': keys},
        {'screen': 'garage', 'title': 'Car', 'over': 'Time attack', 'track': 6, 'night': False, 'stage': 3, 'rows': rows(cars_), 'selected': 3,
         'across': True, 'facts': parts, 'hints': keys},
        {'screen': 'settings', 'title': 'Settings', 'track': 1, 'night': True, 'rows': [{'text': label, 'value': values[0]} for label, values in menu_state.SETTINGS if label != 'Detail level'],
         'selected': 2, 'hints': keys},
        {'screen': 'name', 'title': 'Your name', 'track': 2, 'night': True, 'grid': {'cursor': 9, 'letters': ['A', 'B', 'C'], 'typed': 1}, 'hints': keys,
         'dialog': {'text': 'Exit Screamer Rally?', 'options': ['Yes', 'No'], 'selected': 1}},
        {'screen': 'scores', 'title': 'High scores', 'track': 0, 'night': True, 'choices': rows(['Total time', 'Arcade', '3 laps', 'Wales', 'Replay'], 4), 'choice': 3,
         'table': {'rows': [[str(n + 1), 'ABC', cars_[n % 5], menu_state.clock(200 + n * 1.31)] for n in range(15)], 'selected': 5}, 'hints': keys},
        menu_state.loading({'track': 5}),
        menu_state.picture(),
    ]


PAUSE = {'screen': 'pause', 'title': 'Pause', 'rows': [{'text': text} for text in menu_state.PAUSE if text != 'CD player'], 'selected': 1, 'hints': [menu_state.CHOOSE, menu_state.SELECT]}
FINISH = {'screen': 'finish', 'title': '1st', 'over': 'Congratulations!', 'facts': [{'label': 'Total time', 'value': '3:24.81'}, {'label': 'Best lap', 'value': '1:06.40'}]}
RESULT = {'screen': 'result', 'title': 'Result', 'over': 'Championship, Arizona', 'track': 5, 'night': False, 'choices': [{'text': 'Replay'}, {'text': 'Continue'}], 'choice': 1,
          'table': {'rows': [[str(n + 1), 'ABC', menu_state.CARS[n % 5][0], menu_state.clock(204.81 + 2.3 * n), f'{(10, 6, 3, 1, 0, 0)[n]} pts'] for n in range(6)], 'selected': 0},
          'facts': [{'label': 'Place', 'value': '1st of 6'}, *FINISH['facts']], 'hints': [menu_state.SIDEWAYS, menu_state.SELECT]}
DUEL = [{'lap': 1, 'laps': 2, 'cars': 2, 'place': n + 1, 'lap_time': 12.3, 'total_time': 12.3, 'speed_kmh': 180. - 9*n, 'engine': .7, 'gear': 4, 'player': n + 1, 'name': name,
         'finished': None, 'leader': f'scene:{158 - n}', 'course': [{'share': .3, 'own': n == 0, 'player': 1}, {'share': .26, 'own': n == 1, 'player': 2}],
         'messages': {'countdown': None, 'turn': 1, 'gap': (-1.31, 1.31)[n], 'new_best_lap': False, 'wrong_way': False}} for n, name in enumerate(('ABC', 'XYZ'))]
WINNER = {'screen': 'result', 'title': 'ABC wins', 'over': 'Two players, Arizona, 2 laps', 'track': 5, 'night': False, 'choices': [{'text': 'Race again'}, {'text': 'Exit'}], 'choice': 0,
          'table': {'rows': [['1', 'ABC', 'Shield', '3:24.81'], ['2', 'XYZ', 'Shield', '3:29.02']], 'selected': None, 'players': [1, 2]},
          'facts': [{'label': 'Best lap ABC', 'value': '1:06.40'}, {'label': 'Best lap XYZ', 'value': '1:07.12'}], 'hints': [menu_state.SIDEWAYS, menu_state.SELECT]}
MENUS = [(4.0, 'menu', 'framebuffer', 0, False, page) for page in pages()] + [(6.0, 'race', 'race', 2, False), (4.0, 'race', 'race', 2, True, PAUSE), (3.0, 'race', 'race', 2, True),
                                                                              (4.0, 'race', 'race', 2, False, FINISH), (1e9, 'race', 'race', 2, False, RESULT)]
SCRIPTS = {'whole': SCRIPT, 'race': SCRIPT[-1:], 'split': [(1e9, 'race', 'race', 2, 'split')], 'menus': MENUS,
           'duel': [(8.0, 'race', 'race', 2, 'split'), (4.0, 'race', 'race', 2, 'split', PAUSE), (1e9, 'race', 'race', 2, 'split', WINNER)]}


def in_language(page, session):
    """As the bridge does it: the app says which language it wants."""
    try:
        wanted = json.loads((session / 'input.json').read_text()).get('language')
    except (OSError, ValueError):
        wanted = None
    return german.page(page) if wanted == 'de' else page


def publish(assets, session, seconds, condition='day', script=SCRIPT):
    """Write state.json at 100 Hz with 33 poses a second until the time is up."""
    session.mkdir(parents=True, exist_ok=True)
    layers = hud(session)
    pictures = {race: [frame(n, race) for n in range(6)] for race in (False, True)}
    track = json.loads((assets / 'world/scene.json').read_text())['sky']['track_id']
    effects = [pose['effect'] for pose in json.loads((assets / 'cars/scene.json').read_text())['effect_instances']]
    exhibits = json.loads((assets / 'show/cars/scene.json').read_text())
    exhibits = exhibits['dynamic_instances'] + exhibits['effect_instances']
    grey = {'enabled': False, 'kind': 'rally', 'ground_rgb': [189, 190, 189], 'flat_rgb': [189, 190, 189]}
    sky = {'enabled': True, 'kind': 'rally', 'ground_rgb': [64, 80, 48], 'flat_rgb': [0, 0, 0]}
    paths = lambda folder, picture: {'world_scene': str(assets / 'world/scene.json'), 'cars_scene': str(assets / folder / 'scene.json'),
                                     'sky_texture': str(assets / picture)}
    variants = {'schema': 'screamer-original-conditions/v1', 'original': 'day',
                'night': {'available': True, 'sky': {**sky, 'ground_rgb': [8, 10, 12]}, **paths('night/cars', 'night/sky.png'),
                          'night_fog': {'near': 6000, 'far': 35000, 'color': [0, 0, 0]}},
                'fog': {'available': True, 'sky': grey, **paths('cars', 'sky.png'),
                        'glide_fog': {'color_rgb': [184, 184, 184], 'table': [min(255, n * 5) for n in range(64)], 'w_scale': 1, 'far_distance': 25000}}}
    epoch, started, sequence, shown, sample = 'authored-race', time.monotonic(), 0, -1, None
    while (elapsed := time.monotonic() - started) < seconds:
        left = elapsed
        for length, status, mode, view, mirror, *page in script:
            if left < length:
                break
            left -= length
        tick = int(elapsed * 100 / 3)
        now = now_ns()
        if status == 'race' and (sample is None or sample[0] != tick):
            sample = (tick, now, tick * .03)
        sequence += 1
        state = {'schema': 'screamer-live/v1', 'profile': 'screamerrally-3dfx-v1', 'epoch': epoch, 'sequence': sequence, 'seq': sequence,
                 'published_monotonic_ns': now, 'sample_monotonic_ns': sample[1] if sample else now, 'physics_period_ms': 30,
                 'status': status, 'mode': mode or 'framebuffer', 'running': True, 'is_attract': False, 'is_split_screen': False,
                 'race_flags': 1, 'real_clock': sample[2] if sample and status == 'race' else None, 'camera_mode': view, 'track_id': track, 'scene_epoch': 'authored-scene', 'cull_back_faces': True,
                 'error': None, 'asset_error': None, 'hidden_instance_ids': [], 'menu': in_language(page[0], session) if page else None}
        if mode:
            number = int(elapsed * 30)
            race = status in ('race', 'paused')
            picture = session / f'frame-{number % 4}.bgra'
            if number != shown:
                atomic(picture, pictures[race][number % 6])
                shown = number
            state['framebuffer'] = {'width': 640, 'height': 480, 'stride': 2560, 'format': 'bgra8', 'sequence': number + 1,
                                    'capture_ns': now, 'path': str(picture)}
        if status == 'menu' and page:
            state.update(sample_monotonic_ns=now, assets={'epoch': 'show', 'world_scene': str(assets / 'show/world/scene.json'),
                                                          'cars_scene': str(assets / 'show/cars/scene.json')})
            if 'stage' in page[0]:
                state.update(mode='stage', camera=show_stage.camera(bool(page[0].get('across'))),
                             instances=show_stage.poses(exhibits, page[0]['stage'], left))
        if mode == 'race':
            t = sample[2]
            z = -(SPEED * t % LENGTH)
            eye = (0, 330, z - 200) if view == 1 else (60 * math.sin(t), 520, z + 1700)
            state.update(camera=camera(eye, .05 * math.sin(t * .7), -.12, MAIN), instances=poses(t, effects.count('smoke'), effects.count('mark')), sky=sky,
                         animation_clock=int(t * 6000) % 65536,
                         assets={'epoch': 'authored-scene', 'condition_variants': variants, **paths('cars', 'sky.png')},
                         hud={'schema': 'screamer-hud/v2', 'complete': True, 'layer_revision': 1, 'layers': layers,
                              'rects': [{'x': 161, 'y': 34, 'width': 320, 'height': 84, 'anchor': 'center'}] if mirror else []})
            if page and page[0]['screen'] != 'pause':
                state['hud'].update(instruments=False, layers=[])       # the results replace the original overlay
            if view == 1:
                state['hidden_instance_ids'] = ['scene:157', 'shadow:0']
            if mirror:
                state['mirror_camera'] = camera((0, 420, z), math.pi, -.05, REAR, source_view='mirror', hidden_instance_ids=['scene:157', 'shadow:0'])
            if mirror == 'split':
                del state['mirror_camera']
                state['hud']['rects'] = []
                state.update(is_split_screen=True, race_flags=0x41, camera=camera(eye, .05 * math.sin(t * .7), -.12, HALF, source_view='player_one'),
                             second_camera=camera((-900, 520, z + 200), -.05 * math.sin(t * .9), -.12, HALF, source_view='player_two', camera_mode=2))
                if script is SCRIPTS['duel']:
                    # As with own instruments: nothing of the original, which rests after a moment.
                    state['hud'].update(instruments=False, layers=[])
                    state.update(race_huds=DUEL if not page or page[0] is PAUSE else None, original_hidden=elapsed > 3)
        atomic(session / 'state.json', json.dumps(state).encode())
        time.sleep(max(0, started + sequence * .01 - time.monotonic()))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--assets', type=Path, required=True, help='Folder for the authored assets, created when missing')
    parser.add_argument('--session', type=Path, required=True)
    parser.add_argument('--seconds', type=float, default=30)
    parser.add_argument('--track', type=int, default=2, choices=range(7))
    parser.add_argument('--large', action='store_true', help='As much geometry and as many images as a real course')
    parser.add_argument('--script', choices=SCRIPTS, default='whole', help='race and split skip the menu and the pause')
    options = parser.parse_args()
    if not (options.assets / 'world/scene.json').exists():
        write_assets(options.assets, options.track, options.large)
    publish(options.assets, options.session, options.seconds, script=SCRIPTS[options.script])
