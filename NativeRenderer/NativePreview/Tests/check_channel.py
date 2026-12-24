#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Send states of every size through the socket between the app and its bridge. Needs a Mac."""
import json
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import threading
import time

TESTS = Path(__file__).resolve().parent
sys.path.insert(0, str(TESTS.parents[1] / 'bridge'))
from channel import Channel


def main():
    with tempfile.TemporaryDirectory() as folder:
        binary = Path(folder) / 'channel'
        subprocess.run(['xcrun', 'clang++', '-std=c++17', '-arch', platform.machine(), '-mmacosx-version-min=12.0', '-O2', '-fobjc-arc',
                        '-Wall', '-Wextra', '-Werror', str(TESTS / 'LiveChannelRegression.mm'), '-o', str(binary), '-framework', 'AppKit', '-framework', 'CoreText',
                        '-framework', 'Metal', '-framework', 'MetalKit', '-framework', 'QuartzCore'], check=True)
        app = subprocess.Popen([str(binary)], stdout=subprocess.PIPE, text=True)
        path = app.stdout.readline().strip()
        answers, arrived, delays = [], threading.Event(), []

        def received(value):
            answers.append(value)
            arrived.set()

        def ask(channel, seq, padding=0, **more):
            arrived.clear()
            data = json.dumps({'seq': seq, 'padding': 'x' * padding, **more}).encode()
            began = time.monotonic()
            assert channel.send(data), 'The app did not take a message'
            assert arrived.wait(5), 'No answer'
            delays.append(time.monotonic() - began)
            assert answers[-1]['bytes'] == len(data) and answers[-1]['seq'] == seq, answers[-1]

        first = Channel(path, received)
        for n in range(300):
            ask(first, n, (n * 7919) % 300_000)
        # Many at once: none may be lost, and their order stays.
        before = len(answers)
        for n in range(500):
            assert first.send(json.dumps({'seq': n, 'padding': 'y' * (n % 40)}).encode())
        limit = time.monotonic() + 5
        while len(answers) < before + 500 and time.monotonic() < limit:
            time.sleep(.01)
        assert [a['seq'] for a in answers[before:]] == list(range(500))
        assert [a['number'] for a in answers] == list(range(1, len(answers) + 1))
        first.close()
        # A bridge that starts again finds the app where it was.
        second = Channel(path, received)
        ask(second, 7)
        ask(second, 8, stop=True)
        code = app.wait(timeout=10)
        assert code == 0, f'The app ended with {code}'
        second.close()
        delays.sort()
        print(f'{len(answers)} messages; answers after {delays[len(delays)//2]*1000:.2f} ms, at most {delays[-1]*1000:.1f} ms')


if __name__ == '__main__':
    main()
