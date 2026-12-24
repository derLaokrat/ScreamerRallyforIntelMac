# SPDX-License-Identifier: GPL-3.0-only
"""The program of the original, without everything that the app does itself.

The copy of the game that a session runs gets a program file of its own, made
from the player's STRT3FX.EXE (NATIVE3D.EXE). What is changed in it, and why, is
listed in CHANGES. Only one version of the original is known here. Another one
is refused, and so is any place where something else stands than expected.

The file is a linear executable: pieces of code and data, and a list of all
places that hold an address, because the pieces can go anywhere in the memory.
"""
import hashlib
import struct

from guest_memory import SUPPORTED_EXECUTABLES, SnapshotError

MAIN_MENU, NAME, TITLE, MULTIPLAYER = 0x418A0, 0x45FC8, 0x430C0, 0x42774
code = bytes.fromhex
NOTHING = b"\x90"

# Where, what stands there, what comes there.
CHANGES = (
    # A step of the game lasts three ticks of its clock, thirty milliseconds. On a computer
    # without limits it would otherwise take only one.
    (0x504E2, code("83f801"), code("83f803")),
    # In every step of a race the game places its cameras, shadows and cars, and then hands the
    # scene to its renderer (78D84 for most cameras, 78EB0 for the one over the bonnet). Nobody
    # sees that. The driving, the opponents and the sounds do not depend on it.
    (0x34A81, code("e82a440400"), NOTHING*5),
    (0x34A8D, code("e8f2420400"), NOTHING*5),
    # No CD player in the pause, which asks whether there is a CD: mov [esp+18],eax before xor eax,eax.
    (0x4EB4A, code("31db 89442418 31c0"), code("31db 31c0 89442418")),
    # No detail level in the settings, because everything is always shown. One up and one down
    # jump over the second row.
    (0x488C0, code("8b4c2408 85c9 0f8412010000 89ce 31ff 29c6 57 8974240c 57"),
     code("8b4c2408 49 782a 83f901 7501 49 894c2408 31ff 57 57 909090")),
    (0x488F6, code("8b442408 83f808 0f8ddb000000 8d5001 31db 89542408 53"),
     code("8b442408 83f808 7d26 40 83f801 7501 40 89442408 31db 53")),
    # The menu for several players takes its first entry by itself, because there are neither
    # networks nor serial cables: the enter key is down (10), and what the player presses counts for nothing.
    (0x428EC, code("0f8485040000"), code("b810000000 90")),
    (0x42902, code("a1"), code("a9")),
    # Nobody who takes time over the name is sent back to the title.
    (0x46AD3, code("7622"), code("eb22")),
)
# Everybody who goes back to that menu gets to the main menu: after a race, from the names, the
# cars, the courses and the league of a network. The main menu alone still goes there, at 41C5C.
RETURNS = (0x3C09A, 0x3C116, 0x3C501, 0x3C57F, 0x3CDFF, 0x3CE7C, 0x3FA55, 0x3FAD1, 0x4149F, 0x464C5, 0x47386, 0x47F59, 0x49ED0, 0x4A0C4, 0x4A109,
           0x4A369, 0x4A389)
FIRST = 0x40FEB                         # the menu that comes first


class Program:
    def __init__(self, data):
        if hashlib.sha256(data).hexdigest() not in SUPPORTED_EXECUTABLES:
            raise SnapshotError("Another version of the game")
        self.data = bytearray(data)
        self.head = self.word(0x3C)
        self.page = self.word(self.head+0x28)
        table, pages = self.head+self.word(self.head+0x40), self.head+self.word(self.head+0x48)
        self.objects = []                   # address and size, and for each page its place in the file
        for n in range(self.word(self.head+0x44)):
            size, base, _, first, count, _ = struct.unpack_from("<6I", self.data, table+n*24)
            places = []
            for entry in range(pages+(first-1)*4, pages+(first-1+count)*4, 4):
                number, kind = int.from_bytes(self.data[entry:entry+3], "big"), self.data[entry+3]
                places.append(self.word(self.head+0x80)+(number-1)*self.page if number and not kind else None)
            self.objects.append((base, size, places))
        self.addresses = dict(self.read_addresses())

    def word(self, at):
        return struct.unpack_from("<I", self.data, at)[0]

    def read_addresses(self):
        """All places that hold an address: which one, and where the file says so, with the size of that note."""
        owners = {place: (base, n*self.page) for base, _, places in self.objects for n, place in enumerate(places) if place is not None}
        index, records, start = self.head+self.word(self.head+0x68), self.head+self.word(self.head+0x6C), self.word(self.head+0x80)
        for n in range(self.word(self.head+0x14)):
            at, end = records+self.word(index+n*4), records+self.word(index+n*4+4)
            while at < end:
                source, flags = self.data[at:at+2]
                at += 2
                if source & 0x20:           # several places with the same address
                    count, at = self.data[at], at+1
                else:
                    count, single, at = None, struct.unpack_from("<h", self.data, at)[0], at+2
                width = 2 if flags & 0x40 else 1
                target, at = int.from_bytes(self.data[at:at+width], "little"), at+width
                note = None
                if not flags & 3 and source & 15 != 2:
                    width = 4 if flags & 0x10 else 2
                    note, at = (at, width), at+width
                if flags & 4:
                    at += 4 if flags & 0x20 else 2
                offsets = [single] if count is None else struct.unpack_from(f"<{count}h", self.data, at)
                at += 0 if count is None else count*2
                if source & 15 == 7 and note and start+n*self.page in owners:
                    base, page = owners[start+n*self.page]
                    value = self.objects[target-1][0] + int.from_bytes(self.data[note[0]:note[0]+note[1]], "little")
                    for offset in offsets:
                        yield base+page+offset, (value, self.objects[target-1][0], note, len(offsets))

    def place(self, address):
        """Where in the file something from the program is."""
        for base, size, pages in self.objects:
            if base <= address < base+size:
                page, rest = divmod(address-base, self.page)
                if page < len(pages) and pages[page] is not None:
                    return pages[page]+rest
        raise SnapshotError(f"{address:#x} is not in the file")

    def replace(self, address, old, new):
        at = self.place(address)
        if len(old) != len(new) or self.data[at:at+len(old)] != old:
            raise SnapshotError(f"Something else stands at {address:#x}")
        # An address there would be written over the change when the program is loaded.
        if any(source in self.addresses for source in range(address-3, address+len(new))):
            raise SnapshotError(f"There is an address at {address:#x}")
        self.data[at:at+len(new)] = new

    def lead(self, address, old, new):
        """Let the instruction that holds an address there name another one."""
        value, base, (at, width), shared = self.addresses[address]
        if value != old or shared != 1:
            raise SnapshotError(f"Another address stands at {address:#x}")
        self.data[at:at+width] = (new-base).to_bytes(width, "little")


def prepared(original, named):
    """The original begins with a demonstration and its title. This one begins with the main menu, or
    with the name of the player if nobody has chosen one before."""
    program = Program(original)
    for change in CHANGES:
        program.replace(*change)
    for address in RETURNS:
        program.lead(address, MULTIPLAYER, MAIN_MENU)
    program.lead(FIRST, TITLE, MAIN_MENU if named else NAME)
    return bytes(program.data)
