# SPDX-License-Identifier: GPL-3.0-only
"""Compile the game (Rally) and the app around it (NativePreview.mm), or a test that contains the app. Needs a Mac."""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import platform
import subprocess
import tempfile

NATIVE = Path(__file__).resolve().parents[2]
SOURCES = NATIVE / 'NativePreview/Sources'
FRAMEWORKS = ('AppKit', 'AVFAudio', 'CoreText', 'Metal', 'MetalKit', 'QuartzCore')


def compile_app(output, main=SOURCES / 'NativePreview.mm', arch=None, more=()):
    """`main` is the file that everything else of the app is included from."""
    # The same numbers on every Mac: nothing may be calculated with more digits here and fewer there.
    compiler = ['xcrun', 'clang++', '-std=c++20', '-arch', arch or platform.machine(), '-mmacosx-version-min=12.0', '-O2', '-ffp-contract=off', f'-ffile-prefix-map={NATIVE}=.',
                '-Wall', '-Wextra', '-Werror', '-I', SOURCES, '-I', NATIVE / 'Rally', *more]
    with tempfile.TemporaryDirectory() as folder, ThreadPoolExecutor(os.cpu_count()) as workers:
        def compiled(source, *options):
            part = Path(folder) / f'{source.stem}.o'
            subprocess.run([*map(str, compiler), *options, '-c', str(source), '-o', str(part)], check=True)
            return str(part)
        parts = [workers.submit(compiled, main, '-fobjc-arc'), *(workers.submit(compiled, source) for source in sorted((NATIVE / 'Rally').glob('*.cpp')))]
        subprocess.run([*map(str, compiler), *(part.result() for part in parts), *(word for name in FRAMEWORKS for word in ('-framework', name)), '-o', str(output)], check=True)
