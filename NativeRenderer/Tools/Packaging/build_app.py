#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build Screamer Rally for Intel Macs, as an app and as a disk image.

No part of the original game goes in or comes out: the app asks for the player's
own copy when it is opened for the first time. Needs a Mac with Xcode's command
line tools, CMake, Ninja, pkg-config, and Python 3.14 from python.org, whose
framework is copied into the app.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import plistlib
import shutil
import subprocess
import sys
import tempfile
import time

from macos_deployment import ARCH, minimum_macos

ROOT = Path(__file__).resolve().parents[2]
SOURCES = ROOT / 'NativePreview/Sources'
FRAMEWORK = Path('/Library/Frameworks/Python.framework/Versions/3.14')
NAME, IDENTIFIER, VERSION, BUILD = 'Screamer Rally', 'local.screamer-rally.metal-player', '6.0', 60
FRAMEWORKS = ('AppKit', 'AVFAudio', 'CoreText', 'Metal', 'MetalKit', 'QuartzCore')
# What DOSBox needs beside itself. Nothing else is taken from its build.
ENGINE_FOLDERS = ('mapping', 'freedos-cpi', 'freedos-keyboard', 'mapperfiles', 'shaders', 'disk-noises', 'translations', 'shader-presets')
ENGINE_FILES = ('mapping-freedos.org', 'mapping-wikipedia.org', 'mapping-unicode.org')
# Signs of files of the game. None of them may ever be in this app.
GAME_FOLDERS = {'game', 'sr', 'library', 'rallycarshd', 'rallyworldhd'}
GAME_SUFFIXES = {'.exe', '.ovl', '.dat', '.cue', '.img', '.iso', '.386', '.mlb', '.bkk', '.pcx', '.icns'}


def run(*arguments):
    subprocess.run(list(map(str, arguments)), check=True)


def compile_app(output):
    """The game (Rally) and the app around it (NativePreview.mm)."""
    # The same numbers on every Mac: nothing may be calculated with more digits here and fewer there.
    options = ['-std=c++20', '-arch', ARCH, '-mmacosx-version-min=12.0', '-O2', '-ffp-contract=off', f'-ffile-prefix-map={ROOT}=.', '-Wall', '-Wextra', '-Werror',
               '-I', SOURCES, '-I', ROOT / 'Rally']
    with tempfile.TemporaryDirectory() as folder:
        parts = [Path(folder) / f'{source.stem}.o' for source in sorted((ROOT / 'Rally').glob('*.cpp'))]
        for part in parts:
            run('xcrun', 'clang++', *options, '-c', ROOT / f'Rally/{part.stem}.cpp', '-o', part)
        run('xcrun', 'clang++', *options, '-fobjc-arc', *(word for name in FRAMEWORKS for word in ('-framework', name)), SOURCES / 'NativePreview.mm', *parts, '-o', output)


def copy_modules(source, target):
    """The Python of a folder, without its tests."""
    target.mkdir(parents=True)
    for path in sorted(source.glob('*.py')):
        if not path.name.startswith('test_'):
            shutil.copyfile(path, target / path.name)


def information(minimum):
    return {
        'CFBundleName': NAME, 'CFBundleDisplayName': NAME, 'CFBundleExecutable': NAME, 'CFBundleIdentifier': IDENTIFIER, 'CFBundlePackageType': 'APPL',
        'CFBundleShortVersionString': VERSION, 'CFBundleVersion': str(BUILD), 'CFBundleDevelopmentRegion': 'en', 'CFBundleLocalizations': ['en', 'de'],
        'CFBundleAllowMixedLocalizations': True, 'LSMinimumSystemVersion': minimum, 'LSRequiresNativeExecution': True,
        'LSApplicationCategoryType': 'public.app-category.racing-games', 'NSHighResolutionCapable': True, 'NSPrincipalClass': 'NSApplication',
        'NSHumanReadableCopyright': 'Free software under the GPL. The original game belongs to its rights holders and is not included.'}


def copy_sounds(source, target):
    """Those on the list, as they were reviewed, and where they are from."""
    target.mkdir()
    for line in (source / 'SHA256SUMS.txt').read_text().splitlines():
        digest, name = line.split()
        if hashlib.sha256((source / name).read_bytes()).hexdigest() != digest:
            raise SystemExit(f'This is another sound than the one that was reviewed: {name}')
        shutil.copyfile(source / name, target / name)
    for name in ('engines.txt', 'CREDITS.md'):
        shutil.copyfile(source / name, target / name)


