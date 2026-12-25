# SPDX-License-Identifier: GPL-3.0-only
"""The cars of Screamer Rally with their dust, shadows and tire marks, read from the files of the game.

Every model stands for itself: its corners, its surfaces with the part of the car
that they move with, and its pictures. The app loads all of them once. A race
only says which car is where.
"""
from array import array
import json
from pathlib import Path

from original_3dfx import RawAssets, archive_entry, require, rgb565, write_array

CARS = 5
FLAT, ENVIRONMENT = 2, 5
WHEEL_FACES = frozenset(('flx', 'frx', 'blx', 'brx'))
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
                self.places.append({'slot': slot, 'position': [float(v) for v in place], 'rotation': [float(v) for row in turn for v in row], 'wheel': part['name'] in WHEEL_FACES})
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
