#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check that a crash in a graphics driver leads to the integrated card.

Compiles the production frontend with a driver that crashes. Only a crash inside
the driver may leave the note that the next start reads. Needs no window and no
particular graphics card, but a Mac with Xcode's command line tools.
"""
from pathlib import Path
import platform
import signal
import subprocess
import tempfile

TESTS = Path(__file__).resolve().parent
DRIVER = '''#include <cstdlib>
extern "C" void readThroughNil() {volatile int *nowhere=nullptr;*nowhere=1;}
extern "C" void giveUp() {abort();}
'''


def main():
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary).resolve()
        binary, note = root / 'check', root / 'note.txt'
        driver = root / 'Extensions/TestMTLDriver.bundle/Contents/MacOS/TestMTLDriver'
        driver.parent.mkdir(parents=True)
        (root / 'driver.cpp').write_text(DRIVER)
        compiler = ['xcrun', 'clang++', '-std=c++17', '-arch', platform.machine(), '-O2']
        subprocess.run([*compiler, '-dynamiclib', root / 'driver.cpp', '-o', driver], check=True)
        subprocess.run([*compiler, '-fobjc-arc', '-mmacosx-version-min=12.0', '-Wall', '-Wextra', '-Werror',
                        f'-DPREVIEW_SOURCE_FILE="{TESTS.parent / "Sources/NativePreview.mm"}"',
                        TESTS / 'SpareGraphicsRegression.mm', '-o', binary, '-framework', 'AppKit', '-framework', 'CoreText', '-framework', 'Metal',
                        '-framework', 'MetalKit', '-framework', 'QuartzCore'], check=True)
        subprocess.run([binary, 'choose', note], check=True)
        for mode, expected, left in (('crash', signal.SIGSEGV, True), ('abort', signal.SIGABRT, True), ('own', signal.SIGSEGV, False)):
            note.unlink(missing_ok=True)
            code = subprocess.run([binary, mode, note, driver]).returncode
            lines = note.read_text().splitlines() if note.exists() else []
            if code != -expected or bool(lines) != left or left and lines[0] != 'Radeon':
                raise SystemExit(f'{mode}: exit {code}, note {lines}')
        print('A crash in the driver leaves a note, a crash elsewhere does not')


if __name__ == '__main__':
    main()
