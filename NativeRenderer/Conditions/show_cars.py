# SPDX-License-Identifier: GPL-3.0-only
"""The five cars of Rally on a stage of their own, for the menus.

Races decode their cars from the owned archives with a captured race as the
template (rally.export_night_cars). The menus have no race yet, so this module
hands the same decoder an exhibition instead: each car at the origin with its
wheels where the file puts them. The turntable below them is authored here, and
nothing in it comes from the game.
"""
from array import array
import json
import math
from pathlib import Path
import shutil
import struct
import sys
import tempfile

from live_parts import PART_SIZE, ROOT_SIZE, WHEEL_FACES
from original_3dfx import RawAssets, archive_entry, png, require, write_array
from rally import EXE_SHA256, export_night_cars, sha

CARS = 5
MODEL = 4000            # any numbers do that the app takes for a model, as long as cars and poses agree on them
FIRST, APART = 0x10000, 0x1000
COLORS = {0x173f9c: 0xedc, 0x173fa0: 0xedc, 0x173fa4: 0}


class Exhibition:
    """What the race decoder asks a captured memory for."""

    def __init__(self, game_root, scratch):
        archive = Path(game_root) / 'GFX/CARS102.DAT'
        self.roots, self.names, self.places = {}, [], []
        for car in range(CARS):
            banks = [archive_entry(archive, f'AUTO{car+1}.{kind}')[0] for kind in ('3DX', 'MLB', 'HIC')]
            assets = RawAssets(*banks, scratch / str(car), single_model=True)
            model = assets.model()
            data, names, places = bytearray(ROOT_SIZE + PART_SIZE*model['parts']), [], []
            struct.pack_into('<I', data, 0, MODEL + car)
            for slot in range(model['parts']):
                offset = next((level[slot] for level in model['levels'] if level[slot]), None)
                if not offset:
                    continue
                part = assets.part(model, offset)
                turn, position = assets.placement(model, slot)
                names.append(part['name'])
                places.append({'slot': slot, 'position': [float(v) for v in position], 'rotation': [float(v) for row in turn for v in row],
                               'wheel': part['name'] in WHEEL_FACES})
            self.roots[FIRST + car*APART] = bytes(data)
            self.names.append(names)
            self.places.append(places)
        self.sha256 = sha(b''.join(self.roots.values()))

    @staticmethod
    def link(address, size=4):
        return address

    def rd32(self, address):
        if address in self.roots:
            return MODEL + (address-FIRST)//APART
        return COLORS.get(address, 0)

    def bytes(self, address, size):
        return self.roots[address][:size]

    def scene(self):
        identity = [1., 0., 0., 0., 1., 0., 0., 0., 1.]
        cars = [{'id': f'show:{car}', 'name': f'auto{car+1}', 'model': MODEL + car, 'address': FIRST + car*APART,
                 'parts_b': FIRST + car*APART + ROOT_SIZE, 'part_names': self.names[car], 'position': [0, 0, 0], 'rotation': identity}
                for car in range(CARS)]
        return {'schema': 'screamer-scene/v1', 'provenance': {'ram_sha256': self.sha256}, 'coordinates': {},
                'vertices': {'file': 'vertices.bin', 'stride': 36, 'format': 'float32-le'}, 'indices': {'file': 'indices.bin', 'format': 'uint32-le'},
                'dynamic_instances': cars, 'instances': cars}


