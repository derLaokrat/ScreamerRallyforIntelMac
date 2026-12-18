# SPDX-License-Identifier: GPL-3.0-only
"""Read original S2 and Rally car animation from completed guest snapshots."""
import math
import struct

from original_3dfx import require, rotation

WHEEL_FACES = frozenset(('flx', 'frx', 'blx', 'brx'))
ROOT_SIZE = 0x40
PART_SIZE = 0x20


def car_layout(memory, cars, scene, models):
    """Resolve the original numbered slots once, independently of material order."""
    table = memory.link(scene, 28)
    model_table = memory.pointer(memory.link(models, 4))
    result = {}
    for car in cars:
        address = car['guest_address']
        entry = table + int(car['id'].split(':')[1]) * 28
        require(memory.pointer(entry + 12) == address and memory.pointer(entry + 16) == address + ROOT_SIZE,
                'Unsupported car part table layout')
        model = memory.pointer(model_table + 4 * car['model'])
        count = memory.rd32(model + 0x14)
        require(0 < count <= 13 and memory.readable(address, ROOT_SIZE + count * PART_SIZE),
                'Unbounded original car parts')
        names = []
        for slot in range(count):
            offsets = (memory.rd32(model + 0x18 + level * 0x34 + slot * 4) for level in range(3))
            offset = next((value for value in offsets if value), None)
            name = memory.bytes(model + offset + 0x68, 16).split(b'\0')[0].decode('ascii') if offset else None
            names.append(name)
        result[car['id']] = tuple(names)
    return result


def ranges(cars, layout):
    for car in cars:
        count = len(layout.get(car['id'], ()))
        yield car['guest_address'], ROOT_SIZE + PART_SIZE * count


def field_scroll(value):
    # FNINIT/FIST rounds the X and Z float accumulators to nearest, ties even.
    if not math.isfinite(value) or value < -2147483648 or value >= 2147483648:
        return 0.
    return (round(value) & 255) / 256.


def pose_fields(raw, names):
    """Original part translations and angles are local to the owning root."""
    require(len(raw) == ROOT_SIZE + PART_SIZE * len(names), 'Incomplete car animation data')
    parts = []
    for slot, name in enumerate(names):
        if name is None:
            continue
        values = struct.unpack_from('<6i', raw, ROOT_SIZE + slot * PART_SIZE + 8)
        parts.append({'slot': slot, 'position': list(values[3:]),
                      'rotation': [v for row in rotation(values[:3]) for v in row],
                      'wheel': name in WHEEL_FACES})
    x, _, z, phase = struct.unpack_from('<3fI', raw, 0x30)
    # Rally 824B7 -> 7BB98 -> D5A03 and S2 83EE7 -> 7D5C8 -> D7723:
    # +3C is multiplied by the ENV frame count, then shifted right 16.
    # Before placement, the guest can leave uninitialized words in +3C.
    return {'parts': parts, 'animation': struct.unpack_from('<i', raw, 0x20)[0],
            'reflection_scroll': [field_scroll(x), field_scroll(z)],
            'reflection_phase': phase if phase < 65536 else 0}


def apply_live_fields(item, raw, table, layout):
    names = layout.get(item['id'])
    if not names:
        return
    at = int(item['id'].split(':')[1]) * 28
    name, pointer, slot = struct.unpack_from('<8s8xI4xI', table, at)
    require(pointer == item['guest_address'] + ROOT_SIZE and slot != 0xffffffff and
            name.split(b'\0')[0] == item['name'].encode('ascii'), 'Car part roster changed')
    item.update(pose_fields(raw, names))


def identity(scene):
    """Weather banks must retain the same local slots and wheel identities."""
    return [(root['id'], root['model'], root.get('part_names'),
             [(p['slot'], p['wheel']) for p in root.get('parts', [])])
            for root in scene['dynamic_instances']]
