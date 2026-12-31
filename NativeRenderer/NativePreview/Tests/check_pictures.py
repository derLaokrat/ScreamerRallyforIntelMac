#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Let the app play itself on an authored course: every page of the menus and every kind of race.

Keys press themselves, the computer drives, and a picture shows where it ends. The
strict build stops when a Metal encoder receives nil, which would crash AMD's driver.
--app plays with a finished app instead. Needs a Mac with a Metal device, and a login
session for the last part, a race in a window.
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

import authored

TESTS = Path(__file__).resolve().parent
sys.path.insert(0, str(TESTS.parents[1] / 'Tools/Packaging'))
from compile_app import NATIVE, SOURCES, compile_app

# From the main menu to the start of a race, by way of the pages in between.
CLOCK, ARCADE = 'enter ' * 5, 'left left ' + 'enter ' * 4
LEAGUE, TWO = 'left ' + 'enter ' * 6, 'right ' + 'enter ' * 7
AUTO, GO = 'autopilot ', '. ' * 24
# What is pressed, the page that has to be there at the end (or None), whether there is a race, and further options.
CASES = {
    'main': ('', 'main', False), 'settings': ('right right enter', 'settings', False), 'scores': ('right right enter ' + 'down ' * 9 + 'enter', 'scores', False), 'volume': ('right right enter ' + 'down ' * 5 + 'left left left', 'settings', False),
    'leave': ('escape', 'main', False), 'trial': ('enter', 'trial', False), 'trial-sweden': ('enter ' + 'right ' * 4, 'trial', False), 'laps': ('enter enter right', 'laps', False), 'laps-rain': ('enter enter up right right right . .', 'laps', False), 'car': ('enter enter enter right', 'garage', False),
    'setups': ('enter ' * 4 + 'down', 'garage', False), 'start': ('enter ' * 4 + 'down enter right', 'garage', False), 'tuning': ('enter ' * 4 + 'down enter right enter', 'tuning', False),
    'leagues': ('left enter down down', 'leagues', False), 'league-laps': ('left enter enter', 'laps', False), 'league-race': ('left enter enter enter', 'league_race', False), 'league-go-on': ('left enter enter enter escape enter', 'leagues', False),
    'name-2': ('right enter enter', 'name', False), 'car-2': ('right ' + 'enter ' * 5 + 'down', 'garage', False),
    'race': (AUTO + CLOCK + GO, None, True), 'race-large': (AUTO + CLOCK + GO, None, True, '--width', '3840', '--height', '2160'),
    'night': (AUTO + 'night ' + CLOCK + GO, None, True), 'fog': (AUTO + 'fog ' + CLOCK + GO, None, True), 'rain': (AUTO + 'rain ' + CLOCK + GO, None, True),
    'bonnet': (AUTO + CLOCK + 'f2 ' + GO, None, True), 'cockpit-night': (AUTO + 'night ' + CLOCK + 'f1 ' + GO, None, True),
    'mirror': (AUTO + ARCADE + 'm f3 ' + GO, None, True), 'beside': (AUTO + ARCADE + 'f9 ' + GO, None, True), 'free': (AUTO + 'enter enter right right right enter enter enter ' + GO * 2, None, True),
    'sweden': (AUTO + 'enter ' + 'right ' * 4 + 'enter ' * 4 + GO, None, True), 'wales': (AUTO + 'enter ' + 'right ' * 5 + 'enter ' * 4 + GO, None, True), 'guest': (AUTO + 'enter ' + 'right ' * 7 + 'enter ' * 4 + GO, None, True), 'trial-guest': ('enter ' + 'right ' * 7, 'trial', False), 'stadium-night': (AUTO + 'night enter ' + 'right ' * 6 + 'enter ' * 4 + GO, None, True),
    'arcade': (AUTO + ARCADE + GO, None, True), 'pause': (AUTO + ARCADE + 'm ' + GO + 'escape', 'pause', True), 'keys': (CLOCK + '. . +up . . +left . -left . . .', None, True),
    # The pause offers other weather: from day to night, from there to fog, and to rain.
    'weather-night': (AUTO + CLOCK + GO + 'escape down down right . . . .', 'pause', True), 'weather-fog': (AUTO + CLOCK + GO + 'escape down down right right . . . .', 'pause', True), 'weather-rain': (AUTO + CLOCK + GO + 'escape down down right right right . . . .', 'pause', True),
    'pause-volume': (AUTO + CLOCK + GO + 'escape down down down left left left left down . . . .', 'pause', True),
    # A click on a card, two on a course, one on the distance and one on the car that is there already.
    'mouse': (AUTO + '@.135,.55 . @.21,.844 . @.21,.844 . @.2,.844 . @.145,.844 ' + GO, None, True),
    'finish': (AUTO + ARCADE + '?finish', 'finish', True), 'result': (AUTO + ARCADE + '?result', 'result', True), 'replay': (AUTO + ARCADE + '?result right enter ' + GO, None, True),
    'replay-behind': (AUTO + ARCADE + '?result right enter f4 ' + GO, None, True),
    'league': (AUTO + LEAGUE + GO, None, True), 'league-pause': (AUTO + LEAGUE + GO + 'escape', 'pause', True), 'league-result': (AUTO + LEAGUE + '?result', 'result', True),
    'standings': (AUTO + LEAGUE + '?result enter', 'league_report', False),
    'league-end': (AUTO + LEAGUE + '?result enter enter enter enter enter ' * 3 + '?result enter enter', 'league_report', False),
    'two': (AUTO + TWO + GO, None, True), 'two-night': (AUTO + 'night ' + TWO + 'f1 ' + GO, None, True), 'two-pause': (AUTO + TWO + GO + 'escape', 'pause', True),
    'two-result': (AUTO + TWO + '?result', 'result', True),
}
QUICK = ('main', 'car', 'trial', 'race', 'rain', 'arcade', 'pause', 'two', 'mouse')


