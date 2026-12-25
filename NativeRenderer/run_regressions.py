#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run every test that needs neither a Mac nor a file of the game."""
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parent


def main():
    environment = {name: value for name, value in os.environ.items() if name != 'PYTHONPATH'}
    print('== Importer', flush=True)
    subprocess.run([sys.executable, '-B', '-m', 'unittest', 'discover', '-s', str(ROOT / 'Importer')], check=True, cwd=ROOT, env=environment)
    for name in ('units', 'game'):
        print(f'== {name}', flush=True)
        subprocess.run([sys.executable, '-B', str(ROOT / f'NativePreview/Tests/check_{name}.py')], check=True, env=environment)


if __name__ == '__main__':
    main()
