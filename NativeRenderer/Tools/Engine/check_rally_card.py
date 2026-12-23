#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check a built engine's fast Rally drawing on its 3dfx card without game files.

rally-speed.patch draws triangles in the modes that Rally's races use with code
of their own. This plays random triangles in each of those modes twice on the
emulated card, the second time with the download order bit of the texture mode
flipped. That bit has no influence on drawing, but the card's general code does
the work then, so both pictures have to agree in every pixel.

It also checks that the scenery stays out of the card's picture only while the
app asks for that, with the mirror and the HUD in place all the time.

The register writes come from an authored DOS program (check_rally_card.asm.txt)
that takes the place of the game.
"""
import argparse
import base64
from collections import Counter
import json
from pathlib import Path
import random
import struct
import sys
import time
from urllib.error import HTTPError
import zlib

from check_frame_sync import running_engine
from live_api import NotReady
from overlay_api import paired_display

PROGRAM = zlib.decompress(base64.b64decode(
    'eNr79efJJB4mlX/PJqUZHug5kXbwAUta5+E01gJGBoa0xV2Maem9zZ5gtjOIvXkCkM3PKNbByK9wgIeRX+lA2isGIOBgSNshwNB3'
    'o+9A34W+B30v9jAwyDPsZ2BQYNg5Ayj9eckOEPv/gwkMUPD/P5CYdR5CTzrPIA4WnTDB8MBiBgUFhsUsQGI3UKSh88aLMiD91lZK'
    'iJGhhL/xMAPQBY2/GRgYG4oef+l1dngRDpTeARRkeN/bfABIvXADEoYH3h9nFQAakpxYlLIQZKQ1K8jMks/dvDxAutuUA0Tatf4v'
    '4ep2Y2k+xtHJ/vqDZ+nzhUDNF/6D1b4+nrbrB8/7tF1/eA4DAMJyYsQ='))
ASKED, READY, LISTS = 0x202000, 0x202010, 0x300000
CARD, PIXELS, TEXTURES = 0xd0000000, 0xd0400000, 0xd0800000
WIDTH, HEIGHT = 640, 480
MIRROR = (159, 32, 483, 120)

# The modes as in rally-speed.patch: color path, framebuffer, alpha, texture.
MODES = [
    (0x0c000035, 0x00084321, 0x00040400, 0x8c2615cf), (0x0c000035, 0x00084323, 0x00040400, 0x8c2615cf),
    (0x0c000035, 0x00084321, 0x00040400, 0x8c261acf), (0x0c000035, 0x00084323, 0x00040400, 0x8c261acf),
    (0x0c000034, 0x00084321, 0x00040400, 0x8c261ccf), (0x0c000035, 0x00084321, 0x00040400, 0x8c261a0f),
    (0x0c000036, 0x00084321, 0x00040400, 0x8c261a0f), (0x0c000035, 0x00084321, 0x00045110, 0x8c261ccf)]
DOWNLOAD_ORDER = 1 << 31
TEXTURE_BASE = {0x5: 0, 0xa: 0x20000, 0xc: 0x60000}  # paletted, 565 and 4444


def register(number, value):
    return CARD + number, value & 0xffffffff


def real(number, value):
    return CARD + number, struct.unpack('<I', struct.pack('<f', value))[0]


def switch_on():
    """640x480 with two color buffers. Returns register writes, like all below."""
    return [register(0x214, 10 << 4 | 1 << 3), register(0x218, 150 << 11), register(0x208, 0x200020),
            register(0x220, 0x2bf005f), register(0x224, 0x20b0002), register(0x20c, HEIGHT << 16 | WIDTH - 1),
            register(0x210, 1), register(0x118, WIDTH), register(0x11c, HEIGHT)]


def textures(noise):
    """Random images with all their smaller levels, a palette and a fog table."""
    writes = []
    for index in range(256):
        writes.append(register(0x324 + 4 * (4 + index % 2), 1 << 31 | index >> 1 << 24 | noise.getrandbits(24)))
    for number in range(32):
        writes.append(register(0x160 + 4 * number, noise.getrandbits(32)))
    for kind, base in TEXTURE_BASE.items():
        writes += [register(0x300, 0x8c2610cf | kind << 8), register(0x304, 8 << 8), register(0x30c, base >> 3)]
        for level in range(9):
            size, per_word = 256 >> level, 4 if kind < 8 else 2
            for row in range(size):
                for word in range(max(1, size // per_word)):
                    writes.append((TEXTURES + (level << 17 | row << 9 | word << 2), noise.getrandbits(32)))
    return writes


def background(noise):
    return [register(0x110, 0x4200), register(0x148, noise.getrandbits(24)), register(0x124, 0)]


def triangle(noise, spread):
    """One random triangle with perspective, reaching over the edges now and then."""
    x, y = noise.uniform(-40, WIDTH + 40), noise.uniform(-40, HEIGHT + 40)
    points = [(round(16 * (x + noise.uniform(-spread, spread))) / 16, round(16 * (y + noise.uniform(-spread, spread))) / 16)
              for _ in range(3)]
    (ax, ay), (bx, by), (cx, cy) = points
    area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay)
    if abs(area) < 1:
        return [], 0
    scale = noise.choice((.3, 1, 1, 4))
    near = [1 / noise.uniform(1, 40) for _ in points]
    corners = [[noise.uniform(0, 255) for _ in range(4)] + [noise.uniform(0, 1), noise.uniform(0, 256) * scale * w, noise.uniform(0, 256) * scale * w, w]
               for w in near]
    writes = [real(0x88 + 4 * n, value) for n, value in enumerate(value for point in points for value in point)]
    # Red, green, blue, depth, alpha, s, t, w: the value at the first corner and its change along x and y.
    for number, n in enumerate((0, 1, 2, 4, 3, 5, 6, 7)):
        a, b, c = (corner[n] for corner in corners)
        writes += [real(0xa0 + 4 * number, a),
                   real(0xc0 + 4 * number, ((b - a) * (cy - ay) - (c - a) * (by - ay)) / area),
                   real(0xe0 + 4 * number, ((c - a) * (bx - ax) - (b - a) * (cx - ax)) / area)]
    return writes + [register(0x100, 0 if area > 0 else 1 << 31)], abs(area) / 2


def scene(noise, mode, count, spread, flip=0):
    path, frame, alpha, texture = mode
    writes, pixels = [register(0x104, path), register(0x110, frame), register(0x10c, alpha), register(0x300, texture ^ flip),
                      register(0x30c, TEXTURE_BASE[texture >> 8 & 15] >> 3), register(0x134, noise.getrandbits(24)),
                      register(0x12c, noise.getrandbits(24)), register(0x144, noise.getrandbits(32)),
                      register(0x148, noise.getrandbits(32))], 0
    for number in range(count):
        if number % 16 == 0:  # other levels of detail, and fog every other time
            writes += [register(0x304, noise.choice((8 << 8, 0, 2 << 8 | 4 << 2, 8 << 8 | 60 << 12))),
                       register(0x108, number // 16 % 2)]
        added, area = triangle(noise, spread)
        writes += added
        pixels += area
    return writes, pixels


class Card:
    def __init__(self, api):
        self.api = api
        self.lists = 0
        self.deadline = 0

    def patiently(self, request, *arguments, **options):
        """The engine answers memory requests between two steps of the emulated
        PC. When drawing keeps it from that for too long, it gives up on the
        request with an error 500 and nothing has happened yet."""
        while True:
            try:
                return request(*arguments, **options)
            except HTTPError as error:
                if error.code != 500 or time.monotonic() > self.deadline:
                    raise

    def write(self, address, data):
        self.patiently(self.api.request, 'PUT', f'/api/v1/memory/{address}', data,
                       {'Content-Type': 'application/octet-stream'}, timeout=10)

    def play(self, writes, rounds=1):
        """Seconds the program took for a list of register writes."""
        self.deadline = time.monotonic() + 120
        self.write(LISTS, b''.join(struct.pack('<2I', *pair) for pair in writes) + bytes(8))
        self.lists += 1
        started = time.monotonic()
        self.write(ASKED + 8, struct.pack('<2I', LISTS, rounds))
        self.write(ASKED, struct.pack('<I', self.lists))
        while struct.unpack('<I', self.patiently(self.api.read, ASKED + 4, 4))[0] != self.lists:
            if time.monotonic() > self.deadline:
                raise RuntimeError('The test program stopped answering')
            time.sleep(.002)
        return time.monotonic() - started

    def picture(self):
        """The next picture that was put together after the last list."""
        first, deadline = None, time.monotonic() + 20
        while time.monotonic() < deadline:
            try:
                data, info = self.api.frame()
            except NotReady:
                data, info = None, None
            if info and (info['width'], info['height']) == (WIDTH, HEIGHT):
                first = first or info['sequence']
                if info['sequence'] >= first + 2:
                    return data
            time.sleep(.01)
        raise RuntimeError('The card shows no picture')


def flat(points, color):
    """An untextured triangle in one color."""
    return [register(0x104, 2), register(0x110, 0x4201), register(0x10c, 0), register(0x108, 0), register(0x148, color),
            *(real(0x88 + 4 * n, value) for n, value in enumerate(value for point in points for value in point)), register(0x100, 0)]


def check_hidden_scenery(card):
    """Race pictures with one triangle of scenery, one in the mirror and a bit of HUD."""
    writes = [register(0x110, 0x4200), register(0x148, 0), register(0x124, 0),
              *flat([(20, 200), (600, 200), (300, 440)], 0xff0000), *flat([(200, 40), (440, 40), (300, 110)], 0x00ff00),
              register(0x114, 0x10), *((PIXELS + (row << 11 | 2 * column), 0x001f001f) for row in range(450, 470) for column in range(20, 80, 2)),
              register(0x128, 1)]
    def colors(pixels):
        """How many pixels of scenery, mirror and HUD a BGRA picture has."""
        words = Counter(memoryview(pixels).cast('I'))
        return words[0xffff0000], words[0xff00ff00], words[0xff0000ff]
    def shown(mirror):
        """The picture of the last list and its overlay, once the screen has it."""
        first, deadline = None, time.monotonic() + 20
        while time.monotonic() < deadline:
            data, info, overlay, _ = paired_display(card.api, mirror)
            first = first or info['sequence']
            if info['sequence'] >= first + 2:
                return colors(data), colors(overlay)
            time.sleep(.01)
        raise RuntimeError('The card shows no picture')
    seen = {'before': [], 'asked': [], 'after': []}
    for phase, mirror, seconds in (('before', None, 1), ('asked', MIRROR, 2.5), ('after', None, 1)):
        def enough():
            # Each of the two buffers still gets a complete picture twice a second.
            kinds = {bool(picture[0]) for picture, _ in seen[phase]}
            return kinds == {True, False} if mirror else kinds
        # The engine hears about a phase with its first request and decides at the
        # start of every picture, so two are still drawn the way it was before.
        for _ in range(2):
            card.play(writes)
            shown(mirror)
        started = time.monotonic()
        while (elapsed := time.monotonic() - started) < seconds or elapsed < 30 and not enough():
            card.play(writes)
            seen[phase].append(shown(mirror))
    normal = seen['before'] + seen['after']
    complete = normal[0][0]
    good = (all(complete) and all(picture == complete and overlay == (0, 0, complete[2]) for picture, overlay in normal)
            and all(picture in (complete, (0, *complete[1:])) and overlay == (0, 0, complete[2]) for picture, overlay in seen['asked']))
    without = sum(not picture[0] for picture, _ in seen['asked'])
    return {'scenery_mirror_hud_pixels': complete, 'pictures': len(normal), 'pictures_when_asked': len(seen['asked']),
            'without_scenery': without, 'good': good and bool(seen['after']) and 0 < without < len(seen['asked'])}


def check(engine, count, seed):
    swap = register(0x128, 1)
    with running_engine(engine, PROGRAM, lambda api: api.read(READY, 4) == b'card') as api:
        card = Card(api)
        card.play(switch_on())
        noise = random.Random(seed)
        writes = textures(noise)
        for start in range(0, len(writes), 200000):
            card.play(writes[start:start + 200000])
        results, pictures = [], set()
        for number, mode in enumerate(MODES):
            shown = []
            for flip in (0, DOWNLOAD_ORDER):
                noise = random.Random(seed + number)
                backdrop, _ = scene(noise, MODES[0], 20, 400, DOWNLOAD_ORDER)
                body, _ = scene(noise, mode, count, 90, flip)
                card.play(background(noise) + backdrop + body + [swap])
                shown.append(card.picture())
            different = sum(a != b for a, b in zip(memoryview(shown[0]).cast('I'), memoryview(shown[1]).cast('I')))
            pictures.add(shown[0])
            seconds = []
            for flip in (0, DOWNLOAD_ORDER):
                body, pixels = scene(random.Random(seed + number), mode, 40, 200, flip)
                card.play(body, 5)
                seconds.append(card.play(body, 40))
            results.append({'mode': ' '.join(f'{value:08x}' for value in mode), 'different_pixels': different,
                            'fast_ms': round(1000 * seconds[0]), 'general_ms': round(1000 * seconds[1])})
        return results, len(pictures), check_hidden_scenery(card), shown[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--engine', type=Path, required=True)
    parser.add_argument('--triangles', type=int, default=400, help='Per mode')
    parser.add_argument('--seed', type=int, default=1)
    parser.add_argument('--picture', type=Path, help='Store the last picture as raw 640x480 BGRA')
    args = parser.parse_args()
    results, distinct, hidden, last = check(args.engine.expanduser().resolve(strict=True), args.triangles, args.seed)
    for result in [*results, hidden]:
        print(json.dumps(result))
    if args.picture:
        args.picture.write_bytes(last)
    if any(result['different_pixels'] for result in results) or distinct != len(MODES):
        raise SystemExit('The fast drawing code differs from the general one in this engine')
    if not hidden['good']:
        raise SystemExit('This engine leaves out the wrong parts of the picture')


if __name__ == '__main__':
    main()
