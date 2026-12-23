#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Replay the private build 18 comparison set. No game executable or input API."""
import argparse
import csv
import json
from pathlib import Path
import subprocess
import sys

TESTS = Path(__file__).resolve().parent
ROOT = TESTS.parents[1]
S2 = ROOT / 'Games/screamer2/Runtime'
sys.path[:0] = [str(S2 / 'bridge'), str(ROOT / 'Conditions'), str(S2 / 'extractor'),
                str(ROOT / 'Games/screamer/Runtime/Tools')]
from native_graphics_policy import COCKPIT_HUD, race_view_supported
from live_bridge import cockpit_center
from guest_memory import Snapshot
from rally import export_night_cars
from effect_meshes import append_effects

# Build 18 did not save the car's view height. These values come from
# paired runs with the same selections, sampled from the owner at +0x1c.
HEIGHTS = {'s2-a': 266, 's2-b': 268, 's2-c': 266, 's2-d': 266}
COCKPITS = {'s1-a': [29, 31, 33, 35, 36, 37, 38], 's1-b': [32, 34, 35],
            's1-c': [40, 41, 42, 43, 45]}
CASES = {'s2-a': [39, 41, 43, 46, 47, 48, 52], 's2-b': [39, 40, 42],
         's2-c': [52, 54, 56, 57, 58], 's2-d': [1, 6, 8, 10, 11, 14, 16],
         'sr-d': [9, 23], 'sr-a': [87],
         's1-a': [3, 13], 's1-b': [4], 's1-c': [0]}
for session, cockpit_frames in COCKPITS.items():
    CASES[session].extend(cockpit_frames)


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


def rebuild_cars(frame, out, game):
    # Start at the pre-export snapshot to exercise the production team lookup.
    bank = Path(frame['assets']['cars_scene']).parent.parent
    directory = out / bank.name
    result = directory / 'cars/scene.json'
    if not result.exists():
        directory.mkdir(parents=True)
        for name in ('ram.bin', 'metadata.json', 'world'):
            (directory / name).symlink_to(bank / name)
        ram, metadata = directory / 'ram.bin', directory / 'metadata.json'
        subprocess.run([sys.executable, '-B', S2 / 'extractor/extract_cars.py',
                        '--ram', ram, '--metadata', metadata, '--output', directory / 'base'],
                       check=True, stdout=subprocess.DEVNULL)
        export_night_cars(game, directory / 'base/scene.json', directory / 'cars',
                          game='screamer2', track_id=frame['track_id'],
                          capture=Snapshot.load(ram, metadata), condition=0)
        append_effects(directory, {}, 'screamer2')
    frame['assets']['cars_scene'] = str(result)


def prepare(run, number, source, out, game):
    shot = source / run / 'shots' / f'{number:03}'
    frame = json.loads((shot / 'shot.json').read_text())
    audit = frame['audit']
    check(audit['same'] and audit['first_ns'] <= audit['frame_ns'] <= audit['next_ns'],
          f'Unmatched original frame in {shot}')
    if number in COCKPITS.get(run, ()):
        # Build 18 saved the original F2 camera and alpha layer even when
        # the old adapter chose to show the software framebuffer.
        hud = frame['hud']
        check(frame['status'] == 'race' and frame['original_hud_mode'] == COCKPIT_HUD
              and hud['coverage'] == 'original-ram-byte-writes' and hud['complete']
              and race_view_supported(frame['original_hud_mode'], hud['complete']),
              f'Missing original cockpit in {shot}')
        frame.update(mode='race', test_wide=True)
    check(frame['mode'] == 'race' and (frame['framebuffer']['width'], frame['framebuffer']['height'])
          == (640, 480), f'Unexpected capture format in {shot}')
    if run in HEIGHTS:
        rebuild_cars(frame, out / run, game)
        if frame['camera_mode'] == 6:
            frame['test_wide'] = True
            frame['camera']['projection']['cy'] = cockpit_center(HEIGHTS[run])
    directory = out / run / shot.name
    directory.mkdir(parents=True)
    path = directory / 'fixture.json'
    path.write_text(json.dumps(frame))
    return path


def row_contrast(data, box):
    # Moving subpixel-scale spectators need a detail measure. Compare
    # adjacent rows rather than expecting identical rasterization.
    span = region(data, box)
    stride = (box[2] - box[0]) * 4
    total = sum(abs(a - b) for c in range(3)
                for a, b in zip(span[c::4], span[stride+c::4]))
    return total / ((len(span) - stride) * .75)


