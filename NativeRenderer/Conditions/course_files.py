# SPDX-License-Identifier: GPL-3.0-only
"""A course of Screamer Rally, read from the files of the game.

Every course has an archive with its map (MMP), its models (UNR), their pictures
(MLB) and palettes (HIC). The map is a grid of cells with the things that stand
in them. This module puts it all together into one scene for the app, once and
for all: a race needs nothing of its course from the running game.

The layouts of map and models follow the notes of Rick Barber in
ScreamerRally-Recomp (GPL-3.0), docs/re/native/world.md and extract.md.
"""
from array import array
from collections import Counter
import json
import math
from pathlib import Path
import struct
import tempfile

import world_motion
from original_3dfx import RawAssets, archive_entry, require, rgb565, rotation, sha, transform, write_array

SCHEMA = 'screamer-scene/v1'
TITLE = 'Screamer Rally: course'
COURSES = 7
NOTHING = (0, 0xffffffff)
MOST_VERTICES = 3_000_000
OPAQUE, KEYED, FLAT, KEYED_LIGHT, ENVIRONMENT = 0, 1, 2, 3, 5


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


class Course:
    """Collects the triangles of a course by what they are made of."""

    def __init__(self, game_root, track, output):
        require(type(track) is int and 0 <= track < COURSES, 'Unknown course')
        self.track, self.output = track, Path(output)
        archive, name = Path(game_root) / f'GFX/MAP{track+1}2.DAT', f'MAP{track+1}'
        self.sources = {}
        self.map, models, pictures, palettes = (self.entry(archive, name + part) for part in ('H.MMP', 'H.UNR', '.MLB', '.HIC'))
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

    def write(self):
        for thing in map_objects(self.map):
            self.add(thing)
        require(self.batches, 'A course without anything in it')
        indices, batches = array('I'), []
        for key, batch in self.batches.items():
            batches.append({**batch, 'first_index': len(indices), 'index_count': len(self.indices[key])})
            indices.extend(self.indices[key])
        scene = {'schema': SCHEMA, 'title': TITLE, 'course': {'track': self.track}, 'cull_back_faces': True,
                 'vertices': {'file': 'vertices.bin', 'count': len(self.vertices)//9, 'stride': 36, 'format': 'float32-le'},
                 'indices': {'file': 'indices.bin', 'count': len(indices), 'format': 'uint32-le'},
                 'batches': batches, 'textures': self.assets.textures, 'bounds': {'min': self.low, 'max': self.high},
                 'statistics': {**self.counts, 'triangles': len(indices)//3}, 'sources': self.sources}
        write_array(self.output / 'vertices.bin', self.vertices)
        write_array(self.output / 'indices.bin', indices)
        (self.output / 'scene.json').write_text(json.dumps(scene, separators=(',', ':')) + '\n')
        return scene


def export_course(game_root, track, output):
    """Write one course into a new folder, or raise without leaving anything half done."""
    output = Path(output)
    require(not output.exists(), 'Refusing to overwrite a course')
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent, prefix='.course-') as folder:
        made = Path(folder) / 'course'
        made.mkdir()
        Course(game_root, track, made).write()
        made.rename(output)
    return output
