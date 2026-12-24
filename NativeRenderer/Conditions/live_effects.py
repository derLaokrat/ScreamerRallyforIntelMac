# SPDX-License-Identifier: GPL-3.0-only
"""Read the non-car scene slots from one completed Screamer 2/Rally frame.

The scene directory is the pool, not a draw list. Each directory entry's last
word indexes the adjacent render list. Its bit 30 disables that instance, e.g.
between smoke emissions. Only addresses verified at capture enter the read plan.
"""
from dataclasses import dataclass
import struct

from original_3dfx import rotation, transform


# (scene directory, model table pointer). The preceding 250 dwords hold
# render-list pointers at Rally 12F478 / S2 13DACC. See Rick Barber's
# docs/re/native/dynamics.md for the Rally layout and per-part transform.
LINKS = {'rally': (0x12F860, 0x147390), 'screamer2': (0x13DEB4, 0x154760)}
LIST_BYTES = 250 * 4
ENTRY = struct.Struct('<8s4xII4xI')
ROOT = struct.Struct('<II7i')
PART = struct.Struct('<8x6i')


class EffectsSceneChanged(ValueError):
    """The effect roster or an instance's backing storage needs recapture."""


def guard(condition):
    if not condition:
        raise EffectsSceneChanged('Original effect table or part layout changed')


def effect_kind(name):
    if name.startswith(('asmoke', 'a2smoke')):
        return 'smoke'
    if name.startswith(('aztri', 'az1tri')):
        return 'mark'
    if name.startswith('ashadow'):
        return 'shadow'
    if name.startswith(('a1birds', 'a2birds')):
        return 'bird'
    return 'prop'


@dataclass(frozen=True)
class Effect:
    index: int
    entry: tuple
    address: int
    name: str
    model: int
    billboard: bool
    slots: tuple

    def identifier(self, slot):
        return f'fx:{self.index}:{slot}'

    def poses(self, raw, offset):
        model, flags, x, y, z, ax, ay, az, animation = ROOT.unpack_from(raw, offset)
        guard(model == self.model and bool(flags & 0x8000) == self.billboard)
        angles = [ax & 2047, ay & 2047, az & 2047]
        root = rotation(angles)
        for slot in self.slots:
            part = PART.unpack_from(raw, offset + 0x40 + slot * PART.size)
            local = rotation(part[:3])
            pose = {'id': self.identifier(slot), 'model': model, 'animation': animation,
                    'position': transform(root, (x, y, z), part[3:]),
                    'rotation': [sum(root[i][k] * local[k][j] for k in range(3))
                                 for i in range(3) for j in range(3)]}
            if self.billboard:
                pose['billboard_angles'] = angles
            yield pose


class LiveEffects:
    def __init__(self, capture, game):
        directory, models = LINKS[game]
        self.table = capture.link(directory - LIST_BYTES, LIST_BYTES + ENTRY.size)
        model_table = capture.pointer(capture.link(models, 4))
        windows = []
        occupied = set()
        self.effects = []
        self.shadows = {}
        for index in range(LIST_BYTES // 4):
            address = self.table + LIST_BYTES + index * ENTRY.size
            entry = ENTRY.unpack(capture.bytes(address, ENTRY.size))
            name, ptr, parts, list_index = entry
            if list_index == 0xffffffff:
                break
            name = name.partition(b'\0')[0].decode('ascii', 'replace').lower()
            if name.startswith('auto') or not name or not ptr:
                continue
            guard(list_index < LIST_BYTES // 4 and list_index not in occupied)
            occupied.add(list_index)
            tagged = capture.rd32(self.table + 4 * list_index)
            guard(tagged & 0x3fffffff == ptr and parts == ptr + 0x40)
            ptr = capture.translate_pointer(ptr)
            guard(ptr >= 0x1000)
            model = capture.rd32(ptr)
            guard(model < 4096)
            location = capture.pointer(model_table + 4 * model)
            guard(location >= 0x1000)
            count = capture.rd32(location + 0x14)
            end = ptr + 0x40 + count * PART.size
            guard(1 <= count <= 13 and capture.readable(ptr, end - ptr))
            slots = tuple(slot for slot in range(count)
                          if any(capture.rd32(location + 0x18 + lod * 0x34 + 4 * slot)
                                 for lod in range(3)))
            if not slots:
                continue
            effect = Effect(index, entry, ptr, name, model, bool(capture.rd32(ptr + 4) & 0x8000), slots)
            self.effects.append(effect)
            if effect_kind(name) == 'shadow':
                self.shadows[index] = [effect.identifier(slot) for slot in slots]
            windows.append((ptr, end, effect))
        else:
            raise EffectsSceneChanged('Unterminated original effect table')

        # S2 may allocate one small instance per page. Merge nearby windows
        # within the engine's 64-range limit, leaving room for camera and cars.
        self.blocks = []
        for ptr, end, effect in sorted(windows, key=lambda w: w[0]):
            if self.blocks and ptr <= self.blocks[-1][1] + 4096:
                block = self.blocks[-1]
                block[1] = max(block[1], end)
            else:
                block = [ptr, end, []]
                self.blocks.append(block)
            block[2].append((ptr - block[0], effect))
        self.size = LIST_BYTES + ENTRY.size * (index + 1)
        guard(capture.link(directory - LIST_BYTES, self.size) == self.table)
        guard(len(self.blocks) <= 15 and sum(end - start for start, end, _ in self.blocks) <= 1024**2)
        guard(sum(len(item.slots) for item in self.effects) <= 384)

    def ranges(self):
        if not self.effects:
            return []
        return [(self.table, self.size)] + [(start, end - start) for start, end, _ in self.blocks]

    def switched_off(self, data, cars):
        """Those of the cars that the original leaves out of its render list."""
        if not self.effects:
            return []
        table = data.get(self.table, b'')
        guard(len(table) == self.size)
        result = []
        for car in cars:
            index = int(car['id'].split(':')[1])
            guard(LIST_BYTES + (index + 1) * ENTRY.size <= self.size)
            place = ENTRY.unpack_from(table, LIST_BYTES + index * ENTRY.size)[3]
            guard(place < LIST_BYTES // 4)
            if struct.unpack_from('<I', table, 4 * place)[0] & 0x40000000:
                result.append(car['id'])
        return result

    def poses(self, data):
        if not self.effects:
            return []
        table = data.get(self.table, b'')
        guard(len(table) == self.size and ENTRY.unpack_from(table, self.size - ENTRY.size)[3] == 0xffffffff)
        result = []
        for start, end, entries in self.blocks:
            raw = data.get(start, b'')
            guard(len(raw) == end - start)
            for offset, effect in entries:
                entry = ENTRY.unpack_from(table, LIST_BYTES + effect.index * ENTRY.size)
                guard(entry == effect.entry)
                tagged = struct.unpack_from('<I', table, 4 * entry[3])[0]
                guard(tagged & 0x3fffffff == entry[1])
                if not tagged & 0x40000000:
                    result.extend(effect.poses(raw, offset))
        return result
