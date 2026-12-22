# SPDX-License-Identifier: GPL-3.0-only
"""Install Screamer Rally from its raw CD image without running DOS programs.

The disc carries the file list of its own full installation. The remaining
files are the ones its installer and setup program write for the emulated
machine: a Voodoo card and a Sound Blaster 16 at port 220, IRQ 7, DMA 1.
"""
from fnmatch import fnmatchcase
import os
import shutil
import struct

RAW_SECTOR, SECTOR = 2352, 2048
SYNC = b'\x00' + b'\xff' * 10 + b'\x00'
FULL_INSTALLATION = 'FILES/FILESALL.NRF'
WRITTEN_BY_SETUP = {
    'SCREAMER.CFG': b'C:\\SR\tD:\tC:\\SR\tc',
    'CONFIG/CARD3D.CFG': struct.pack('<4I', 0, 0, 1, 0),
    'CONFIG/SETUP.CFG': struct.pack(
        '<8I28x4I2I12s56x2I', 15, 0, 0xe016, 18, 0x220, 7, 1, 0x225,
        9600, 1, 2, 0, 9, 0x5a205441, b'\\N0', 1, 1),
}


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


def installed_files(disc):
    """Map installed paths to disc paths, as the disc's full installation does."""
    result = {}
    for line in disc.read(FULL_INSTALLATION).decode('ascii').splitlines():
        if not line.strip():
            continue
        _, _, pattern, source, target = line.upper().split()
        pattern = '*' if pattern == '*.*' else pattern
        for path in disc.files:
            folder, _, name = path.rpartition('/')
            if folder == source and fnmatchcase(name, pattern):
                result[name if target == '.' else target + '/' + name] = path
    result['GLIDE2X.OVL'] = 'HOTCGL/VOODOO.OVL'
    result['CONFIG/CONTROLS.CFG'] = 'CONFIG/DEFCTRL.CFG'
    return result


def install(cue, image, target):
    """Create the SR and cd folders of an installed game below target."""
    with image.open('rb') as stream:
        disc = Disc(stream)
        contents = {path: disc.read(source) for path, source in installed_files(disc).items()}
    contents.update(WRITTEN_BY_SETUP)
    for path, data in contents.items():
        output = target / 'SR' / path
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_bytes(data)
    (target / 'cd').mkdir()
    shutil.copyfile(cue, target / 'cd/srally.cue')
    try:
        # The importer makes the real copy. Link here to avoid a second one.
        os.link(image, target / 'cd/srally.img')
    except OSError:
        shutil.copyfile(image, target / 'cd/srally.img')
