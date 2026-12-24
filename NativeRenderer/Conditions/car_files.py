# SPDX-License-Identifier: GPL-3.0-only
"""The cars of Screamer Rally with their dust, shadows and tire marks, read from the files of the game.

Everything is decoded once and kept (library.py). When a race begins, only its
list of drivers is new: race_scene() then puts the scene of its cars together
from what is ready, without reading a single picture.
"""
from array import array
import json
from pathlib import Path
import sys

from live_parts import pose_fields
from original_3dfx import RawAssets, archive_entry, require, rgb565, write_array

CARS = 5
FLAT, ENVIRONMENT = 2, 5
# What moves in a race besides the cars: the file of its model, and what it is for the app.
EFFECTS = {'asmoke': 'smoke', 'a2smoke': 'smoke', 'aztri': 'mark', 'az1tri': 'mark', 'ashadow': 'shadow'}


def dust_colors(game_root, track):
    """Two kinds of dust, as the text file of a course gives them, with four bits for each part."""
    text = archive_entry(Path(game_root) / f'DATA/MAP{track+1}.DAT', f'MAP{track+1}DAT.DTR')[0].decode('latin-1').splitlines()
    colors = []
    for name in ('* asmoke (rgb)', '* a2smoke'):
        line = next((n for n, row in enumerate(text) if row.strip().lower() == name), None)
        require(line is not None and line+1 < len(text), 'The dust of a course has no color')
        parts = [int(word[1:]) for word in text[line+1].split()[:3]]
        require(len(parts) == 3 and all(0 <= part <= 255 for part in parts), 'The dust of a course has an unknown color')
        colors.append(sum((part >> 4) << shift for part, shift in zip(parts, (8, 4, 0))))
    return (*colors, 0)


