# SPDX-License-Identifier: GPL-3.0-only
"""Append original moving-object meshes to the unshared race cache before publication."""
from array import array
import json
from pathlib import Path

from live_effects import LiveEffects, PART, effect_kind
from original_3dfx import require, sha, write_array


class EffectTextures:
    """Reuse the world's original record table, including otherwise unused FX art."""

    def __init__(self, capture, world, output, game):
        from extract_track import LINKS
        descriptor = json.loads((world / 'scene.json').read_text())
        require(descriptor['provenance']['ram_sha256'] == capture.sha256, 'Wrong effect texture cohort')
        self.opaque = {t['record']: t for t in descriptor['textures'] if t.get('variant') == 'opaque'}
        self.capture = capture
        self.world = world
        self.output = output / 'effects'
        (self.output / 'textures').mkdir(parents=True)
        self.options = {'records': LINKS['textures']} if game == 'screamer2' else {}
        self.cache = {}

    def resolve(self, record, mode, textures):
        from texture_decode import export_blended_variant, export_keyed_variant
        key = (record, mode in (1, 3), mode in (6, 7))
        if key in self.cache:
            return self.cache[key]
        require(record in self.opaque, 'Original effect texture is absent')
        source = self.opaque[record]
        if key[1]:
            texture = export_keyed_variant(self.capture, self.output, source, **self.options)
        elif key[2]:
            texture = export_blended_variant(self.capture, self.output, source, **self.options)
        else:
            require(source['path'] == f'textures/{record:04d}.png', 'Unexpected effect texture path')
            pixels = (self.world / source['path']).read_bytes()
            require(sha(pixels) == source['sha256'], 'Effect texture hash mismatch')
            (self.output / source['path']).write_bytes(pixels)
            texture = dict(source)
        for field in ('path', 'rgba_file'):
            if field in texture:
                texture[field] = 'effects/' + texture[field]
        self.cache[key] = len(textures)
        textures.append(texture)
        return self.cache[key]


def _material(material, bank, textures):
    mode = material['mode']
    require(mode in (0, 1, 2, 3, 4, 6, 7), 'Unexpected original effect material')
    frames = [bank.resolve(record, mode, textures) for record in material['texture_records']]
    require(mode == 2 or frames, 'Empty effect material')
    blend = 'opaque'
    if mode == 3:
        blend = 'source_color'
    elif mode in (6, 7):
        blend = 'modulate2x' if mode == 7 and textures[frames[0]]['grey_blend'] else 'alpha'
    result = {'mode': mode, 'texture': frames[0] if frames else None, 'alpha_test': mode in (1, 3),
              'blend': blend != 'opaque', 'blend_mode': blend, 'source_material_type': material['type']}
    if len(frames) > 1:
        result['animation_textures'] = frames
    return result


def _append_scene(path, extractor, effects, bank):
    """The descriptor and meshes are private to this worker until it exits."""
    from extract_track import color565
    capture = extractor.memory
    scene = json.loads(path.read_text())
    require(scene['provenance']['ram_sha256'] == capture.sha256, 'Wrong car/effect cohort')
    require('effect_instances' not in scene, 'Effects already appended')
    instances = scene['effect_instances'] = []
    batches, textures = scene['batches'], scene['textures']
    vertices, indices = array('f'), array('I')
    vertex_start = scene['vertices']['count']
    index_start = scene['indices']['count']
    for effect in effects.effects:
        model = extractor.model(effect.model)
        kind = effect_kind(effect.name)
        raw = capture.bytes(effect.address, 0x40 + (max(effect.slots) + 1) * PART.size)
        for slot, pose in zip(effect.slots, effect.poses(raw, 0)):
            offset = next(level[slot] for level in model['levels'] if level[slot])
            part = extractor.part(model, offset)
            groups = {}
            for poly in part['polygons']:
                material = extractor.material(model, poly['material'])
                color = color565(poly['color565']) if material['mode'] == 2 else [1.] * 4
                first = vertex_start + len(vertices) // 9
                require(first + len(poly['vertices']) <= 3000000, 'Effect geometry exceeds budget')
                for i in poly['vertices']:
                    vertices.extend(part['vertices'][i] + part['uv'][i] + color)
                group = groups.setdefault(poly['material'], [])
                for i in range(1, len(poly['vertices']) - 1):
                    group.extend((first, first + i, first + i + 1))
            if not groups:
                continue
            pose.update(name=effect.name, effect=kind, batch_indices=[])
            for key, values in groups.items():
                batch = _material(extractor.material(model, key), bank, textures)
                batch.update(instance_id=pose['id'], effect=kind, first_index=index_start + len(indices),
                             index_count=len(values))
                pose['batch_indices'].append(len(batches))
                batches.append(batch)
                indices.extend(values)
            instances.append(pose)

    extra = len(vertices) // 9
    for name, stride, values in (('vertices', 36, vertices), ('indices', 4, indices),
                                 ('normals', 12, array('f', [0.]) * (3 * extra))):
        if name not in scene:
            continue
        info = scene[name]
        filename = info['file']
        require(filename == name + '.bin', 'Unexpected effect mesh path')
        file = path.parent / filename
        original = file.read_bytes()
        require(len(original) == info['count'] * stride and sha(original) == scene['files_sha256'][filename],
                'Effect mesh hash or extent mismatch')
        # Keep the old descriptor valid until all files are complete.
        target = path.parent / 'effects' / filename
        combined = array(values.typecode)
        combined.frombytes(original)
        combined.extend(values)
        write_array(target, combined)
        info.update(file='effects/' + filename, count=target.stat().st_size // stride)
        scene['files_sha256'][info['file']] = sha(target.read_bytes())
    scene['statistics'].update(vertices=vertex_start + extra, triangles=(index_start + len(indices)) // 3,
                               textures=len(textures), effect_instances=len(instances))
    scene['provenance']['effects'] = 'Original model slots and texture records from the same race RAM snapshot'
    path.write_text(json.dumps(scene, indent=2) + '\n')


def append_effects(directory, variants, game):
    """Append effects once per distinct car bank, including reused Day/Fog paths."""
    from guest_memory import Snapshot
    from extract_track import TrackExtractor
    directory = Path(directory).resolve()
    capture = Snapshot.load(directory / 'ram.bin', directory / 'metadata.json')
    effects = LiveEffects(capture, game)
    if not effects.effects:
        return
    extractor = TrackExtractor(capture)
    extractor.read_models()
    paths = {directory / 'cars/scene.json'}
    for name in ('night', 'day', 'fog'):
        variant = variants.get(name) or {}
        if variant.get('available'):
            paths.add(Path(variant['cars_scene']).resolve())
    for path in sorted(paths):
        require(path.resolve().is_relative_to(directory) and path.name == 'scene.json',
                'Original effects must stay inside the session')
        bank = EffectTextures(capture, directory / 'world', path.parent, game)
        _append_scene(path, extractor, effects, bank)
