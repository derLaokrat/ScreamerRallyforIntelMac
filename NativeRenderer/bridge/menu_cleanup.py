# SPDX-License-Identifier: GPL-3.0-only
"""Takes entries out of the original's menus that lead nowhere on a Mac.

    CD player       of the pause: it draws a page of its own, which the app does not know
    Detail level    the HD view always shows the best one
    Network game    and Serial cable: the emulator has neither, so one menu less is needed,
                    and a game for two starts with the names at once

The original keeps its menus in code. A few bytes of it change in the memory of
the emulator, once and before anybody opens one of these menus. The emulator
writes only where exactly the expected bytes stand, in one step with comparing
them. Another version of the game therefore stays as it is.
"""
import struct

MULTIPLAYER, MAIN_MENU = 0x42774, 0x418A0       # two of the original's menus
KEY, PRESSED, FADING = 0x14502C, 0x145028, 0x1455C4
SOUND, BLINK = 0x1366A8, 0x50516
DETAIL, BEST = 0x13B078, 2                      # a setting, and what it is good for

# Everybody who goes back to the menu for several players: after a race, from the
# names, the cars, the courses and the league of a network. An instruction each,
# with the length of what stands before the address. The main menu is the only one
# left that goes there, at 41C5C.
RETURNS = ((0x3C099, 1), (0x3C110, 6), (0x3C500, 1), (0x3C579, 6), (0x3CDFE, 1), (0x3CE76, 6), (0x3FA54, 1), (0x3FAD0, 1), (0x41499, 6),
           (0x464C4, 1), (0x47385, 1), (0x47F58, 1), (0x49ECF, 1), (0x4A0C3, 1), (0x4A108, 1), (0x4A368, 1), (0x4A388, 1))


def changes(layout):
    """Where, what stands there, and what will."""
    at = lambda address: struct.pack("<I", layout.link(address, 4))
    code = bytes.fromhex
    # The pause asks whether there is a CD: mov [esp+18],eax before xor eax,eax.
    result = [(0x4EB4A, code("31db 89442418 31c0"), code("31db 31c0 89442418"))]
    # The settings, one up and one down. Both now jump over the second row.
    result.append((0x488C0, code("8b4c2408 85c9 0f8412010000 89ce 31ff 29c6 57 8974240c 57"),
                   code("8b4c2408 49 782a 83f901 7501 49 894c2408 31ff 57 57 909090")))
    result.append((0x488F6, code("8b442408 83f808 0f8ddb000000 8d5001 31db 89542408 53"),
                   code("8b442408 83f808 7d26 40 83f801 7501 40 89442408 31db 53")))
    # The menu for several players takes its first entry by itself.
    seen, wait = code("833d") + at(PRESSED) + code("00"), code("f705") + at(FADING) + code("ffffff7f 0f8575040000")
    result.append((0x428E5, seen + code("0f8485040000") + wait + code("a1") + at(KEY), seen + code("909090909090") + wait + code("b810000000")))
    for address, before in RETURNS:
        result.append((address+before, at(MULTIPLAYER), at(MAIN_MENU)))
    return [(layout.link(address, len(old)), old, new) for address, old, new in result]


def apply(api, layout):
    """True if all of it is in place now. Nothing or all, as far as that can be told beforehand."""
    planned = changes(layout)
    present = [api.read(address, len(old)) for address, old, new in planned]
    if any(found not in (old, new) for found, (address, old, new) in zip(present, planned)):
        return False
    if not all(api.replace(address, old, new) for found, (address, old, new) in zip(present, planned) if found != new):
        return False
    setting = layout.link(DETAIL, 4)
    level = api.read(setting, 4)
    if struct.unpack("<I", level)[0] < BEST:
        api.replace(setting, level, struct.pack("<I", BEST))
    return True