def build(output, engine, engine_resources, python_prefix):
    app = output / f'{NAME}.app'
    contents = app / 'Contents'
    resources = contents / 'Resources'
    (contents / 'MacOS').mkdir(parents=True)
    resources.mkdir()
    binary = contents / 'MacOS' / NAME
    compile_app(binary)
    shutil.copyfile(SOURCES / 'World.metal', resources / 'World.metal')
    shutil.copytree(ROOT / 'NativePreview/Fonts', resources / 'Fonts')
    shutil.copytree(ROOT / 'RallyArtwork/Art', resources / 'RallyArt')
    copy_sounds(ROOT / 'Rally/Sounds', resources / 'Sounds')
    copy_modules(ROOT / 'bridge', resources / 'Live/bridge')
    copy_modules(ROOT / 'Conditions', resources / 'Live/Conditions')
    copy_modules(ROOT / 'Importer', resources / 'Importer')
    for name in ENGINE_FOLDERS + ENGINE_FILES:
        entry = engine_resources / name
        if entry.is_dir():
            shutil.copytree(entry, resources / name)
        elif entry.is_file():
            shutil.copyfile(entry, resources / name)
    # Its information says which macOS it needs, and that depends on what else is inside.
    (contents / 'Info.plist').write_bytes(plistlib.dumps(information('12.0')))
    run(sys.executable, Path(__file__).with_name('bundle_runtime.py'), '--app', app, '--engine', engine, '--python-prefix', python_prefix)
    licenses = resources / 'Licenses'
    licenses.mkdir()
    for source in (ROOT / 'LICENSE', ROOT / 'THIRD_PARTY_NOTICES.md', ROOT / 'Tools/Engine/LICENSE-DOSBOX'):
        shutil.copyfile(source, licenses / source.name)
    # Those of the libraries that DOSBox was linked with. vcpkg keeps one for each.
    (licenses / 'Libraries').mkdir()
    for source in sorted(engine.parent.glob('vcpkg_installed/*/share/*/copyright')):
        shutil.copyfile(source, licenses / 'Libraries' / f'{source.parent.name}.txt')
    minimum = minimum_macos(app)['minimum_macos']
    (contents / 'Info.plist').write_bytes(plistlib.dumps(information(minimum)))
    check(app)
    # Everything inside is signed already. The app itself comes last.
    run('codesign', '--force', '--sign', '-', '--timestamp=none', app)
    run('codesign', '--verify', '--deep', '--strict', app)
    return app


def check(app):
    """Nothing of the game, and no way out of the app."""
    for path in sorted(app.rglob('*')):
        inside = path.relative_to(app / 'Contents')
        words = {part.lower() for part in inside.parts}
        # Python has modules with names of their own.
        if 'Python' not in inside.parts and (words & GAME_FOLDERS or path.suffix.lower() in GAME_SUFFIXES):
            raise SystemExit(f'This could belong to the game: {inside}')
        if path.is_symlink() and not path.resolve(strict=True).is_relative_to(app.resolve()):
            raise SystemExit(f'A link leads out of the app: {inside}')


def try_out(app):
    """The finished app on this Mac: its engine, its Python and its picture."""
    contents = app / 'Contents'
    run(sys.executable, ROOT / 'Tools/Engine/check_engine.py', '--engine', contents / 'MacOS/dosbox')
    python = contents / 'Resources/Python'
    environment = {**os.environ, 'PYTHONHOME': str(python), 'PYTHONNOUSERSITE': '1', 'PYTHONDONTWRITEBYTECODE': '1'}
    for script in ('Live/bridge/live_bridge.py', 'Live/Conditions/library.py', 'Importer/import_game.py'):
        subprocess.run([str(python / 'bin/python3.14'), str(contents / 'Resources' / script), '--help'], check=True, env=environment, stdout=subprocess.DEVNULL)
    run('codesign', '--verify', '--deep', '--strict', app)


def disk_image(app, output):
    contents = output / 'image'
    contents.mkdir()
    run('ditto', app, contents / app.name)
    (contents / 'Applications').symlink_to('/Applications')
    image = output / 'Screamer-Rally-Intel.dmg'
    for remaining in (2, 1, 0):
        try:
            run('hdiutil', 'create', '-volname', NAME, '-srcfolder', contents, '-format', 'UDZO', '-ov', image)
            break
        except subprocess.CalledProcessError:
            if not remaining:       # Macs in the cloud sometimes say that the volume is busy
                raise
            time.sleep(10)
    run('hdiutil', 'verify', image)
    return image


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True, help='A new folder')
    parser.add_argument('--engine', type=Path, help='The folder of a DOSBox that build_engine.py has built. Default: build one')
    args = parser.parse_args()
    if sys.platform != 'darwin':
        parser.error('This needs a Mac')
    if not FRAMEWORK.is_dir():
        parser.error('Install Python 3.14 from python.org first')
    output = args.output.expanduser().resolve()
    output.mkdir(parents=True)
    engine = args.engine
    if not engine:
        run(sys.executable, ROOT / 'Tools/Engine/build_engine.py', '--output', output / 'engine')
        engine = output / 'engine/build'
    app = build(output, engine / 'dosbox', engine / 'Resources', FRAMEWORK.parents[3])
    if platform.machine() == ARCH:
        try_out(app)
    print(json.dumps({'app': str(app), 'version': VERSION, 'minimum_macos': plistlib.loads((app / 'Contents/Info.plist').read_bytes())['LSMinimumSystemVersion']}))
    print(disk_image(app, output))


if __name__ == '__main__':
    main()
