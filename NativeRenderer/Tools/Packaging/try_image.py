#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Try a finished disk image on this Mac, the way someone gets it.

The app is copied out of the opened image. Then the copy has to prove its seal, its
engine, its Python and every picture it draws, and it is opened like any other app:
once without a game, and once with files that are not the game. It is built with the
tools of one macOS, so this is also the way to see that it works on another.
"""
import argparse
import json
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import time

from build_app import NAME, ROOT, run, try_out

REPORTS = Path.home() / 'Library/Logs/DiagnosticReports'


def copy_from(image, output):
    app = output / f'{NAME}.app'
    with tempfile.TemporaryDirectory(prefix='screamer-rally-') as folder:
        run('hdiutil', 'attach', '-quiet', '-nobrowse', '-readonly', '-mountpoint', folder, image)
        try:
            run('ditto', Path(folder) / app.name, app)
        finally:
            run('hdiutil', 'detach', '-quiet', '-force', folder)
    return app


def start(app, output, picture, seconds, support=None):
    """Open the app like any other one, look at it, and quit it."""
    before = set(REPORTS.glob(f'{NAME}*'))
    program = str(app / 'Contents/MacOS' / NAME)
    run('open', '-n', *(['--env', f'SCREAMER_SUPPORT_DIRECTORY={support}'] if support else []), app)
    time.sleep(seconds)
    # Some Macs in the cloud do not allow pictures of the screen.
    subprocess.run(['screencapture', '-x', str(output / f'{picture}.png')], check=False)
    found = subprocess.run(['pgrep', '-f', f'^{program}$'], capture_output=True, text=True).stdout.split()
    for process in found:
        run('kill', process)
    time.sleep(2)
    crashed = sorted(path.name for path in set(REPORTS.glob(f'{NAME}*')) - before)
    if len(found) != 1 or crashed:
        raise SystemExit(f'The app did not stay: {len(found)} running, reports of crashes: {crashed}')


def start_with_something_else(app, output):
    """Files that are not the game: the app has to start its Python, and to hear from it what is wrong."""
    support = output / 'support'
    for name in ('SR/STRT3FX.EXE', 'SR/GLIDE2X.OVL', 'SR/GFX/GRAF2.DAT', 'cd/srally.cue', 'cd/srally.img'):
        file = support / 'Content/game' / name
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_text('This is not the game.')
    start(app, output, 'something-else', 12, support)
    said = [json.loads(state.read_text())['error'] for state in support.glob('Sessions/*/state.json')]
    if said != ['Another version of the game']:
        raise SystemExit(f'The app heard something else about these files: {said}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path)
    parser.add_argument('--output', type=Path, required=True, help='A new folder for the app and its pictures')
    args = parser.parse_args()
    if sys.platform != 'darwin':
        parser.error('This needs a Mac')
    output = args.output.expanduser().resolve()
    output.mkdir(parents=True)
    print('macOS', platform.mac_ver()[0], platform.machine(), flush=True)
    app = copy_from(args.image.expanduser().resolve(strict=True), output)
    try_out(app)
    start(app, output, 'first-start', 15)
    start_with_something_else(app, output)
    print('The app stays when it is opened, and it knows what is not the game', flush=True)
    run(sys.executable, ROOT / 'NativePreview/Tests/check_pictures.py', '--app', app, '--output', output / 'pictures')


if __name__ == '__main__':
    main()
