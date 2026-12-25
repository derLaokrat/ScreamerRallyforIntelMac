#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""An icon for an app with the player's own game: the SR logo from the setup program on the CD.

The logo is a small picture in the file CONFIG/SETUP.DAT. It is enlarged with soft
weights and set on a dark blue field. Nothing of it is part of this project.
"""
import argparse
from pathlib import Path
import struct
import zlib

SIDE, WIDTH, EDGE, RADIUS = 1024, 740, 100, 185.


def lzw_decode(raw, wanted):
    width, next_code, old, bit = 9, 258, None, 0
    table = {i: bytes([i]) for i in range(256)}
    output = bytearray()
    while len(output) < wanted:
        if bit + width > len(raw) * 8:
            raise ValueError('LZW stream ended early')
        byte = bit // 8
        code = (int.from_bytes(raw[byte:byte+3], 'little') >> (bit % 8)) & ((1 << width) - 1)
        bit += width
        if code == 256:
            width, next_code, old = 9, 258, None
            table = {i: bytes([i]) for i in range(256)}
            continue
        if code == 257:
            break
        if code in table:
            entry = table[code]
        elif old is not None and code == next_code:
            entry = old + old[:1]
        else:
            raise ValueError('Invalid LZW code')
        output.extend(entry)
        if old is not None and next_code < 4096:
            table[next_code] = old + entry[:1]
            next_code += 1
            if next_code >= (1 << width) and width < 12:
                width += 1
        old = entry
    if len(output) < wanted:
        raise ValueError('LZW output shorter than directory declaration')
    return bytes(output[:wanted])


def entries(path):
    data = path.read_bytes()
    directory_size = struct.unpack_from('<I', data, len(data)-4)[0]
    directory = data[-4-directory_size:-4]
    result = {}
    for at in range(0, len(directory)-31, 32):
        record = directory[at:at+32]
        name = bytes(x ^ 0x3a for x in record[:16]).split(b'\0')[0].decode('ascii')
        if not name:
            break
        offset, stored, size, flags = struct.unpack_from('<4I', record, 16)
        if offset + stored > len(data)-4-directory_size:
            raise ValueError('Archive entry extends into directory')
        payload = data[offset:offset+stored]
        if flags & 2:
            payload = lzw_decode(payload, size)
        result[name] = payload
    return result


def logo(setup):
    """Rows of colors with opacity, from 0 to 1, with an empty edge."""
    parts = entries(setup)
    palette, sprites = parts['MAIN.PCX'][-768:], parts['SETUP.SPR']
    count = struct.unpack_from('<I', sprites)[0]
    _, _, width, height, start = struct.unpack_from('<5I', sprites, 8 + 20 * 2)
    start += 8 + 20 * count
    points = sprites[start:start + width * height]
    empty = (0., 0., 0., 0.)
    colors = [empty if index == points[0] else (*(value / 255 for value in palette[index * 3:index * 3 + 3]), 1.) for index in range(256)]
    rows = [[empty] * 3 + [colors[value] for value in points[y * width:(y + 1) * width]] + [empty] * 3 for y in range(height)]
    blank = [[empty] * (width + 6) for _ in range(3)]
    return blank + rows + blank


def softened(row):
    """The steps of the old picture disappear."""
    wide = [row[0], *row, row[-1]]
    return [tuple((a + 2 * b + c) / 4 for a, b, c in zip(*wide[n:n + 3])) for n in range(len(row))]


def stretched(row, length):
    """Enlarged with the weights of a cubic spline."""
    result, factor, last = [], len(row) / length, len(row) - 1
    for n in range(length):
        place = (n + .5) * factor - .5
        left = int(place // 1)
        t = place - left
        weights = ((1 - t)**3 / 6, (3 * t**3 - 6 * t * t + 4) / 6, (-3 * t**3 + 3 * t * t + 3 * t + 1) / 6, t**3 / 6)
        four = [row[min(max(left + k, 0), last)] for k in (-1, 0, 1, 2)]
        result.append(tuple(sum(w * p[c] for w, p in zip(weights, four)) for c in range(4)))
    return result


def both_ways(rows, change):
    """Along every row, then along every column. The result has its columns first."""
    return [change(list(column)) for column in zip(*[change(row) for row in rows])]


def picture(setup):
    rows = [list(row) for row in zip(*both_ways(logo(setup), softened))]
    height = round(WIDTH * len(rows) / len(rows[0]))
    across = [stretched(row, WIDTH) for row in rows]
    columns = [stretched([row[x] for row in across], height) for x in range(WIDTH)]
    left, top = (SIDE - WIDTH) // 2, (SIDE - height) // 2
    result = bytearray(SIDE * SIDE * 4)
    for y in range(EDGE, SIDE - EDGE):
        light = 1 - (y - EDGE) / (SIDE - 2 * EDGE)
        ground = (.035 + .10 * light, .05 + .15 * light, .12 + .30 * light)
        dy = max(EDGE + RADIUS - y - .5, y + .5 - (SIDE - EDGE - RADIUS), 0.)
        for x in range(EDGE, SIDE - EDGE):
            dx = max(EDGE + RADIUS - x - .5, x + .5 - (SIDE - EDGE - RADIUS), 0.)
            cover = min(max(RADIUS + .5 - (dx * dx + dy * dy)**.5, 0.), 1.) if dx and dy else 1.
            if not cover:
                continue
            color = ground
            if left <= x < left + WIDTH and top <= y < top + height:
                *paint, alpha = columns[x - left][y - top]
                if alpha > .02:
                    share = min(max((alpha - .35) / .3, 0.), 1.)
                    share = share * share * (3 - 2 * share)
                    color = [old + (min(max(new / alpha, 0.), 1.) - old) * share for old, new in zip(ground, paint)]
            at = (y * SIDE + x) * 4
            result[at:at + 4] = bytes((*(round(value * 255) for value in color), round(cover * 255)))
    return result


def halved(data, side):
    half = side // 2
    result = bytearray(half * half * 4)
    for y in range(half):
        for x in range(half):
            four = [((2 * y + j) * side + 2 * x + i) * 4 for j in (0, 1) for i in (0, 1)]
            alpha = sum(data[at + 3] for at in four)
            if alpha:
                at = (y * half + x) * 4
                result[at:at + 4] = bytes((*(round(sum(data[k + c] * data[k + 3] for k in four) / alpha) for c in range(3)), round(alpha / 4)))
    return result


def png(data, side):
    chunk = lambda name, inside: struct.pack('>I', len(inside)) + name + inside + struct.pack('>I', zlib.crc32(name + inside))
    rows = b''.join(b'\0' + data[y * side * 4:(y + 1) * side * 4] for y in range(side))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>2I5B', side, side, 8, 6, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))


def icon(setup):
    """A file for the Mac with the picture in all sizes."""
    kinds = {1024: (b'ic10',), 512: (b'ic09', b'ic14'), 256: (b'ic08', b'ic13'), 128: (b'ic07',), 64: (b'ic12',), 32: (b'ic11',)}
    pieces, side, data = b'', SIDE, picture(setup)
    while side >= 32:
        file = png(data, side)
        for kind in kinds[side]:
            pieces += kind + struct.pack('>I', len(file) + 8) + file
        data, side = halved(data, side), side // 2
    return b'icns' + struct.pack('>I', len(pieces) + 8) + pieces


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('setup', type=Path, help='SR/CONFIG/SETUP.DAT of the game')
    parser.add_argument('output', type=Path, help='A new .icns file')
    args = parser.parse_args()
    args.output.write_bytes(icon(args.setup))


if __name__ == '__main__':
    main()
