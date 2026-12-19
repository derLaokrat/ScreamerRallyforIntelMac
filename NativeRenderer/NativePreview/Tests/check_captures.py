#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Replay the private build 18 comparison set. No game executable or input API."""
import argparse
import json
from pathlib import Path
import subprocess
import sys

TESTS = Path(__file__).resolve().parent
ROOT = TESTS.parents[1]
S2 = ROOT / 'Games/screamer2/Runtime'
sys.path[:0] = [str(S2 / 'bridge'), str(ROOT / 'Conditions')]
from live_bridge import cockpit_center

# Build 18 did not save the car's view height. These values come from
# paired runs with the same selections, sampled from the owner at +0x1c.
HEIGHTS = {'s2-a': 266, 's2-b': 268, 's2-c': 266, 's2-d': 266}
CASES = {'s2-a': [39, 41, 43], 's2-b': [39, 40, 42],
         's2-c': [52, 54, 56, 57, 58], 's2-d': [10, 11, 14, 16]}


def check(condition, message):
    if not condition:
        raise ValueError(message)


def region(data, box, stride=640):
    left, top, right, bottom = box
    check(0 <= left < right <= stride and 0 <= top < bottom <= len(data) // (4 * stride),
          'Invalid pixel range')
    return b''.join(data[4 * (y * stride + left):4 * (y * stride + right)]
                    for y in range(top, bottom))


def error(original, actual, box):
    a, b = region(original, box), region(actual, box)
    return sum(abs(x - y) for c in range(3) for x, y in zip(a[c::4], b[c::4])) / (len(a) * .75)


def prepare(run, number, source, out):
    shot = source / run / 'shots' / f'{number:03}'
    frame = json.loads((shot / 'shot.json').read_text())
    audit = frame['audit']
    check(audit['same'] and audit['first_ns'] <= audit['frame_ns'] <= audit['next_ns'],
          f'Unmatched original frame in {shot}')
    check(frame['mode'] == 'race' and (frame['framebuffer']['width'], frame['framebuffer']['height'])
          == (640, 480), f'Unexpected capture format in {shot}')
    if run in HEIGHTS:
        check(frame['camera_mode'] == 6, 'Expected S2 cockpit')
        frame['camera']['projection']['cy'] = cockpit_center(HEIGHTS[run])
    directory = out / run / shot.name
    directory.mkdir(parents=True)
    path = directory / 'fixture.json'
    path.write_text(json.dumps(frame))
    return path


def compare(path):
    frame = json.loads(path.read_text())
    original = Path(frame['framebuffer']['path']).read_bytes()
    actual = path.with_name('render.bgra').read_bytes()
    check(len(original) == len(actual) == 640 * 480 * 4, 'Invalid frame size')
    # Exclude the instrumentation at the sides and the entire dashboard.
    score = error(original, actual, (106, 42, 534, 280))
    check(score < 25, f'{path}: cockpit road error {score:.2f}')
    return round(score, 3)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('captures', type=Path)
    parser.add_argument('output', type=Path, help='Fresh private directory under NativeRenderer/build-*')
    args = parser.parse_args()
    out = args.output.resolve()
    relative = out.relative_to(ROOT)
    check(relative.parts and relative.parts[0].startswith('build-'), 'Use an ignored build directory')
    out.mkdir(parents=True)
    binary = out / 'replay'
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-O2', '-fobjc-arc', '-Wall', '-Wextra',
                    '-Werror', str(TESTS / 'CaptureRegression.mm'), '-o', str(binary),
                    '-framework', 'AppKit', '-framework', 'Metal', '-framework', 'MetalKit',
                    '-framework', 'QuartzCore'], check=True)
    results = {}
    for run, numbers in CASES.items():
        paths = [prepare(run, n, args.captures.resolve(), out) for n in numbers]
        subprocess.run([binary, ROOT / 'NativePreview/Sources/World.metal', *paths], check=True)
        for path in paths:
            results[f'{run}-{path.parent.name}'] = compare(path)
    (out / 'results.json').write_text(json.dumps(results, indent=2))
    print(f'{len(results)} private comparisons passed')


if __name__ == '__main__':
    main()
