#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build Screamer Rally for Intel Macs (macOS 12 or later) as a disk image.

No original game data goes in or comes out. The app asks for the player's own
copy on first launch. Needs Xcode command line tools, CMake, Ninja, pkg-config
and Python 3.14 from python.org, whose framework is copied into the app.
"""
import argparse
import os
from pathlib import Path
import platform
import subprocess
import sys
import time

TOOLS = Path(__file__).resolve().parents[1]
FRAMEWORK = Path('/Library/Frameworks/Python.framework/Versions/3.14')


def run(*arguments, **environment):
    subprocess.run(list(map(str, arguments)), check=True,
                   env={**os.environ, 'SCREAMER_ARCH': 'x86_64', **environment})


def disk_image(app, output):
    contents = output / 'image'
    contents.mkdir()
    run('ditto', app, contents / app.name)
    (contents / 'Applications').symlink_to('/Applications')
    image = output / 'Screamer-Rally-Intel.dmg'
    for remaining in (2, 1, 0):
        try:
            run('hdiutil', 'create', '-volname', app.stem, '-srcfolder', contents,
                '-format', 'UDZO', '-ov', image)
            break
        except subprocess.CalledProcessError:
            # Hosted Macs sometimes report a busy volume on the first attempt.
            if not remaining:
                raise
            time.sleep(10)
    run('hdiutil', 'verify', image)
    return image


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True, help='Fresh build directory')
    args = parser.parse_args()
    if sys.platform != 'darwin':
        parser.error('Building native apps requires macOS and Xcode command-line tools')
    if not FRAMEWORK.is_dir():
        parser.error('Install Python 3.14 from python.org first')
    output = args.output.expanduser().resolve()
    output.mkdir(parents=True)
    run(sys.executable, TOOLS / 'Engine/build_engine.py', '--output', output / 'engine')
    engine = output / 'engine/build'
    run(sys.executable, TOOLS / 'Packaging/build_public.py', '--game', 'screamerrally',
        '--engine', engine / 'dosbox', '--engine-resources', engine / 'Resources',
        '--python-prefix', FRAMEWORK.parents[3], '--output', output / 'app')
    app = output / 'app/Screamer Rally.app'
    if platform.machine() == 'x86_64':
        # Try the finished app on this Mac; Apple Silicon would need Rosetta.
        run(sys.executable, TOOLS / 'Engine/check_frame_sync.py', '--engine', app / 'Contents/MacOS/dosbox')
        run(sys.executable, TOOLS / 'Engine/check_rally_card.py', '--engine', app / 'Contents/MacOS/dosbox')
        run(app / 'Contents/MacOS/GameLauncher', '--dry-run', '--support-directory', output / 'dry-run')
        python = app / 'Contents/Resources/Python'
        run(python / 'bin/python3.14', '-c', 'import ctypes, ssl, zlib', PYTHONHOME=str(python),
            PYTHONNOUSERSITE='1', PYTHONDONTWRITEBYTECODE='1')
        run('codesign', '--verify', '--deep', '--strict', app)
    print(disk_image(app, output))


if __name__ == '__main__':
    main()
