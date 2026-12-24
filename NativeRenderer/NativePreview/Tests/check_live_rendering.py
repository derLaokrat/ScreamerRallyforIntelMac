#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run the real renderer in a window through an authored race, without game data.

Every case plays menu, race, rear-view mirror, cockpit and pause from
live_fixture.py, and one goes through a page of every kind that the app draws
itself. The strict build aborts when a Metal encoder receives nil,
which crashes AMD's driver. Needs a Mac with a Metal device and a login
session. --app tests a finished app's own renderer the same way.
"""
import argparse
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys

TESTS = Path(__file__).resolve().parent
NATIVE = TESTS.parents[1]
sys.path.insert(0, str(NATIVE / 'Tools/Packaging'))

# name: (track, script, seconds, options)
CASES = {
    'plain': (2, 'whole', 24, []),
    'hd-day': (2, 'whole', 24, ['--hd-tracks']),
    'hd-night': (0, 'race', 15, ['--hd-tracks', '--conditions', 'night']),
    'hd-fog': (6, 'race', 15, ['--hd-tracks', '--conditions', 'fog']),
    'hd-split': (5, 'split', 15, ['--hd-tracks']),
    'hd-duel': (5, 'duel', 24, ['--hd-tracks', '--language', 'de']),
    'hd-scaled': (1, 'race', 15, ['--hd-tracks', '--scene-scale', '.7']),
    'night': (1, 'race', 15, ['--conditions', 'night']),
    'hd-4k': (3, 'race', 15, ['--hd-tracks', '--render-4k']),
    'hd-large': (4, 'race', 25, ['--hd-tracks']),
    'menus': (3, 'menus', 62, ['--hd-tracks', '--language', 'de']),
    'original-aspect': (4, 'race', 15, ['--hd-tracks', '--original-aspect', '--standard-distance']),
}


def build(output):
    """The strict renderer next to the resources that the app bundles."""
    from build_public import bootstrap_scene
    output.mkdir(parents=True)
    source = TESTS.parent / 'Sources/NativePreview.mm'
    binary = output / 'RallyMetalPreview'
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-arch', platform.machine(), '-mmacosx-version-min=12.0',
                    '-fobjc-arc', '-O2', '-g', f'-DPREVIEW_SOURCE_FILE="{source}"', TESTS / 'StrictMetal.mm', '-o', binary,
                    '-framework', 'AppKit', '-framework', 'CoreText', '-framework', 'Metal', '-framework', 'MetalKit', '-framework', 'QuartzCore'], check=True)
    shutil.copyfile(TESTS.parent / 'Sources/World.metal', output / 'World.metal')
    shutil.copytree(NATIVE / 'RallyArtwork/Art', output / 'RallyTracksHD')
    shutil.copytree(TESTS.parent / 'Fonts', output / 'Fonts')
    bootstrap_scene(output / 'Scene')
    return binary


NEVER_DRAWN = 'race never drawn natively'


def run(binary, name, output, validate, again=False):
    track, script, seconds, options = CASES[name]
    folder = output / (f'{name}-again' if again else name)
    folder.mkdir(parents=True)
    large = ['--large'] if name.endswith('-large') else []
    fixture = [sys.executable, TESTS / 'live_fixture.py', '--assets', output / f'assets-{track}{"-large" if large else ""}',
               '--session', folder, '--seconds', seconds + 30, '--track', track, '--script', script, *large]
    environment = {**os.environ, 'STRICT_SHOTS': str(folder)}
    if validate:
        environment.update(MTL_DEBUG_LAYER='1', MTL_DEBUG_LAYER_WARNING_MODE='nslog')
    with (folder / 'renderer.log').open('wb') as log:
        session = subprocess.Popen(list(map(str, fixture)))
        try:
            result = subprocess.run(list(map(str, [
                binary, '--live', folder / 'state.json', '--input', folder / 'input.json',
                '--report', folder / 'report.json', '--duration', seconds, *options])),
                env=environment, stdout=log, stderr=subprocess.STDOUT, timeout=seconds + 60)
        finally:
            session.terminate()
            session.wait()
    report = json.loads((folder / 'report.json').read_text()) if (folder / 'report.json').exists() else {}
    return result.returncode, report, (folder / 'renderer.log').read_text(errors='replace')


def check(binary, name, output, validate, again=False):
    """What went wrong, or None."""
    code, report, log = run(binary, name, output, validate, again)
    keys = ('presentation_mode', 'native_split_active', 'native_world_frames', 'original_fallback_frames', 'gpu_errors',
            'last_gpu_error', 'presented_fps', 'gpu_p95_ms', 'live_parse_errors', 'last_live_parse_error', 'hd_terrain_batches', 'hd_scenery_textures',
            'hd_grains', 'hd_ground_map', 'hd_scene_load_ms',
            'hd_sky_active', 'display_scheduler', 'render_width', 'render_height', 'menu_pages', 'scene_scale', 'playback', 'race_pictures', 'original_unseen')
    print(f'== {name}: exit {code}', {k: report[k] for k in keys if k in report}, flush=True)
    problem = ('exit code' if code else 'nil argument' if 'STRICT: nil' in log else
               'GPU error' if report.get('gpu_errors') else 'unreadable state' if report.get('live_parse_errors') else
               NEVER_DRAWN if not report.get('native_world_frames') else
               'menus never drawn' if name == 'menus' and not report['menu_pages']['parts_drawn'] else
               'wrong view' if report['presentation_mode'].startswith('native')
               and report['native_split_active'] != (CASES[name][1] in ('split', 'duel')) else
               'the original is still wanted' if name == 'hd-duel' and not report['original_unseen'] else None)
    if problem:
        print(log[-6000:])
    return problem


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True, help='Fresh folder for logs, reports and pictures')
    parser.add_argument('--app', type=Path, help='Test this app instead of a strict build of the source')
    parser.add_argument('--case', action='append', choices=CASES, help='Default: all')
    parser.add_argument('--validate', action='store_true', help="Turn on Metal's API validation")
    args = parser.parse_args()
    output = args.output.resolve()
    binary = args.app.resolve() / 'Contents/MacOS/RallyMetalPreview' if args.app else build(output / 'strict')
    failures = []
    for name in args.case or CASES:
        problem = check(binary, name, output, args.validate)
        if problem == NEVER_DRAWN:
            # A shared machine can be too slow to publish the positions in
            # time for a while. That says nothing about the renderer.
            print(f'== {name}: once more')
            problem = check(binary, name, output, args.validate, again=True)
        if problem:
            failures.append(f'{name}: {problem}')
    print('FAILED ' + '; '.join(failures) if failures else 'All cases passed')
    return bool(failures)


if __name__ == '__main__':
    raise SystemExit(main())
