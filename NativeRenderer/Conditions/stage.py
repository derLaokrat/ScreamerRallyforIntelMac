# SPDX-License-Identifier: GPL-3.0-only
"""The five cars on a turntable, for the menus. The turntable is authored here."""
from array import array
import json
import math
from pathlib import Path

from car_files import CARS, scene_with
from live_parts import WHEEL_FACES
from original_3dfx import png, sha, write_array

MODEL = 4000            # any numbers do that the app takes for a model, as long as cars and poses agree on them
CHINA = 2               # its sky is the one that the paint and the windows reflect here
STILL = [1., 0., 0., 0., 1., 0., 0., 0., 1.]


def shadow_picture(size=128):
    def shade(x, y):
        across, along = abs((x+.5)/size*2-1)*430, abs((y+.5)/size*2-1)*820
        outside = math.hypot(max(across-150, 0)/250, max(along-500, 0)/290)
        return bytes((0, 0, 0, round(215*max(0., 1-outside)**1.7)))
    return size, b''.join(shade(x, y) for y in range(size) for x in range(size))


def turntable(scene, radius=900., steps=96):
    """A dial like the one of the race instruments, and the shadow of a car.

    Both join the cars as flat effects, which the app paints in this order below
    them. The dial (table:0) stands still while the shadow turns with its car.
    """
    size, pixels = shadow_picture()
    folder = scene.output / 'stage'
    folder.mkdir()
    (folder / 'shadow.png').write_bytes(png(size, size, pixels))
    (folder / 'shadow.rgba').write_bytes(pixels)
    shadow = len(scene.textures)
    scene.textures.append({'path': 'stage/shadow.png', 'rgba_file': 'stage/shadow.rgba', 'width': size, 'height': size, 'picture_sha256': sha(pixels)})

    def layer(name, color, quads, texture=None):
        first = len(scene.indices)
        for quad in quads:
            start = len(scene.vertices)//9
            for x, z, u, v in quad:
                scene.vertices.extend((x, 2., z, u, v, *color))
                scene.normals.extend((0., 1., 0.))
            scene.indices.extend((start, start+1, start+2, start, start+2, start+3))
        scene.batches.append({'first_index': first, 'index_count': len(scene.indices)-first, 'texture': texture, 'instance_id': name,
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
    scene.effects += [{'id': name, 'effect': 'shadow', 'model': MODEL+CARS+n, 'animation': -1, 'position': [0, 0, 0], 'rotation': STILL}
                      for n, name in enumerate(('table:0', 'shadow:0'))]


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
        'batches': [{'first_index': 0, 'index_count': 3, 'texture': None, 'mode': 2, 'alpha_test': False, 'blend': False, 'blend_mode': 'opaque'}]}) + '\n')


def stage_scene(models, output):
    """Write the cars of the menus. Returns the paths of world and cars, and the roster for the poses."""
    output = Path(output)
    scene, surroundings = scene_with(models, CHINA, False, output / 'cars')
    for car in range(CARS):
        place = ('cars', f'{car}-0')
        model = models.get(*place)
        parts = [{**part, 'wheel': model['part_names'][part['slot']] in WHEEL_FACES} for part in model['places']]
        driver = {'id': f'show:{car}', 'name': f'auto{car+1}', 'model': MODEL+car, 'position': [0, 0, 0], 'angles': [0, 0, 0], 'rotation': STILL}
        scene.add_car(driver, models.folder(*place), model, surroundings,
                      {'parts': parts, 'animation': 0, 'reflection_scroll': [0., 0.], 'reflection_phase': 0})
    turntable(scene)
    cars = scene.write(course={'track': CHINA, 'night': False})
    empty_world(output / 'world')
    return output / 'world/scene.json', cars, scene.cars + scene.effects
