#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Try a finished disk image on this Mac, the way someone gets it.

The app is copied out of the opened image. Then the copy has to prove its seal, its
engine, its Python and every picture it draws, and it is opened like any other app:
without a game it has to ask for one and wait. It is built with the tools of one
macOS, so this is also the way to see that it works on another.
"""
import argparse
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


def first_start(app, output, seconds=15):
    """Whether the app stays when it is opened, with a picture of what it shows."""
    before = set(REPORTS.glob(f'{NAME}*'))
    program = str(app / 'Contents/MacOS' / NAME)
    run('open', '-n', app)
    time.sleep(seconds)
    # Some Macs in the cloud do not allow pictures of the screen.
    subprocess.run(['screencapture', '-x', str(output / 'first-start.png')], check=False)
    found = subprocess.run(['pgrep', '-f', f'^{program}$'], capture_output=True, text=True).stdout.split()
    for process in found:
        run('kill', process)
    crashed = sorted(path.name for path in set(REPORTS.glob(f'{NAME}*')) - before)
    if len(found) != 1 or crashed:
        raise SystemExit(f'The app did not stay: {len(found)} running, reports of crashes: {crashed}')
    print('The app stays when it is opened')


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
    first_start(app, output)
    run(sys.executable, ROOT / 'NativePreview/Tests/check_pictures.py', '--app', app, '--output', output / 'pictures')


if __name__ == '__main__':
    main()
