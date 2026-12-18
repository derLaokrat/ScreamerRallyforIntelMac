#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run synthetic gameplay and rendering tests without launching a game."""
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parent
SUITES = (
    'Conditions',
    'Games/screamer/Runtime/Tools',
    'Games/screamer2/Runtime',
    'Games/screamer2/Runtime/extractor',
    'extractor',
    'bridge',
    'Tools/Execution',
)


def main():
    # Each adapter has modules with the same names but different profiles.
    # Keep them in separate interpreters, including the two extractor suites.
    for directory in SUITES:
        print(f'Running {directory}', flush=True)
        suite = ROOT / directory
        if not any(suite.glob('test_*.py')):
            raise RuntimeError(f'Missing regression tests in {directory}')
        env = os.environ.copy()
        env.pop('PYTHONPATH', None)
        if directory == 'Tools/Execution':
            env['PYTHONPATH'] = str(ROOT / 'bridge')
        subprocess.run([sys.executable, '-B', '-m', 'unittest', 'discover',
                        '-s', str(suite), '-v'], check=True, cwd=ROOT.parent, env=env)


if __name__ == '__main__':
    main()
