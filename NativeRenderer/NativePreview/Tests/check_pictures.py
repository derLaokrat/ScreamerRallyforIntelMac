#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Draw every page of the menus and every kind of race with the real renderer, on an authored course.

The strict build stops when a Metal encoder receives nil, which would crash AMD's
driver. --app draws with a finished app instead. Needs a Mac with a Metal device,
and a login session for the last part, a race in a window.
"""
import argparse
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys

import authored

TESTS = Path(__file__).resolve().parent
NATIVE = TESTS.parents[1]
FRAMEWORKS = [word for name in ('AppKit', 'AVFAudio', 'CoreText', 'Metal', 'MetalKit', 'QuartzCore') for word in ('-framework', name)]
RACES = {1: ('race-day', 'race-night', 'race-fog', 'mirror-day', 'cockpit-night', 'split-day', 'split-night+pause', 'mirror-day+pause', 'race-day+finish', 'race-day+result'),
         2: ('race-day', 'cockpit-day'), 6: ('race-day',)}


def build(output):
    """The strict renderer next to what the app has in its resources."""
    output.mkdir(parents=True)
    binary = output / 'Screamer Rally'
    compiler = ['xcrun', 'clang++', '-std=c++20', '-arch', platform.machine(), '-mmacosx-version-min=12.0', '-O2', '-ffp-contract=off', '-g', '-Wall', '-Wextra', '-Werror',
                '-I', str(TESTS.parent / 'Sources'), '-I', str(NATIVE / 'Rally')]
    parts = []
    for source in sorted((NATIVE / 'Rally').glob('*.cpp')):
        parts.append(output / f'{source.stem}.o')
        subprocess.run([*compiler, '-c', str(source), '-o', str(parts[-1])], check=True)
    subprocess.run([*compiler, '-fobjc-arc', f'-DPREVIEW_SOURCE_FILE="{TESTS.parent / "Sources/NativePreview.mm"}"', str(TESTS / 'StrictMetal.mm'), *map(str, parts),
                    '-o', str(binary), *FRAMEWORKS], check=True)
    shutil.copytree(NATIVE / 'Rally/Sounds', output / 'Sounds')
    shutil.copyfile(TESTS.parent / 'Sources/World.metal', output / 'World.metal')
    shutil.copytree(NATIVE / 'RallyArtwork/Art', output / 'RallyArt')
    shutil.copytree(TESTS.parent / 'Fonts', output / 'Fonts')
    return binary


def problems(code, log, report, race):
    """What went wrong, as words."""
    if code:
        yield 'nothing drawn' if code == 2 else f'exit code {code}'
    if 'STRICT: nil' in log:
        yield 'a nil argument'
    if 'Not understood' in log or report.get('game', {}).get('not_understood'):
        yield 'a state that was not understood'
    if 'Not loaded' in log or report.get('library', {}).get('problem'):
        yield 'something in the library was not loaded'
    if report.get('card_ms', {}).get('errors'):
        yield 'an error of the card: ' + report['card_ms']['last_error']
    if race and not report.get('race_pictures', {}).get('all'):
        yield 'the race never came'


def still(binary, library, output, track, name, size, validate, *options):
    folder = output / f'{track}-{name}'.replace('+', '-with-')
    folder.mkdir(parents=True)
    authored.write(folder / 'state.json', authored.moment(library, track, name))
    picture, report = folder / 'picture.png', folder / 'report.json'
    environment = dict(os.environ, **({'MTL_DEBUG_LAYER': '1', 'MTL_DEBUG_LAYER_WARNING_MODE': 'nslog'} if validate else {}))
    done = subprocess.run([str(binary), '--live', str(folder / 'state.json'), '--offscreen', str(picture), '--report', str(report), '--width', str(size[0]), '--height', str(size[1]),
                           '--frames', '3', '--language', 'de', *options], capture_output=True, text=True, timeout=180, env=environment)
    figures = json.loads(report.read_text()) if report.is_file() else {}
    # Nothing is drawn into the window of a race here, so its own count stays empty.
    found = list(problems(done.returncode, done.stderr, figures, False))
    if '-' in name and figures.get('showing') != 'race':
        found.append('no race')
    if found:
        print(done.stderr[-4000:])
    return found, figures


def played(binary, library, output, name, keys, seconds, *options):
    """The game itself, with keys that press themselves: from a name to a race."""
    folder = output / f'play-{name}'
    folder.mkdir(parents=True)
    picture, report = folder / 'picture.png', folder / 'report.json'
    done = subprocess.run([str(binary), '--play', str(library), '--keys', keys, '--offscreen', str(picture), '--report', str(report), '--width', '1280', '--height', '720',
                           '--frames', str(int(60 * seconds)), '--language', 'de', *options], capture_output=True, text=True, timeout=600, env=dict(os.environ, SCREAMER_SUPPORT_DIRECTORY=str(folder / 'player')))
    figures = json.loads(report.read_text()) if report.is_file() else {}
    found = list(problems(done.returncode, done.stderr, figures, False))
    if figures.get('showing') != ('race' if '+' in keys else 'page'):
        found.append(f'{figures.get("showing")} instead of what was asked for')
    if found:
        print(done.stderr[-4000:])
    return found


def window(binary, library, output, seconds):
    folder = output / 'window'
    folder.mkdir(parents=True)
    game = subprocess.Popen([sys.executable, str(TESTS / 'authored.py'), '--library', str(library), '--track', '1', '--play', str(folder), '--seconds', str(seconds + 30)])
    try:
        while not (folder / 'state.json').is_file():
            if game.poll() is not None:
                raise SystemExit('The authored race ended early')
        done = subprocess.run([str(binary), '--live', str(folder / 'state.json'), '--report', str(folder / 'report.json'), '--duration', str(seconds), '--language', 'de'],
                              capture_output=True, text=True, timeout=seconds + 90, env=dict(os.environ, STRICT_SHOTS=str(folder)))
    finally:
        game.terminate()
        game.wait()
    figures = json.loads((folder / 'report.json').read_text()) if (folder / 'report.json').is_file() else {}
    painted = json.loads((folder / 'painted.json').read_text()) if (folder / 'painted.json').is_file() else {}
    print('painted after', painted, 'pictures', figures.get('pictures'), 'race', figures.get('race_pictures'), 'card', figures.get('card_ms'), 'course', figures.get('course'), flush=True)
    found = list(problems(done.returncode, done.stderr, figures, True))
    if not painted:
        found.append('the bridge never heard that a race is on the screen')
    if found:
        print(done.stderr[-6000:])
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True, help='A new folder for pictures and reports')
    parser.add_argument('--app', type=Path, help='Draw with this app instead of a strict build')
    parser.add_argument('--quick', action='store_true', help='Only a few pictures')
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True)
    binary = args.app.resolve() / 'Contents/MacOS/Screamer Rally' if args.app else build(output / 'strict')
    library = authored.library(output / 'library', RACES)
    failures = []
    wanted = [(1, name, (1280, 720)) for name in ('start', *authored.pages(1)) if name not in ('pause', 'finish', 'result')]
    wanted += [(track, name, (1280, 720)) for track, names in RACES.items() for name in names] + [(1, 'race-day', (3840, 2160))]
    if args.quick:
        wanted = [item for item in wanted if item[1] in ('main', 'cars', 'tracks', 'race-day', 'split-day', 'mirror-day+pause')]
    for number, (track, name, size) in enumerate(wanted):
        found, figures = still(binary, library, output / ('large' if size[0] > 2000 else 'stills'), track, name, size, not args.app and number % 4 == 0)
        course = figures.get('course') or {}
        print(f'== {track} {name} {size[0]}: {", ".join(found) or "good"}', figures.get('showing'), 'card ms', round((figures.get('card_ms') or {}).get('mean', 0), 1),
              'load ms', round(course.get('load_ms', 0)), 'draws', (figures.get('view') or {}).get('draws'), flush=True)
        failures += [f'{name}: {problem}' for problem in found]
    # A name, a race against the clock on the first course, and what comes in between.
    start = 'a b c enter ' + 'enter ' * 5
    for name, keys, seconds in (('main', 'a b c enter', 4), ('garage', 'a b c enter enter enter', 5), ('race', start + '. . +up', 14), ('mirror', start + 'm . +up', 12),
                                ('bonnet', start + 'f2 . +up', 13), ('pause', start + '. . +up ' + '. ' * 30 + 'escape', 20)):
        found = played(binary, library, output, name, keys, seconds)
        print(f'== play {name}: {", ".join(found) or "good"}', flush=True)
        failures += [f'play {name}: {problem}' for problem in found]
    failures += [f'window: {problem}' for problem in window(binary, library, output, 20 if args.quick else 54)]
    print('FAILED ' + '; '.join(failures) if failures else 'All pictures are there')
    return bool(failures)


if __name__ == '__main__':
    raise SystemExit(main())
