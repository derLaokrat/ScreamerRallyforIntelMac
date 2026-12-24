# SPDX-License-Identifier: GPL-3.0-only
"""Cameras and things of the original, in the terms of the app.

The original counts angles in 2048 steps for a full turn, and lengths in 256
steps for a metre, x to the left, y up and z backwards. See Rick Barber's
docs/re/native in ScreamerRally-Recomp (GPL-3.0).
"""
import math

from guest_memory import MemoryReadError

SCENE, ENTRY_SIZE, MOST_ENTRIES = 0x12F860, 28, 1024
BILLBOARD = 0x8000


def rotation(angles):
    """From a thing to the world, row by row: heading, then pitch, then roll."""
    pitch, yaw, roll = (angle*math.tau/2048 for angle in angles)
    s0, c0, s1, c1, s2, c2 = math.sin(pitch), math.cos(pitch), math.sin(yaw), math.cos(yaw), math.sin(roll), math.cos(roll)
    return [c2*c1-s2*s1*s0, -c2*s1*s0-s2*c1, -c0*s1,
            s2*c0, c2*c0, -s0,
            s2*c1*s0+c2*s1, c2*c1*s0-s2*s1, c1*c0]


def projection(rows, height, focus=307.2, middle=None):
    """The lens of a view with this many of the original's 400 rows."""
    return dict(width=640, height=height, fx=256., fy=focus, cx=319., cy=int(rows*.65)*1.2 if middle is None else middle, near=128.)


def camera(position, angles, lens=None):
    """The eye is half a metre behind the place that the original names."""
    turned = rotation(angles)
    return {"position": [float(position[i]) + 128*turned[3*i+2] for i in range(3)],
            "rotation": [-turned[3*i+k] for k in range(3) for i in range(3)], "projection": lens or projection(400, 480)}


def read_things(memory):
    """Everything in the scene of a race, with its place in memory."""
    table, things = memory.link(SCENE, ENTRY_SIZE), []
    for entry in range(MOST_ENTRIES):
        address = table + entry*ENTRY_SIZE
        if not memory.readable(address, ENTRY_SIZE):
            raise MemoryReadError("The scene goes on beyond the memory")
        if memory.rd32(address+0x18) == 0xFFFFFFFF:
            return things
        there = memory.pointer(address+0xC)
        if not there or not memory.readable(there, 0x40) or memory.rd32(there) >= 4096:
            continue
        flags = memory.rd32(there+4)
        things.append({"id": f"scene:{entry}", "entry": entry, "name": memory.bytes(address, 8).split(b"\0", 1)[0].decode("ascii", "replace"),
                       "model": memory.rd32(there), "address": there, "billboard": bool(flags & BILLBOARD)})
    raise MemoryReadError("The scene has no end")
