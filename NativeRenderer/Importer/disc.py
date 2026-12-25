# SPDX-License-Identifier: GPL-3.0-only
"""Read files out of the raw image of the CD."""
import os
import shutil
import struct

RAW_SECTOR, SECTOR = 2352, 2048
SYNC = b'\x00' + b'\xff' * 10 + b'\x00'


class Disc:
    """Read files from the ISO 9660 track of a raw image."""

    def __init__(self, stream):
        self.stream = stream
        volume = self.sectors(16, 1)
        if volume[1:6] != b'CD001' or volume[40:72].strip() != b'SRALLY':
            raise ValueError('This is not a Screamer Rally CD image.')
        self.files = {}
        self.scan(*struct.unpack_from('<I4xI', volume, 158), '', 0)

    def sectors(self, first, count):
        self.stream.seek(first * RAW_SECTOR)
        data = self.stream.read(count * RAW_SECTOR)
        starts = range(0, count * RAW_SECTOR, RAW_SECTOR)
        if len(data) != count * RAW_SECTOR or any(data[i:i + 12] != SYNC or data[i + 15] != 1 for i in starts):
            raise ValueError('The CD image is damaged or not a raw .img file.')
        return b''.join(data[i + 16:i + 16 + SECTOR] for i in starts)

    def scan(self, first, size, folder, depth):
        if depth > 8 or len(self.files) > 5000:
            raise ValueError('The CD image has an unreasonable folder structure.')
        data, position = self.sectors(first, -(-size // SECTOR)), 0
        while position < size:
            length = data[position]
            if not length:  # entries never cross a sector boundary
                position = (position // SECTOR + 1) * SECTOR
                continue
            entry = data[position:position + length]
            name = entry[33:33 + entry[32]]
            if name not in (b'\x00', b'\x01'):
                path = folder + name.decode('ascii').split(';')[0].upper()
                location = struct.unpack_from('<I4xI', entry, 2)
                if entry[25] & 2:
                    self.scan(*location, path + '/', depth + 1)
                else:
                    self.files[path] = location
            position += length

    def read(self, path):
        first, size = self.files[path]
        return self.sectors(first, -(-size // SECTOR))[:size]


def unpack(cue, image, target, names):
    """The folders SR and cd below target, as the app uses them. On the CD the first one is the root."""
    with image.open('rb') as stream:
        disc = Disc(stream)
        for name in names:
            folder, _, path = name.partition('/')
            if folder == 'SR':
                output = target / name
                output.parent.mkdir(parents=True, exist_ok=True)
                output.write_bytes(disc.read(path))
    (target / 'cd').mkdir()
    shutil.copyfile(cue, target / 'cd/srally.cue')
    try:
        # The importer makes the real copy. Link here to avoid a second one.
        os.link(image, target / 'cd/srally.img')
    except OSError:
        shutil.copyfile(image, target / 'cd/srally.img')
