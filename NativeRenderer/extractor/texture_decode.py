# SPDX-License-Identifier: GPL-3.0-only
"""Read retained original Glide texture records and encode PNGs with the stdlib.

Record/format definitions follow Rick-Barber/ScreamerRally-Recomp native/textures.rs
and glide/tex.rs. Guest texture RAM is never accessed through a host pointer.
"""
from collections import Counter
import binascii
import hashlib
import struct
import zlib


RECORDS = 0x1479d4
RECORD_SIZE = 0x38
RECORD_COUNT = 0xbf8


def png_rgba(width, height, pixels):
    if len(pixels) != width * height * 4:
        raise ValueError('RGBA byte count does not match texture dimensions')
    def chunk(kind, payload):
        return struct.pack('>I', len(payload)) + kind + payload + struct.pack('>I', binascii.crc32(kind + payload) & 0xffffffff)
    rows = b''.join(b'\0' + pixels[row * width * 4:(row + 1) * width * 4] for row in range(height))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>2I5B', width, height, 8, 6, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(rows, 6)) + chunk(b'IEND', b''))


def picture_digest(width, height, pixels):
    """The name of a picture for the renderer. Unlike that of its PNG file, it is the same with every zlib."""
    return hashlib.sha256(struct.pack('<2I', width, height) + pixels).hexdigest()


def dimensions(lod, aspect):
    size = 256 >> min(lod, 8)
    if aspect <= 3:
        return size, max(1, size >> (3 - aspect))
    return max(1, size >> (aspect - 3)), size


def rgba_pixels(raw, kind, palette=None):
    if kind == 5:
        if palette is None or len(palette) != 256:
            raise ValueError('Indexed8 texture requires 256 palette entries')
        def color(index):
            rgb = palette[index]
            return (rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, 255
        texels = raw
    elif kind in (10, 12):
        def color(value):
            if kind == 12:
                return ((value >> 8) & 15) * 17, ((value >> 4) & 15) * 17, (value & 15) * 17, (value >> 12) * 17
            r, g, b = value >> 11, (value >> 5) & 63, value & 31
            return (r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2), 255
        texels = struct.unpack(f'<{len(raw) // 2}H', raw)
    else:
        raise ValueError(f'Unsupported original Glide texture format {kind:#x}')
    # Convert each used color once instead of every pixel.
    colors = {value: bytes(color(value)) for value in set(texels)}
    return b''.join(map(colors.__getitem__, texels))


def export_textures(memory, output):
    """Return scene texture metadata and original record-id -> scene-index map."""
    directory = output / 'textures'
    directory.mkdir()
    textures, index_by_record, rejected = [], {}, []
    formats = Counter()
    base = memory.link(RECORDS)
    for record in range(RECORD_COUNT):
        address = base + record * RECORD_SIZE
        if not memory.rd32(address):
            continue
        try:
            small = memory.rd32(address + 0x18) & 15
            large = memory.rd32(address + 0x1c) & 15
            aspect = memory.rd32(address + 0x20) & 7
            kind = memory.rd32(address + 0x24) & 15
            if small != large or large > 8 or kind not in (5, 10, 12):
                raise ValueError(f'Unsupported layout small={small},large={large},format={kind}')
            width, height = dimensions(large, aspect)
            raw = memory.bytes(memory.pointer(address + 0x28), width * height * (1 if kind == 5 else 2))
            palette_address = memory.pointer(address + 0xc)
            palette = [memory.rd32(palette_address + 4 * i) for i in range(256)] if kind == 5 else None
            rgba = rgba_pixels(raw, kind, palette)
            chroma = memory.rd32(address + 0x14) & 0xffffff
            # Opaque material RGB must survive image loaders that premultiply.
            # Keyed use gets a separate variant, created only when referenced.
            opaque = bytearray(rgba)
            opaque[3::4] = b'\xff' * (len(opaque) // 4)
            rgba = bytes(opaque)
            png = png_rgba(width, height, rgba)
            name = f'textures/{record:04d}.png'
            (output / name).write_bytes(png)
            index_by_record[record] = len(textures)
            textures.append({'path': name, 'record': record, 'width': width, 'height': height,
                             'glide_format': kind, 'sha256': hashlib.sha256(png).hexdigest(),
                             'picture_sha256': picture_digest(width, height, rgba),
                             'chroma_key': chroma, 'chroma_alpha_encoded': False,
                             'variant': 'opaque',
                             'grey_blend': memory.rd32(address + 0x34) != 0,
                             'source_texel_sha256': hashlib.sha256(raw).hexdigest()})
            formats[str(kind)] += 1
        except (ValueError, IndexError, KeyError) as error:
            rejected.append({'record': record, 'reason': str(error)})
    return textures, index_by_record, {'decoded': len(textures), 'formats': dict(formats), 'rejected': rejected}


def export_keyed_variant(memory, output, original):
    """A separate alpha-tested image, preserving opaque use of the same record."""
    record = original['record']
    address = memory.link(RECORDS) + record * RECORD_SIZE
    width, height, kind = original['width'], original['height'], original['glide_format']
    raw = memory.bytes(memory.pointer(address + 0x28), width * height * (1 if kind == 5 else 2))
    palette_address = memory.pointer(address + 0xc)
    palette = [memory.rd32(palette_address + 4 * i) for i in range(256)] if kind == 5 else None
    keyed = bytearray(rgba_pixels(raw, kind, palette))
    keyed[3::4] = bytes(0 if rgb == original['chroma_key'] else 255 for rgb in
                        (r << 16 | g << 8 | b for r, g, b in zip(keyed[0::4], keyed[1::4], keyed[2::4])))
    png = png_rgba(width, height, bytes(keyed))
    digest = picture_digest(width, height, bytes(keyed))
    name = f'textures/{record:04d}-keyed.png'
    (output / name).write_bytes(png)
    return {**original, 'path': name, 'sha256': hashlib.sha256(png).hexdigest(), 'picture_sha256': digest,
            'variant': 'chroma-key', 'chroma_alpha_encoded': True}


def export_blended_variant(memory, output, original):
    """Retain the original texel alpha for a genuine blended-material pipeline."""
    record = original['record']
    address = memory.link(RECORDS) + record * RECORD_SIZE
    width, height, kind = original['width'], original['height'], original['glide_format']
    raw = memory.bytes(memory.pointer(address + 0x28), width * height * (1 if kind == 5 else 2))
    palette_address = memory.pointer(address + 0xc)
    palette = [memory.rd32(palette_address + 4 * i) for i in range(256)] if kind == 5 else None
    rgba = rgba_pixels(raw, kind, palette)
    png = png_rgba(width, height, rgba)
    name = f'textures/{record:04d}-blended.png'
    (output / name).write_bytes(png)
    raw_name = f'textures/{record:04d}-blended.rgba'
    (output / raw_name).write_bytes(rgba)
    return {**original, 'path': name, 'sha256': hashlib.sha256(png).hexdigest(),
            'picture_sha256': picture_digest(width, height, rgba), 'variant': 'original-alpha', 'chroma_alpha_encoded': False,
            'rgba_file': raw_name, 'rgba_sha256': hashlib.sha256(rgba).hexdigest()}
