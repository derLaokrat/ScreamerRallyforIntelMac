# SPDX-License-Identifier: GPL-3.0-only
"""Synthetic source-format and original conversion vectors; no game assets."""
from pathlib import Path
import random
import struct
import tempfile
import unittest

from original_3dfx import RawAssets, archive_entry, lzw, palette4444


def packed_lzw(data):
    """The DAT format written from its description, to read back what lzw() reads."""
    value, at, width, table, codes = 0, 0, 9, {bytes([i]): i for i in range(256)}, 258
    def put(code):
        nonlocal value, at
        value |= code << at
        at += width
    put(256)
    word = b''
    for index in range(len(data)):
        letter = data[index:index + 1]
        if word + letter in table:
            word += letter
            continue
        put(table[word])
        if codes < 4096:
            table[word + letter] = codes
            codes += 1
            # The reader learns each word one code later than the writer.
            if codes - 1 == 1 << width and width < 12:
                width += 1
        word = letter
    if word:
        put(table[word])
    return value.to_bytes(at // 8 + 1, 'little')


def texture_assets(folder, kind, pixels, palette=None):
    # Minimal synthetic original 32-byte material, one frame and a 256-byte
    # source scanline. These are format fixtures, never original artwork.
    mlb = bytearray(64 + 256)
    struct.pack_into('<5I', mlb, 0, kind, 32, len(pixels), 1, 0)
    struct.pack_into('<3I', mlb, 32, 1, 0, 64)
    mlb[64:64 + len(pixels)] = bytes(pixels)
    colors = list(palette or [0xffff] * 256)
    hic = bytearray(8 + 512)
    struct.pack_into('<256H', hic, 8, *colors)
    return RawAssets(b'\0' * 200, mlb, hic, folder, single_model=True)


class OriginalTextureTests(unittest.TestCase):
    def test_authored_grey_light_multiplies_destination_instead_of_alpha(self):
        with tempfile.TemporaryDirectory() as folder:
            assets = texture_assets(folder, 0x120, [0, 0x30, 0x3f, 0x41])
            material = assets.material(0)
            image = assets.textures[assets.texture(material)]
            self.assertEqual(material['blend_mode'], 'modulate2x')
            # Original converter treats *all* low nibbles as grey once the
            # 0x30 range is present. Index0 is authored ~half-grey, not clear.
            rgba = (Path(folder) / image['rgba_file']).read_bytes()
            self.assertEqual(rgba, bytes([140,138,140,255, 140,138,140,255,
                                          255,251,255,255, 148,146,148,255]))
            self.assertTrue(image['grey_blend'])

    def test_original_alpha_and_special_color_ranges_are_straight_rgba(self):
        with tempfile.TemporaryDirectory() as folder:
            assets = texture_assets(folder, 0x120, [0, 0x01, 0x11, 0x21, 0x41, 0x61])
            assets.special_colors = (0x123, 0x456, 0x789)
            image = assets.textures[assets.texture(assets.material(0))]
            rgba = (Path(folder) / image['rgba_file']).read_bytes()
            self.assertEqual(rgba[:20], bytes([0,0,0,0, 119,136,153,17,
                                               17,34,51,17, 68,85,102,17, 255,255,255,17]))
            self.assertEqual(image['blend_mode'], 'alpha')
            self.assertEqual(rgba[20:], bytes([255,255,255,255]))

    def test_type100_retains_original_translucent_high_indices(self):
        with tempfile.TemporaryDirectory() as folder:
            assets = texture_assets(folder, 0x100, [0, 1, 0xf0])
            image = assets.textures[assets.texture(assets.material(0))]
            rgba = (Path(folder) / image['rgba_file']).read_bytes()
            self.assertEqual(rgba, bytes([0,0,0,0, 255,255,255,255, 255,255,255,102]))
            self.assertEqual(palette4444(0x07e0), 0xf0f0)

    def test_invalid_texture_extent_fails_before_output(self):
        with tempfile.TemporaryDirectory() as folder:
            assets = texture_assets(folder, 0x120, [0])
            raw = bytearray(assets.mlb[:65])
            struct.pack_into('<I', raw, 12, 2)
            assets.mlb = bytes(raw)
            with self.assertRaises(ValueError):
                assets.material(0)

    def test_bounded_lzw_rejects_overflow_and_undefined_codes(self):
        # Three fixed9-bit codes: clear, literal65, end.
        packed = (256 | (65 << 9) | (257 << 18)).to_bytes(4, 'little')
        self.assertEqual(lzw(packed, 1), b'A')
        bad = (256 | (400 << 9)).to_bytes(3, 'little')
        with self.assertRaises(ValueError):
            lzw(bad, 1)
        with self.assertRaises(ValueError):
            lzw(b'', 16 * 1024**2 + 1)

    def test_lzw_reads_every_code_width_and_a_full_table(self):
        letters = random.Random(3)
        for size, alphabet in ((0, 1), (1, 1), (5000, 1), (700, 256), (60000, 7), (60000, 256)):
            with self.subTest(size=size, alphabet=alphabet):
                data = bytes(letters.randrange(alphabet) for _ in range(size))
                self.assertEqual(lzw(packed_lzw(data), size), data)
        # A new clear code starts over with nine bits in the middle of a stream.
        codes = [256, 65, 66, 256, 67, 257]
        self.assertEqual(lzw(sum(code << 9 * i for i, code in enumerate(codes)).to_bytes(7, 'little'), 3), b'ABC')

    def test_dat_entry_cannot_overlap_its_directory(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'synthetic.dat'
            name = b'AUTO1.3DX'.ljust(16, b'\0')
            entry = bytes(value ^ 0x3a for value in name) + struct.pack('<4I', 1, 99, 99, 0)
            path.write_bytes(entry + struct.pack('<I', 32))
            with self.assertRaises(ValueError):
                archive_entry(path, 'AUTO1.3DX')


if __name__ == '__main__':
    unittest.main()