def turntable(scene, folder, radius=900., steps=96):
    """A dial like the one of the race instruments, and the shadow of a car.

    Both join the cars as flat effects, which the app paints in this order below
    them. The dial (table:0) stands still while the shadow turns with its car.
    """
    size = 128
    def shade(x, y):
        across, along = abs((x+.5)/size*2-1)*430, abs((y+.5)/size*2-1)*820
        outside = math.hypot(max(across-150, 0)/250, max(along-500, 0)/290)
        return bytes((0, 0, 0, round(215*max(0., 1-outside)**1.7)))
    (folder / 'show').mkdir()
    pixels = b''.join(shade(x, y) for y in range(size) for x in range(size))
    (folder / 'show/shadow.png').write_bytes(png(size, size, pixels))
    (folder / 'show/shadow.rgba').write_bytes(pixels)
    shadow = len(scene['textures'])
    scene['textures'].append({'path': 'show/shadow.png', 'rgba_file': 'show/shadow.rgba', 'width': size, 'height': size,
                              'sha256': sha(pixels), 'variant': 'original-alpha'})
    first_vertex, first_index = scene['vertices']['count'], scene['indices']['count']
    vertices, indices = array('f'), array('I')

    def layer(name, color, quads, texture=None):
        first = len(indices)
        for quad in quads:
            start = first_vertex + len(vertices)//9
            for x, z, u, v in quad:
                vertices.extend((x, 2., z, u, v, *color))
            indices.extend((start, start+1, start+2, start, start+2, start+3))
        scene['batches'].append({'first_index': first_index+first, 'index_count': len(indices)-first, 'texture': texture, 'instance_id': name,
                                 'effect': 'shadow', 'mode': 6, 'alpha_test': False, 'blend': True, 'blend_mode': 'alpha', 'source_material_type': 0x120})

    def ring(inner, outer, start=0., end=math.tau, parts=steps):
        turn = [start+(end-start)*n/parts for n in range(parts+1)]
        point = lambda a, r: (r*math.cos(a), r*math.sin(a), 0, 0)
        return [(point(a, inner), point(a, outer), point(b, outer), point(b, inner)) for a, b in zip(turn, turn[1:])]

    def ticks(which):
        return [quad for n in which for quad in ring(radius-(88 if n % 3 == 0 else 66), radius-42, n*math.tau/36-.005, n*math.tau/36+.005, 1)]
    red = (3, 4, 5, 6)
    layer('table:0', (14/255, 17/255, 22/255, .58), ring(0, radius))
    layer('table:0', (1, 1, 1, .36), ring(radius-32, radius-26))
    layer('table:0', (1, 1, 1, .46), ticks([n for n in range(36) if n not in red]))
    layer('table:0', (1, 74/255, 36/255, .95), ticks(red))
    layer('shadow:0', (1, 1, 1, 1), [((-430, -820, 0, 0), (430, -820, 1, 0), (430, 820, 1, 1), (-430, 820, 0, 1))], shadow)
    for name, values in (('vertices', vertices), ('indices', indices), ('normals', array('f', [0, 1, 0]*(len(vertices)//9)))):
        if sys.byteorder != 'little':
            values.byteswap()
        with (folder / scene[name]['file']).open('ab') as stream:
            values.tofile(stream)
        scene[name]['count'] += len(values)//{'vertices': 9, 'indices': 1, 'normals': 3}[name]
    scene['effect_instances'] = [{'id': name, 'effect': 'shadow', 'model': MODEL+CARS+n, 'animation': -1, 'position': [0, 0, 0],
                                  'rotation': [1., 0., 0., 0., 1., 0., 0., 0., 1.]} for n, name in enumerate(('table:0', 'shadow:0'))]


def empty_world(folder):
    """The app wants a course. This one is a single speck far below the cars."""
    folder.mkdir()
    write_array(folder / 'vertices.bin', array('f', [value for x, z in ((0, 0), (1, 0), (0, 1)) for value in (x, -3000, z, 0, 0, 0, 0, 0, 1)]))
    write_array(folder / 'indices.bin', array('I', [0, 1, 2]))
    (folder / 'scene.json').write_text(json.dumps({
        'schema': 'screamer-scene/v1', 'title': 'Screamer Rally: stage for the menus',
        'vertices': {'file': 'vertices.bin', 'count': 3, 'stride': 36, 'format': 'float32-le'},
        'indices': {'file': 'indices.bin', 'count': 3, 'format': 'uint32-le'},
        'bounds': {'min': [-1000, 0, -1000], 'max': [1000, 700, 1000]}, 'textures': [],
        'batches': [{'first_index': 0, 'index_count': 3, 'texture': None, 'mode': 2, 'alpha_test': False, 'blend': False, 'blend_mode': 'opaque'}]}, indent=2) + '\n')


def export_show(game_root, output):
    """Write output/world and output/cars, or raise without leaving anything half done."""
    game_root, output = Path(game_root), Path(output)
    require(sha((game_root / 'STRT3FX.EXE').read_bytes()) == EXE_SHA256, 'Original Rally executable profile differs')
    require(not output.exists(), 'Refusing to overwrite the cars for the menus')
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as folder:
        folder = Path(folder)
        show = Exhibition(game_root, folder / 'scratch')
        (folder / 'base.json').write_text(json.dumps(show.scene()))
        made = folder / 'show'
        made.mkdir()
        # China's sky is the one that the paint and the windows reflect here.
        export_night_cars(game_root, folder / 'base.json', made / 'cars', track_id=2, capture=show, condition=0,
                          car_records={f'show:{car}': (0, car+1) for car in range(CARS)})
        path = made / 'cars/scene.json'
        scene = json.loads(path.read_text())
        for car, places in zip(scene['dynamic_instances'], show.places):
            car['parts'] = places
        turntable(scene, made / 'cars')
        scene['instances'] = scene['dynamic_instances']
        scene.pop('files_sha256')
        path.write_text(json.dumps(scene, indent=2) + '\n')
        empty_world(made / 'world')
        shutil.move(str(made), str(output))
    return output
