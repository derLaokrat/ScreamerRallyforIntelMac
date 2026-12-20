#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compile a private Rally pack from owned archives and a local artwork kit."""
import argparse
import json
import math
from pathlib import Path
import re
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / 'Conditions'))
from original_3dfx import RawAssets, archive_entry

MODELS = (1, 2, 3, 4, 5)
FORMAT = 'rally-cars-rgba8-8x-v1'
MODES = {'normal', 'wheel', 'spin', 'glass', 'hatch', 'damage', 'lit', 'trim', 'frontStrip', 'redStrip'}


def index_edges(edges, part, polygon, frames):
    """Orient both sets of UVs along the same physical edge, even on mirrored panels."""
    indices = polygon['indices']
    for a, b in zip(indices, indices[1:] + indices[:1]):
        xyz = part['vertices']
        if xyz[a] == xyz[b]:
            continue
        if xyz[a] > xyz[b]:
            a, b = b, a
        u, v = part['uv'][a], part['uv'][b]
        if u != v and all(0 <= x <= 256 for x in (*u, *v)):
            edges.setdefault((xyz[a], xyz[b]), set()).add((frames, u, v))


def match_edges(edges):
    for sides in edges.values():
        if len(sides) != 2:
            continue
        a, b = sorted(sides)
        if a[0] != b[0]:
            yield a, b


def seam_plan(pairs, jobs):
    """Use each intact edge as the guide for every related animation frame."""
    result = {}
    for a, b in sorted(pairs):
        for (frames, u, v), (adjacent, s, t) in ((a, b), (b, a)):
            for key in frames:
                ref = jobs[key]['reference']
                other = jobs[adjacent[0]]['reference']
                if ref == other:
                    continue
                result.setdefault(key, set()).add((other, *u, *v, *s, *t))
    return {key: sorted(rows) for key, rows in result.items()}


def scan(root, scratch):
    """Use the same frame order independent identifiers as the live exporter."""
    result, pairs = {}, set()

    def collect(bank, dest, category):
        for frame, t in enumerate(bank.textures):
            if t['source_material_type'] == 288:  # Additive night geometry
                continue
            file = dest / t.get('rgba_file', t['path'])
            result[t['sha256']] = [str(file), t['width'], t['height'],
                                   'environment' if category == 'sky' and frame else category]

    for night in (0, 1):
        for car in MODELS:
            dest = scratch / f'bank-{night}/auto{car}'
            archive = root / 'GFX' / f'CARS1{night}2.DAT'
            bank = RawAssets(*(archive_entry(archive, f'AUTO{car}.{ext}')[0]
                               for ext in ('3DX', 'MLB', 'HIC')), dest, single_model=True)
            model = bank.model()
            seen, edges = {}, {}
            for slot in range(model['parts']):
                offset = next((level[slot] for level in model['levels'] if level[slot]), None)
                if offset is None:
                    continue
                part = bank.part(model, offset)
                for poly in part['polygons']:
                    source = poly['material']
                    if source not in seen:
                        material = bank.material(source)
                        frames = []
                        if material['mode'] not in (2, 5):
                            frames = bank.animation_textures(material)
                        seen[source] = tuple(dict.fromkeys(bank.textures[i]['sha256'] for i in frames
                                                         if bank.textures[i]['source_material_type'] != 288))
                    if seen[source] and part['name'] in ('MV_mauto', 'fauto', 'rauto'):
                        index_edges(edges, part, poly, seen[source])
            pairs.update(match_edges(edges))
            collect(bank, dest, car)
        for track in range(1, 8):
            dest = scratch / f'env-{track}-{night}'
            archive = root / 'GFX' / f'ENVP{track}{night}2.DAT'
            bank = RawAssets(b'', *(archive_entry(archive, f'ENV.{ext}')[0]
                                    for ext in ('MLB', 'HIC')), dest, single_model=True)
            bank.animation_textures(bank.material(0))
            collect(bank, dest, 'sky' if not night and 2 <= track <= 6 else 'environment')
    return result, pairs


def plan(kit, sources):
    # The local recipe describes atlas coordinates, never arbitrary filesystem paths.
    layout = json.loads((kit / 'layout.json').read_text())
    if not isinstance(layout, dict):
        raise ValueError('Invalid artwork layout')
    jobs = {}
    for key, (file, w, h, category) in sources.items():
        if category in ('environment', 'sky'):
            # Each track can also switch to tunnel or floodlight reflections.
            jobs[key] = dict(art='cloud-detail', rect=[0, 0, 1, 1], mode='environment',
                             flip=False, reference=key, variant=int(category == 'sky'))
            continue
        entry = layout.get(key)
        if not isinstance(entry, dict) or not isinstance(entry.get('mode'), str) or entry['mode'] not in MODES:
            raise ValueError('Missing or invalid car recipe for ' + key)
        ref, name = entry.get('reference'), entry.get('art')
        if not isinstance(ref, str) or ref not in sources or sources[ref][1:3] != [w, h]:
            raise ValueError('Invalid reference material')
        if not isinstance(name, str) or not re.fullmatch(r'[A-Za-z0-9_-]{0,64}', name):
            raise ValueError('Invalid artwork name')
        rect = entry.get('rect')
        if (not isinstance(rect, list) or len(rect) != 4
                or not all(type(v) in (float, int) and math.isfinite(v) and 0 <= v <= 1 for v in rect)
                or rect[0] >= rect[2] or rect[1] >= rect[3] or type(entry.get('flip')) is not bool):
            raise ValueError('Invalid atlas coordinates')
        mode = entry['mode']
        if file.endswith('.rgba') and mode == 'trim':
            mode = 'glass'
        jobs[key] = dict(art=name, reference=ref, mode=mode, rect=rect, flip=entry['flip'],
                         variant=category)
    for name in {v['art'] for v in jobs.values()} | {'impact'}:
        if name:
            image = kit / 'Art' / (name + '.png')
            if not image.is_file() or not image.resolve().is_relative_to(kit):
                raise ValueError('Missing local artwork ' + name)
    return jobs


def compile_pack(root, kit, output):
    root, kit = Path(root).resolve(strict=True), Path(kit).resolve(strict=True)
    output = Path(output).absolute()
    if output.exists() or output.is_symlink() or output.resolve().is_relative_to(root):
        raise ValueError('Use a fresh output outside the original game')
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        work = Path(tmp)
        sources, pairs = scan(root, work)
        jobs = plan(kit, sources)
        for name, obj in [('inputs', sources), ('jobs', jobs), ('edges', seam_plan(pairs, jobs))]:
            (work / (name + '.json')).write_text(json.dumps(obj))
        subprocess.run(['xcrun', 'clang++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
                        '-fobjc-arc', '-framework', 'Foundation', '-framework', 'MetalKit',
                        '-framework', 'Metal', HERE / 'Pack.mm', '-o', work / 'bake'], check=True)
        target = work / 'RallyCarsHD'
        target.mkdir()
        subprocess.run([work / 'bake', work / 'inputs.json', kit, target, work / 'jobs.json',
                        HERE / 'Pack.metal', work / 'edges.json'], check=True)
        for key, (_, w, h, _) in sources.items():
            if (target / (key + '.rgba')).stat().st_size != w * h * 8 * 8 * 4:
                raise ValueError('Unexpected texture length')
        manifest = {'format': FORMAT, 'count': len(jobs)}
        (target / 'manifest.json').write_text(json.dumps(manifest))
        target.rename(output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('game-root', 'artwork', 'output'):
        parser.add_argument('--' + arg, type=Path, required=True)
    args = parser.parse_args()
    compile_pack(args.game_root, args.artwork, args.output)
