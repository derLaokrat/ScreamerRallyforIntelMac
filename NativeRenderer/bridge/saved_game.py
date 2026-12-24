# SPDX-License-Identifier: GPL-3.0-only
"""Names, settings, best times and leagues: the file CONFIG/CHOICE.DAT of the original.

The original writes it only when somebody leaves it through its own menu. The
bridge therefore writes the same file as soon as anything in it has changed, so
nothing is lost when the window is closed or a computer switched off.

The file holds a piece of the game's memory, number by number (3B934 and 3B8C2).
"""
import os
from pathlib import Path
import struct

ADDRESS, SIZE = 0x13B03C, 0x8500
COUNT = SIZE//4
NAME, DETAIL, BEST = 0x13B040-ADDRESS, 0x13B078-ADDRESS, 2


def encoded(block):
    return struct.pack(f"<{COUNT}I", *(((value+n*(0x1B+0x104F1)) & 0xFFFFFFFF) ^ n for n, value in enumerate(struct.unpack(f"<{COUNT}I", block))))


def decoded(data):
    return struct.pack(f"<{COUNT}I", *(((value ^ n)-n*(0x1B+0x104F1)) & 0xFFFFFFFF for n, value in enumerate(struct.unpack(f"<{COUNT}I", data))))


def path(game):
    return Path(game)/"CONFIG/CHOICE.DAT"


def write(game, block):
    """All or nothing: a power cut must not leave half of it."""
    new = path(game).with_name("CHOICE.NEW")
    with new.open("wb") as file:
        file.write(encoded(block))
        file.flush()
        os.fsync(file.fileno())
    os.replace(new, path(game))


def has_name(block):
    return all(0x41 <= letter <= 0x5A for letter in block[NAME:NAME+3])


def prepare(game):
    """Before the game starts. Returns whether somebody has already chosen a name."""
    try:
        data = path(game).read_bytes()
    except FileNotFoundError:
        return False
    if len(data) != SIZE:
        return False
    block = decoded(data)
    if block[DETAIL:DETAIL+4] != struct.pack("<I", BEST):      # nobody can choose that any more
        block = block[:DETAIL]+struct.pack("<I", BEST)+block[DETAIL+4:]
        write(game, block)
    return has_name(block)
