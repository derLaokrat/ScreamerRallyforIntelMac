#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Play the game core on a made-up course: pages, a race, a record, the ghost, the sounds. Needs neither a Mac nor a file of the game."""
from pathlib import Path
import platform
import shutil
import subprocess
import tempfile

import authored

TESTS = Path(__file__).resolve().parent
NATIVE = TESTS.parents[1]


def main():
    compiler = ['xcrun', 'clang++'] if platform.system() == 'Darwin' else [shutil.which('clang++') or 'g++']
    with tempfile.TemporaryDirectory() as folder:
        library, own = Path(folder) / 'library', Path(folder) / 'own'
        own.mkdir()
        around = [(round(x), round(z), turn) for x, z, turn in authored.oval(120)]
        (library / 'cars').mkdir(parents=True)
        for track in range(7):
            (library / f'course-{track}').mkdir()
            authored.drive(library / f'course-{track}', track, around, around[::4][:-1])
        authored.garage(library / 'cars')
        program = Path(folder) / 'game'
        subprocess.run([*compiler, '-std=c++20', '-O2', '-UNDEBUG', '-ffp-contract=off', '-Wall', '-Wextra', '-Werror', '-I', str(NATIVE / 'Rally'), '-I', str(TESTS.parent / 'Sources'),
                        str(TESTS / 'Game.cpp'), *map(str, sorted((NATIVE / 'Rally').glob('*.cpp'))), '-o', str(program), '-pthread'], check=True)
        return subprocess.run([str(program), str(library), str(NATIVE / 'Rally/Sounds'), str(own)]).returncode


if __name__ == '__main__':
    raise SystemExit(main())
