#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compile and run the tests of everything that needs neither a Mac nor a graphics card."""
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile

TESTS = Path(__file__).resolve().parent
UNITS = ('CameraArm', 'CarShape', 'FrameMetrics', 'GroundMap', 'Hall', 'Layers', 'MenuPages', 'Plants', 'SceneScale')


def main():
    compiler = ['xcrun', 'clang++'] if platform.system() == 'Darwin' else [shutil.which('clang++') or 'g++']
    # RallyShape.hpp takes its vectors from the Mac. SIMD_HEADERS can name a folder with others.
    others = os.environ.get('SIMD_HEADERS')
    failed = []
    with tempfile.TemporaryDirectory() as folder:
        for name in UNITS:
            binary = Path(folder) / name
            command = [*compiler, '-std=c++17', '-O1', '-UNDEBUG', *(['-I', others] if others else []), str(TESTS / f'{name}.cpp'), '-o', str(binary), '-pthread']
            if subprocess.run(command).returncode or subprocess.run([str(binary)]).returncode:
                failed.append(name)
    print('Failed: ' + ', '.join(failed) if failed else 'All units passed')
    return bool(failed)


if __name__ == '__main__':
    sys.exit(main())
