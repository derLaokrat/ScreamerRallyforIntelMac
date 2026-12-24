# SPDX-License-Identifier: GPL-3.0-only
"""The memory of the emulated computer, and where the parts of the game lie in it.

All addresses in these modules are those of the program file, as its linker made
them. The program is loaded somewhere else, in a few pieces (engine.py finds them).
"""
import struct

SUPPORTED_EXECUTABLES = {"9eac6e12ab309389bdda019cfa695bfbbc791fbda1a4634464a444fce35165d1"}


class SnapshotError(ValueError):
    """The memory does not look as this version of the game leaves it."""


class MemoryReadError(SnapshotError):
    """An address outside the memory."""


RAM_SIZE = 16*1024*1024


class Layout:
    """Pieces of the program: their addresses in the file, their places in the memory and their sizes."""

    def __init__(self, pieces):
        self.pieces = [tuple(map(int, piece)) for piece in pieces]
        for column in (0, 1):
            ordered = sorted(self.pieces, key=lambda piece: piece[column])
            if any(a[column]+a[2] > b[column] for a, b in zip(ordered, ordered[1:])):
                raise SnapshotError("Two pieces of the program in one place")
        if not self.pieces or any(address < 0 or place < 0 or size <= 0 or place+size > RAM_SIZE for address, place, size in self.pieces):
            raise SnapshotError("A piece of the program lies outside the memory")

    def link(self, address, size=1):
        """The place in memory of something in the program."""
        for link, there, length in self.pieces:
            offset = address-link
            if 0 <= offset and size <= length-offset:
                return there+offset
        raise SnapshotError(f"{address:#x} is not in the program")

    def to_link(self, address):
        for link, there, size in self.pieces:
            if there <= address < there+size:
                return link+address-there
        raise SnapshotError("Outside the program")


class Memory:
    """All of the memory at one moment."""

    def __init__(self, data, layout):
        self.data, self.layout = data, layout

    def readable(self, address, size=1):
        return 0 <= address and 0 <= size and address+size <= len(self.data)

    def bytes(self, address, size):
        if not self.readable(address, size):
            raise MemoryReadError(f"{address:#x} lies outside the memory")
        return self.data[address:address+size]

    def rd32(self, address):
        return struct.unpack("<I", self.bytes(address, 4))[0]

    def i32(self, address):
        return struct.unpack("<i", self.bytes(address, 4))[0]

    pointer = rd32

    def link(self, address, size=1):
        return self.layout.link(address, size)