class Pieces:
    """The surfaces of one model, each with its own triangles."""

    def __init__(self, assets):
        self.assets, self.vertices, self.normals, self.indices = assets, array('f'), array('f'), array('I')
        self.batches, self.names, self.places = [], [], []
        model = assets.model()
        for slot in range(model['parts']):
            offset = next((level[slot] for level in model['levels'] if level[slot]), None)
            part = assets.part(model, offset) if offset else None
            self.names.append(part and part['name'])
            if part:
                turn, place = assets.placement(model, slot)
                self.places.append({'slot': slot, 'position': [float(v) for v in place], 'rotation': [float(v) for row in turn for v in row]})
                self.add(slot, part)

    def add(self, slot, part):
        groups = {}
        for polygon in part['polygons']:
            material = self.assets.material(polygon['material'])
            shines = material['mode'] == ENVIRONMENT
            require(not shines or len(part['normals']) == len(part['vertices']), 'A shiny part without normals')
            color = [value/255 for value in rgb565(polygon['color'])] + [1.] if material['mode'] == FLAT else [1.]*4
            first = len(self.vertices)//9
            for index in polygon['indices']:
                u, v = part['uv'][index]
                self.vertices.extend((*part['vertices'][index], u/256, v/256, *color))
                self.normals.extend(part['normals'][index] if shines else (0., 0., 0.))
            group = groups.setdefault(polygon['material'], array('I'))
            for corner in range(1, len(polygon['indices'])-1):
                group.extend((first, first+corner, first+corner+1))
        for offset, triangles in groups.items():
            self.batches.append({**self.surface(self.assets.material(offset)), 'part_slot': slot, 'first_index': len(self.indices), 'index_count': len(triangles)})
            self.indices.extend(triangles)

    def surface(self, material):
        mode, blend = material['mode'], material['blend_mode']
        batch = {'mode': mode, 'alpha_test': mode in (1, 3), 'source_material_type': material['type'], 'texture': None}
        if mode == ENVIRONMENT:
            batch['texgen'] = 'original-reflection'     # its pictures come from the course
        elif mode != FLAT:
            batch['texture'] = self.assets.texture(material)
            blend = material['blend_mode']              # some pictures decide it
            frames = self.assets.animation_textures(material)
            if len(frames) > 1:
                batch['animation_textures'] = frames
        return {**batch, 'blend': blend != 'opaque', 'blend_mode': blend}

    def write(self, folder):
        for name in ('vertices', 'normals', 'indices'):
            write_array(folder / f'{name}.bin', getattr(self, name))
        about = {'batches': self.batches, 'textures': self.assets.textures, 'part_names': self.names, 'places': self.places,
                 'vertices': len(self.vertices)//9, 'indices': len(self.indices)}
        (folder / 'model.json').write_text(json.dumps(about, separators=(',', ':')) + '\n')
        return about


def export_car(game_root, car, night, output):
    archive = Path(game_root) / f'GFX/CARS1{int(night)}2.DAT'
    banks = [archive_entry(archive, f'AUTO{car+1}.{kind}')[0] for kind in ('3DX', 'MLB', 'HIC')]
    return Pieces(RawAssets(*banks, output, single_model=True)).write(Path(output))


def export_effects(game_root, track, output):
    """Dust, shadows and marks in the colors of a course."""
    archive, colors = Path(game_root) / f'GFX/MAP{track+1}2.DAT', dust_colors(game_root, track)
    pictures, palettes = (archive_entry(archive, f'MISC.{kind}')[0] for kind in ('MLB', 'HIC'))
    for name in EFFECTS:
        model, _ = archive_entry(archive, f'{name.upper()}.3DX')
        Pieces(RawAssets(model, pictures, palettes, Path(output) / name, single_model=True, special_colors=colors)).write(Path(output) / name)


def export_environment(game_root, track, night, output):
    """What the paint and the windows of the cars reflect on this course, one picture after the other."""
    archive = Path(game_root) / f'GFX/ENVP{track+1}{int(night)}2.DAT'
    pictures, palettes = (archive_entry(archive, f'ENV.{kind}')[0] for kind in ('MLB', 'HIC'))
    assets = RawAssets(b'\0'*8, pictures, palettes, output, single_model=True)
    frames = assets.animation_textures(assets.material(0))
    require(frames, 'A course without reflections')
    (Path(output) / 'model.json').write_text(json.dumps({'textures': assets.textures, 'frames': frames}, separators=(',', ':')) + '\n')


class Models:
    """The prepared models, each of them read once."""

    def __init__(self, root):
        self.root, self.known = Path(root), {}

    def folder(self, *place):
        return self.root.joinpath(*map(str, place))

    def get(self, *place):
        if place not in self.known:
            folder = self.folder(*place)
            about = self.known[place] = json.loads((folder / 'model.json').read_text())
            for name, kind in (('vertices', 'f'), ('normals', 'f'), ('indices', 'I')) if 'batches' in about else ():
                data = array(kind)
                data.frombytes((folder / f'{name}.bin').read_bytes())
                if sys.byteorder != 'little':
                    data.byteswap()
                about[name] = data
        return self.known[place]


class RaceScene:
    """The cars of one race with everything that moves around them."""

    def __init__(self, output):
        self.output = Path(output)
        self.vertices, self.normals, self.indices = array('f'), array('f'), array('I')
        self.batches, self.textures, self.cars, self.effects, self.taken = [], [], [], [], {}

    def pictures(self, folder, textures, name):
        """The first of these pictures in the list of the scene. Every folder joins it once."""
        if name not in self.taken:
            (self.output / name).symlink_to(folder.resolve(), target_is_directory=True)
            self.taken[name] = len(self.textures)
            self.textures.extend({**texture, **{key: f'{name}/{texture[key]}' for key in ('path', 'rgba_file') if key in texture}} for texture in textures)
        return self.taken[name]

    def add(self, identity, model, start, **more):
        """A copy of a model for one thing in the race. Returns the numbers of its surfaces."""
        first, base, numbers = len(self.vertices)//9, len(self.indices), []
        self.vertices.extend(model['vertices'])
        self.normals.extend(model['normals'])
        self.indices.extend([first+index for index in model['indices']])
        for batch in model['batches']:
            batch = {**batch, **more, 'instance_id': identity, 'first_index': base + batch['first_index']}
            if batch['texture'] is not None:
                batch['texture'] += start
            if 'animation_textures' in batch:
                batch['animation_textures'] = [start+frame for frame in batch['animation_textures']]
            numbers.append(len(self.batches))
            self.batches.append(batch)
        return numbers

    def add_car(self, driver, folder, model, surroundings, fields):
        """surroundings: the pictures of the environment in this scene; fields: where the parts of the car are."""
        start = self.pictures(folder, model['textures'], f"car-{len(self.cars)}")
        numbers = self.add(driver['id'], model, start)
        for number in numbers:
            if self.batches[number].get('texgen'):
                phase = fields['reflection_phase']*len(surroundings) >> 16
                self.batches[number].update(texture=surroundings[phase], reflection_textures=surroundings)
        self.cars.append({**{key: driver[key] for key in ('id', 'name', 'model', 'position', 'angles', 'rotation')}, **fields,
                          'part_names': model['part_names'], 'batch_indices': numbers})

    def add_effect(self, name, model, folder, poses):
        kind, start = EFFECTS[name], self.pictures(folder, model['textures'], name)
        for pose in poses:
            numbers = self.add(pose['id'], model, start, effect=kind)
            for number in numbers:
                del self.batches[number]['part_slot']       # it moves in one piece
            self.effects.append({**pose, 'name': name, 'effect': kind, 'batch_indices': numbers})

    def write(self, **more):
        require(self.cars and self.indices and max(self.indices) < len(self.vertices)//9, 'A race without cars')
        for name in ('vertices', 'normals', 'indices'):
            write_array(self.output / f'{name}.bin', getattr(self, name))
        count = len(self.vertices)//9
        scene = {'schema': 'screamer-scene/v1', 'title': 'Screamer Rally: cars', **more,
                 'vertices': {'file': 'vertices.bin', 'count': count, 'stride': 36, 'format': 'float32-le'},
                 'normals': {'file': 'normals.bin', 'count': count, 'stride': 12, 'format': 'float32-le', 'space': 'vertex-local'},
                 'indices': {'file': 'indices.bin', 'count': len(self.indices), 'format': 'uint32-le'},
                 'batches': self.batches, 'textures': self.textures, 'dynamic_instances': self.cars, 'effect_instances': self.effects}
        path = self.output / 'scene.json'
        path.write_text(json.dumps(scene, separators=(',', ':')) + '\n')
        return path


def scene_with(models, track, night, output):
    """A new scene and the pictures that its cars reflect."""
    output = Path(output)
    output.mkdir(parents=True)
    scene, around = RaceScene(output), ('environments', f'{track}-{int(night)}')
    environment = models.get(*around)
    start = scene.pictures(models.folder(*around), environment['textures'], 'environment')
    return scene, [start+frame for frame in environment['frames']]


def race_scene(models, track, night, drivers, effects, output):
    """Put the cars of a race together.

    drivers: id, name, model, car (0 to 4), position, angles, rotation and the raw pose of each;
    effects: pairs of a name and the poses of all things of this kind.
    """
    scene, surroundings = scene_with(models, track, night, output)
    for driver in drivers:
        place = ('cars', f"{driver['car']}-{int(night)}")
        model = models.get(*place)
        scene.add_car(driver, models.folder(*place), model, surroundings, pose_fields(driver['pose'], model['part_names']))
    for name, poses in effects:
        if name in EFFECTS:
            place = ('effects', track, name)
            scene.add_effect(name, models.get(*place), models.folder(*place), poses)
    return scene.write(course={'track': track, 'night': bool(night)})