def dashboard_error(path, actual):
    # The outer trim should join the original edge without a vertical cut.
    # Check both seams and the far ends, including the alternate cockpit.
    wide = path.with_name('wide.bgra').read_bytes()
    check(len(wide) == 1280 * 720 * 4, 'Invalid wide view')
    def pixel(data, w, x, y):
        offset = 4 * (y * w + x)
        return data[offset:offset+3]
    errors = []
    for side, edge, step in ((0, 160, -1), (639, 1119, 1)):
        for y in range(360, 472):
            sy = int((y + .5) * 1.5)
            inside = pixel(wide, 1280, edge, sy)
            outside = pixel(wide, 1280, edge + step, sy)
            errors.extend(abs(a - b) for a, b in zip(inside, outside))
            source = pixel(actual, 640, side + (-5 * step), y)
            result = pixel(wide, 1280, edge + 159 * step, sy + 28)
            errors.extend(abs(.4 * a - b) for a, b in zip(source, result))
    return sum(errors) / len(errors)


def compare(path):
    frame = json.loads(path.read_text())
    original = Path(frame['framebuffer']['path']).read_bytes()
    actual = path.with_name('render.bgra').read_bytes()
    check(len(original) == len(actual) == 640 * 480 * 4, 'Invalid frame size')
    case = (path.parent.parent.name, path.parent.name)
    stands = {'s1-a': (111, 216, 162, 242), 's1-b': (541, 210, 610, 231),
              's1-c': (491, 195, 547, 213)}
    if case[0].startswith('s1'):
        if case == ('s1-a', '013'):
            # Car 57 on the left. The rear arch panel used to cover the
            # rim and the front tire cap shared its plane with the hub.
            rear = error(original, actual, (145, 313, 175, 349))
            front = error(original, actual, (228, 294, 247, 319))
            check(rear < 20 and front < 27, f'{path}: wheel errors {rear:.2f}, {front:.2f}')
            return {'rear_wheel': round(rear, 3), 'front_wheel': round(front, 3)}
        if int(case[1]) in COCKPITS.get(case[0], ()):
            layer, = frame['hud']['layers']
            instruments = (128, 300, 512, 470)
            cropped = region(Path(layer['path']).read_bytes(), instruments)
            check(all(v == 255 for v in cropped[3::4]) and cropped == region(actual, instruments),
                  f'{path}: original instruments changed')
            seam = dashboard_error(path, actual)
            check(seam < 6, f'{path}: dashboard seam error {seam:.2f}')
            # The Palm Town capture runs up against a striped barrier.
            # Sub-frame motion there produces larger differences.
            road = error(original, actual, (138, 97, 441, 263))
            limit = 56 if case[0] == 's1-a' else 32
            check(road < limit, f'{path}: cockpit road error {road:.2f}')
            return {'dashboard': round(seam, 3), 's1_instruments': True, 'cockpit': round(road, 3)}
        if int(case[1]) not in CASES.get(case[0], []):
            return {}
        box = stands[case[0]]
        ratio = row_contrast(actual, box) / row_contrast(original, box)
        check(.75 <= ratio <= 1.25, f'{path}: spectator contrast {ratio:.2f}')
        return {'crowd_contrast_ratio': round(ratio, 3)}
    clouds = {('s2-a', '052'): ((176, 349, 448, 468), 12),
              ('sr-d', '009'): ((196, 368, 439, 466), 12),
              ('sr-d', '023'): ((194, 380, 302, 460), 10),
              ('sr-a', '087'): ((276, 348, 452, 446), 18)}
    top = 10 if case[0].startswith('s2') else 14
    score = error(original, actual, (216, top, 425, top+15))
    check(score < 12, f'{path}: position strip error {score:.2f}')
    scores = {'position_strip': round(score, 3)}
    glass = {('s2-d', '001'): ((287, 288, 350, 313), 6),
             ('sr-d', '009'): ((285, 291, 353, 312), 4.7),
             ('sr-d', '023'): ((267, 302, 347, 328), 4.6),
             ('sr-a', '087'): ((297, 277, 398, 345), 14)}
    if case in glass:
        box, limit = glass[case]
        score = error(original, actual, box)
        check(score < limit, f'{path}: glass tint error {score:.2f}')
        scores['glass'] = round(score, 3)
    if case in clouds:
        box, limit = clouds[case]
        score = error(original, actual, box)
        check(score < limit, f'{path}: foreground particle error {score:.2f}')
        scores['particles'] = round(score, 3)
    if case[0].startswith('sr') or frame['camera_mode'] == 2:
        return scores
    if frame['camera_mode'] in (3, 4):
        # Team artwork above the smoke plume or on the hood.
        box = (278, 270, 360, 330) if frame['camera_mode'] == 3 else (218, 367, 430, 452)
        score = error(original, actual, box)
        check(score < 36, f'{path}: team paint error {score:.2f}')
        scores["livery"] = round(score, 3)
        return scores
    # Exclude the instrumentation at the sides and the entire dashboard.
    score = error(original, actual, (106, 42, 534, 280))
    check(score < 25, f'{path}: cockpit road error {score:.2f}')
    seam = dashboard_error(path, actual)
    check(seam < 6, f'{path}: dashboard seam error {seam:.2f}')
    scores.update(cockpit=round(score, 3), dashboard=round(seam, 3))
    return scores