def build(output):
    """The strict renderer next to what the app has in its resources."""
    output.mkdir(parents=True)
    binary = output / 'Screamer Rally'
    compile_app(binary, TESTS / 'StrictMetal.mm', more=('-g', f'-DPREVIEW_SOURCE_FILE="{SOURCES / "NativePreview.mm"}"'))
    shutil.copytree(NATIVE / 'Rally/Sounds', output / 'Sounds')
    shutil.copyfile(SOURCES / 'World.metal', output / 'World.metal')
    shutil.copytree(NATIVE / 'RallyArtwork/Art', output / 'RallyArt')
    shutil.copytree(TESTS.parent / 'Fonts', output / 'Fonts')
    return binary


def pack(binary, library):
    """What a private pack can bring, beside the strict renderer: other letters, and pictures painted anew for one course alone."""
    letters, pictures = binary.parent / 'RallyLetters', binary.parent / 'RallyWorldHD'
    letters.mkdir()
    pictures.mkdir()
    for weight, name in ((600, 'STIXGeneral'), (700, 'STIXGeneralBol')):
        shutil.copyfile(f'/System/Library/Fonts/Supplemental/{name}.otf', letters / f'{weight}.otf')
    wanted = [t for t in json.loads((library / 'course-0/scene.json').read_text())['textures'] if min(t['width'], t['height']) >= 16]
    for texture in wanted:
        size, name = (8 * texture['width'], 8 * texture['height']), f'0-{texture["picture_sha256"]}'
        authored.png(pictures / 'colors.png', *size, lambda x, y: (*((250, 240, 90) if (x // 24 + y // 24) % 2 else (40, 60, 190)), 255))
        authored.png(pictures / f'{name}.mask.png', *size, lambda x, y: (*[255 * (max(abs(2 * x / size[0] - 1), abs(2 * y / size[1] - 1)) > .2)] * 3, 255))
        subprocess.run(['sips', '-s', 'format', 'jpeg', str(pictures / 'colors.png'), '--out', str(pictures / f'{name}.jpg')], check=True, capture_output=True)
    (pictures / 'colors.png').unlink()


def problems(code, log, report):
    """What went wrong, as words."""
    if code:
        yield 'nothing drawn' if code == 2 else f'exit code {code}'
    if 'STRICT: nil' in log:
        yield 'a nil argument'
    if report.get('library', {}).get('problem'):
        yield 'something in the library was not loaded'
    if report.get('card_ms', {}).get('errors'):
        yield 'an error of the card: ' + report['card_ms']['last_error']


def play(binary, library, folder, keys, *options, player=True, validate=False, **environment):
    """The app with keys that press themselves. Returns its complaints and its figures."""
    folder.mkdir(parents=True)
    if player:
        shutil.copytree(library.parent / 'player', folder / 'player')
    report = folder / 'report.json'
    environment = dict(os.environ, SCREAMER_SUPPORT_DIRECTORY=str(folder / 'player'), **environment, **({'MTL_DEBUG_LAYER': '1', 'MTL_DEBUG_LAYER_WARNING_MODE': 'nslog'} if validate else {}))
    done = subprocess.run([str(binary), '--play', str(library), '--keys', keys, '--report', str(report), '--language', 'de', *options], capture_output=True, text=True, timeout=600, env=environment)
    figures = json.loads(report.read_text()) if report.is_file() else {}
    found = list(problems(done.returncode, done.stderr, figures))
    if found:
        print(done.stderr[-4000:])
    return found, figures


def picture(binary, library, output, name, validate):
    keys, page, race, *options = CASES[name]
    size = () if '--width' in options else ('--width', '1280', '--height', '720')
    folder = output / name
    found, figures = play(binary, library, folder, keys, '--offscreen', str(folder / 'picture.png'), *size, '--rate', '10', '--frames', '12', *options, validate=validate)
    game = figures.get('game', {})
    if game.get('page', '') != (page or ''):
        found.append(f'the page {game.get("page")!r} instead of {page!r}')
    if (figures.get('showing') == 'race') != race:
        found.append(f'it shows {figures.get("showing")}')
    if 'guest' in name and (figures.get('view') or {}).get('plants', 0) < 20:
        found.append('the plants of the guest are missing')
    return found, figures


def window(binary, library, output, seconds):
    """A race on the screen, with the clock of the display."""
    found, figures = play(binary, library, output / 'window', AUTO + ARCADE + GO + 'f3 ' + GO, '--duration', str(seconds), STRICT_SHOTS=str(output / 'window'))
    print('painted', figures.get('race_painted'), 'pictures', figures.get('pictures'), 'race', figures.get('race_pictures'), 'card', figures.get('card_ms'), 'course', figures.get('course'), flush=True)
    if not figures.get('race_pictures', {}).get('all'):
        found.append('the race never came')
    if not figures.get('race_painted'):
        found.append('the game never heard that its race is on the screen')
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
    library = authored.library(output / 'made/library')
    authored.saved(output / 'made/player/GameData/Game/SR/CONFIG/CHOICE.DAT')
    failures = []
    for number, name in enumerate(QUICK if args.quick else CASES):
        found, figures = picture(binary, library, output / 'pictures', name, not args.app and number % 4 == 0)
        course = figures.get('course') or {}
        print(f'== {name}: {", ".join(found) or "good"}', figures.get('showing'), 'card ms', round((figures.get('card_ms') or {}).get('mean', 0), 1),
              'load ms', round(course.get('load_ms', 0)), 'draws', (figures.get('view') or {}).get('draws'), flush=True)
        failures += [f'{name}: {problem}' for problem in found]
    # Somebody new is asked for a name first.
    found, figures = play(binary, library, output / 'pictures/name', 'b e', '--offscreen', str(output / 'pictures/name/picture.png'), '--width', '1280', '--height', '720', '--frames', '12', player=False)
    if figures.get('game', {}).get('page') != 'name':
        found.append('nobody asked for a name')
    failures += [f'name: {problem}' for problem in found]
    failures += [f'window: {problem}' for problem in window(binary, library, output, 25 if args.quick else 50)]
    if not args.app:
        pack(binary, library)
        for name in ('main', 'wales'):
            found, figures = picture(binary, library, output / 'packed', name, True)
            if figures.get('letters') != 700 or name == 'wales' and not figures.get('course', {}).get('enlarged'):
                found.append('the pack was not used')
            print(f'== {name} with a pack: {", ".join(found) or "good"}', figures.get('letters'), (figures.get('course') or {}).get('enlarged'), flush=True)
            failures += [f'{name} with a pack: {problem}' for problem in found]
    print('FAILED ' + '; '.join(failures) if failures else 'All pictures are there')
    return bool(failures)


if __name__ == '__main__':
    raise SystemExit(main())
