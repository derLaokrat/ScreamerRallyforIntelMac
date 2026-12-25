#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build the emulated computer: DOSBox Staging with the connection to this app (rally.patch).

For Intel Macs with macOS 12 or later, and on any Mac. It follows DOSBox Staging's own
releases: the libraries come from the commit of vcpkg that the source pins, and become
part of the program. The archive of the source and the patch are pinned here.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import urllib.request

ROOT = Path(__file__).resolve().parent
VERSION = '0.83.1'
SOURCE = f'https://github.com/dosbox-staging/dosbox-staging/archive/refs/tags/v{VERSION}.tar.gz'
ARCHIVE = '14c3703369e56125a425aea8ebb1a425823df58f9769f3e48b1b8ebbf2c6cf09'
PATCH = '64cd1bbb16847676a70dac770b527618cd1f6c82c92c728b49d4cada9213c46c'


def require_digest(path, expected):
    if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
        raise SystemExit(f'Not the pinned version: {path.name}')


def run(*arguments, **options):
    subprocess.run(list(map(str, arguments)), check=True, **options)


def prepare(output, archive=None):
    """The source with the connection in it."""
    require_digest(ROOT / 'rally.patch', PATCH)
    output.mkdir(parents=True)
    packed = output / 'dosbox.tar.gz'
    if archive:
        shutil.copyfile(archive, packed)
    else:
        with urllib.request.urlopen(SOURCE, timeout=60) as response, packed.open('wb') as file:
            shutil.copyfileobj(response, file)
    require_digest(packed, ARCHIVE)
    with tarfile.open(packed) as bundle:
        bundle.extractall(output, filter='data')
    source = output / f'dosbox-staging-{VERSION}'
    run('patch', '-p1', '-i', ROOT / 'rally.patch', cwd=source)
    return source


def checkout_vcpkg(source, folder):
    """vcpkg at the commit that this DOSBox pins for its libraries."""
    commit = json.loads((source / 'vcpkg.json').read_text())['builtin-baseline']
    run('git', 'clone', '--quiet', '--no-checkout', 'https://github.com/microsoft/vcpkg', folder)
    run('git', '-C', folder, 'checkout', '--quiet', '--detach', commit)
    run(folder / 'bootstrap-vcpkg.sh', '-disableMetrics')
    return folder / 'scripts/buildsystems/vcpkg.cmake'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True, help='A new folder')
    parser.add_argument('--archive', type=Path, help='The archive of the source, if it is here already')
    parser.add_argument('--prepare-only', action='store_true', help='Unpack and patch the source, but build nothing')
    args = parser.parse_args()
    output = args.output.expanduser().resolve()
    if output.exists():
        parser.error('--output must not exist')
    source, build = prepare(output, args.archive), output / 'build'
    if args.prepare_only:
        print(source)
        return
    # No path of this computer may end up in the program.
    paths = f'"-ffile-prefix-map={output}=."'
    run('cmake', '-S', source, '-B', build, '-G', 'Ninja' if shutil.which('ninja') else 'Unix Makefiles',
        '-DCMAKE_BUILD_TYPE=Release', '-DOPT_TESTS=OFF', f'-DCMAKE_C_FLAGS={paths}', f'-DCMAKE_CXX_FLAGS={paths}',
        '-DCMAKE_OSX_ARCHITECTURES=x86_64', '-DCMAKE_OSX_DEPLOYMENT_TARGET=12.0',
        '-DCMAKE_FIND_PACKAGE_PREFER_CONFIG=ON', '-DVCPKG_TARGET_TRIPLET=x64-osx',
        f'-DCMAKE_TOOLCHAIN_FILE={checkout_vcpkg(source, output / "vcpkg")}')
    run('cmake', '--build', build, '--parallel', min(os.cpu_count() or 4, 8))
    print(build / 'dosbox')


if __name__ == '__main__':
    main()