def complete_set(root):
    cases = {}
    baselines = {}
    cockpits = set()
    with (root / 'measurements.csv').open() as stream:
        for row in csv.DictReader(stream):
            if row['in_bracket'] != 'True':
                continue
            run, number = row['id'].rsplit('-', 1)
            if row['route'] == 'framebuffer' and int(number) in COCKPITS.get(run, ()):
                cases.setdefault(run, set()).add(int(number))
                cockpits.add(row['id'])
            elif row['mae'] and row['route'] == 'race':
                check(run in (*HEIGHTS, 's1-a', 's1-b', 's1-c', 's1-d',
                              'sr-a', 'sr-b', 'sr-c', 'sr-d'), 'Unexpected audit session')
                cases.setdefault(run, set()).add(int(number))
                baselines[row['id']] = int(row['pixels']), float(row['mae'])
    check(len(baselines) == 359 and len(cockpits) == 15 and
          all(set(numbers) <= cases.get(run, set()) for run, numbers in CASES.items()),
          'Incomplete build 18 comparison set')
    return {run: sorted(numbers) for run, numbers in cases.items()}, baselines


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('captures', type=Path)
    parser.add_argument('output', type=Path, help='Fresh private directory under NativeRenderer/build-*')
    parser.add_argument('--s2-game', type=Path, required=True, help='Private S2 directory containing GFX')
    parser.add_argument('--all', action='store_true', help='Replay 359 native pairs plus 15 original F2 captures')
    args = parser.parse_args()
    out = args.output.resolve()
    relative = out.relative_to(ROOT)
    check(relative.parts and relative.parts[0].startswith('build-'), 'Use an ignored build directory')
    out.mkdir(parents=True)
    binary = out / 'replay'
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-O2', '-fobjc-arc', '-Wall', '-Wextra',
                    '-Werror', str(TESTS / 'CaptureRegression.mm'), '-o', str(binary),
                    '-framework', 'AppKit', '-framework', 'CoreText', '-framework', 'Metal', '-framework', 'MetalKit',
                    '-framework', 'QuartzCore'], check=True)
    results = {}
    cases, baselines = complete_set(args.captures) if args.all else (CASES, {})
    for run, numbers in cases.items():
        paths = [prepare(run, n, args.captures.resolve(), out, args.s2_game.resolve()) for n in numbers]
        subprocess.run([binary, ROOT / 'NativePreview/Sources/World.metal', *paths], check=True)
        for path in paths:
            result = compare(path)
            key = f'{run}-{path.parent.name}'
            metrics = json.loads(path.with_name('render.json').read_text())
            if args.all and key in baselines:
                count, previous = baselines[key]
                check(metrics['pixels'] == count, f'{key}: changed scene mask')
                check(metrics['mae'] <= previous + 1, f'{key}: scene error {metrics["mae"]:.3f} vs {previous}')
            result['scene'] = round(metrics['mae'], 3)
            results[key] = result
        print(f'{run} passed {len(paths)} comparisons', flush=True)
    (out / 'results.json').write_text(json.dumps(results, indent=2))
    print(f'{len(results)} private comparisons passed')


if __name__ == '__main__':
    main()
