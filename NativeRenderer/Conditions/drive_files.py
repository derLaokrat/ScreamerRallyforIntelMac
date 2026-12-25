# SPDX-License-Identifier: GPL-3.0-only
"""What a race has to know about a course and the cars, read from the files of the game.

course_files.py makes the picture of a course. This module reads what cars drive on:
the triangles of the road with their kind (asphalt, gravel, snow ...), its borders and
its direction, the line of the computer drivers, the notes of the co-driver and the
cameras beside the course. For the cars it is what they can do, and where their wheels
belong. The game in Rally/ loads both files, course.rally and cars.rally.

The layouts of map and models follow the notes of Rick Barber in ScreamerRally-Recomp
(GPL-3.0), docs/re/native/world.md and extract.md.
"""
from array import array
import json
import math
from pathlib import Path
import re
import struct

from original_3dfx import archive_entry, require

COURSE, CARS = 0x33455352, 0x33475352           # RSE3 and RSG3
CELL, MIDDLE, CELLS = 8192, 0x100000, 256
SEAM = 17                                       # units that a wheel may look beyond a cell
NEIGHBOURS = ((0, 0), (1, 0), (-1, 0), (0, 1), (0, -1), (1, 1), (-1, -1), (1, -1), (-1, 1))   # in this order
NOTHING = (0, 0xFFFFFFFF)
STRIDE = 100.                                   # the line is measured in strides of 25 cm
NAMES = ('Motrail', 'Skendell', 'Kino', 'Sonell', 'Shield')
WHEELS = (('flx', 'fli'), ('blx', 'rli'), ('frx', 'fri'), ('brx', 'rri'))       # with its axle


def table(text, name):
    """The numbers of one list in the game's own text files. Lines with a star are remarks."""
    lines = text[text.index(name):].split('END_LIST')[0].splitlines()[1:]
    return [float(value) for line in lines if not line.lstrip().startswith('*') for value in re.findall(r'[df](-?[\d.]+)', line)]


class Road:
    """The road of one course, cut into the cells of its map."""

    def __init__(self, data, models):
        self.map, self.models = data, models
        size, count = struct.unpack_from('<2I', models)
        require(0 < count <= 4096 and 8+4*count+size == len(models), 'Another bank of models')
        self.bases = [8+4*count+base for base in struct.unpack_from(f'<{count}I', models, 8)]
        self.shapes, self.first = {}, {}
        self.triangles, self.bounds = [], []
        self.pieces, self.borders, self.ways = {}, {}, {}
        for column, row, cell in self.cells():
            pieces, _, ways, borders, _, count, _, way_count, border_count = struct.unpack_from('<9I', data, cell)
            self.pieces[column, row] = [self.piece(pieces+64*n) for n in range(count)]
            self.borders[column, row] = [struct.unpack_from('<f2i', data, borders+28*n) for n in range(border_count)]
            self.ways[column, row] = [struct.unpack_from('<f2i', data, ways+12*n) for n in range(way_count)]

    def cells(self):
        for row, line in enumerate(struct.unpack_from(f'<{CELLS}I', self.map)):
            if line not in NOTHING:
                for column, cell in enumerate(struct.unpack_from(f'<{CELLS}I', self.map, line)):
                    if cell not in NOTHING:
                        yield column, row, cell

    def shape(self, model):
        """The triangles of a piece of road, as it was built."""
        if model not in self.shapes:
            bank, base = self.models, self.bases[model]
            part = base+struct.unpack_from('<I', bank, base+0x18)[0]
            count, corners, order = struct.unpack_from('<I', bank, part+0x14)[0], *struct.unpack_from('<I', bank, part+0x1C), *struct.unpack_from('<I', bank, part+0x28)
            shape = []
            for n in range(count):
                polygon = part+struct.unpack_from('<H', bank, part+order+2*n)[0]
                size = 4 if struct.unpack_from('<h', bank, polygon+6)[0] == 4 else 3
                v = [struct.unpack_from('<3h', bank, base+corners+at) for at in struct.unpack_from(f'<{size}H', bank, polygon+8)]
                shape += [(v[0], v[1], v[2])] + ([(v[0], v[2], v[3])] if size == 4 else [])
            self.shapes[model] = shape
        return self.shapes[model]

    def piece(self, at):
        """One piece where it lies. Two cells can share it. Returns the numbers of its triangles."""
        if at not in self.first:
            model, _, x, y, z, _, turn, _ = struct.unpack_from('<8i', self.map, at)
            kind, = struct.unpack_from('<i', self.map, at+0x3C)
            angle, number, begin = turn*math.pi/1024, len(self.first), len(self.triangles)
            c, s = math.cos(angle), math.sin(angle)
            for corners in self.shape(model):
                placed = [(p[0]*c-p[2]*s+x, p[1]+y, p[2]*c+p[0]*s+z) for p in corners]
                self.triangles.append((placed, kind, number))
                across, along = [p[0] for p in placed], [p[2] for p in placed]
                self.bounds.append((min(across), max(across), min(along), max(along)))
            self.first[at] = range(begin, len(self.triangles))
        return self.first[at]

    def grid(self):
        """For every cell which triangles, borders and ways count there, nearest cells first."""
        order, borders, ways, cells, grid = array('I'), array('f'), array('f'), array('I'), array('i', [-1])*(CELLS*CELLS)
        wanted = sorted({(c+x, r+z) for c, r in self.pieces for x in (-1, 0, 1) for z in (-1, 0, 1)})
        for column, row in wanted:
            if not (0 <= column < CELLS and 0 <= row < CELLS):
                continue
            left, top, before = column*CELL-MIDDLE, row*CELL-MIDDLE, (len(order), len(borders), len(ways))
            right, bottom = left+CELL+SEAM, top+CELL+SEAM
            for x, z in NEIGHBOURS:
                for piece in self.pieces.get((column+x, row+z), ()):
                    for n in piece:
                        low, high, near, far = self.bounds[n]
                        if high >= left and low <= right and far >= top and near <= bottom:
                            order.append(n)
            for one in self.borders.get((column, row), ()):
                borders.extend(one)
            for one in self.ways.get((column, row), ()):
                ways.extend(one)
            if (len(order), len(borders), len(ways)) != before:
                grid[row*CELLS+column] = len(cells)//6
                cells.extend((before[0], len(order)-before[0], before[1]//3, (len(borders)-before[1])//3, before[2]//3, (len(ways)-before[2])//3))
        return order, borders, ways, cells, grid


def nodes(data):
    """The first way of a file of ways: a flag, a place, an arrow, the next node, two handles, a height, a distance."""
    count = struct.unpack_from('<I', data)[0]
    require(0 < count < 4096 and len(data) >= 8+56*count, 'A course without a way')
    return [struct.unpack_from('<14i', data, 8+56*n) for n in range(count)]


def distances(line):
    """How far it is from the first node to the end of each part, in strides along the curve."""
    size, found = len(line), [0]*len(line)
    node, half, t, place, gone = 0, 0, 0., (0, 0), 0.

    def handles():
        a, b = line[node], line[line[node][4]]
        return (a[5:7], a[8:10], b[5:7]) if half == 0 else (a[8:10], b[5:7], b[8:10])

    def point():
        a, b, c = handles()
        last, first = t*t/2, (1-t)*(1-t)/2
        return tuple(a[k]*first+b[k]*(1-first-last)+c[k]*last for k in (0, 1))

    while True:
        before, stride = node, STRIDE
        while True:
            a, b, c = handles()
            speed = math.hypot(*(((a[k]-2*b[k]+c[k])*t+b[k])-a[k] for k in (0, 1))) or 1.
            t += stride/speed
            if t < 1:
                break
            t, half = 0., 1-half
            if half == 0:
                node = line[node][4]
            here = point()
            stride -= math.dist(here, place)
            place = tuple(math.trunc(value) for value in here)
        place = tuple(math.trunc(value) for value in point())
        gone += STRIDE
        if node != before:
            found[before] = int(gone)
            if node == 0:
                return found
        require(gone < 1e8, 'A way without an end')


def write(path, code, *lists):
    """Each list has its length in front of it."""
    with Path(path).open('wb') as file:
        file.write(struct.pack('<I', code[0]) + b''.join(struct.pack('<I', value) for value in code[1:]))
        for count, data in lists:
            file.write(struct.pack('<I', count) + bytes(data))


def export_drive(game_root, track, output):
    """The course as a car feels it."""
    root, name = Path(game_root), f'MAP{track+1}'
    archive = root/f'DATA/{name}.DAT'
    road = Road(*(archive_entry(root/f'GFX/{name}2.DAT', name+part)[0] for part in ('H.MMP', 'H.UNR')))
    text = archive_entry(archive, name+'DAT.DTR')[0].decode('latin-1')
    facts = table(text, 'TRACK_DATA')           # depth, two backgrounds, two colours of dust, then what is of use here
    require(len(facts) == 14+6*9, 'Other data of a course than expected')
    pressures, known = facts[11:14], {int(facts[at]): facts[at:at+9] for at in range(14, 14+6*9, 9) if facts[at] >= 0}
    kinds = b''.join(struct.pack('<3f6i', *known[n][1:4], *map(int, known[n][4:9]), 0) if n in known else bytes(36) for n in range(max(known)+1))
    line, notes = nodes(archive_entry(archive, name+'OPP.SPL')[0]), nodes(archive_entry(archive, name+'DIR.SPL')[0])
    require([node[4] for node in line] == [*range(1, len(line)), 0], 'A way that is not a round')
    bends = array('f', [value for node, far in zip(line, distances(line)) for value in (*node[5:7], *node[8:10], node[3], far)])
    cameras = archive_entry(archive, f'CAMERAS{track+1}.MCM')[0]
    stands = struct.unpack_from('<I', cameras)[0]
    order, borders, ways, cells, grid = road.grid()
    faces = b''.join(struct.pack('<9f2i', *(p[axis] for axis in range(3) for p in corners), kind, number) for corners, kind, number in road.triangles)
    views = [struct.unpack_from('<3i3fif', cameras, 4+32*n) for n in range(stands)]
    write(Path(output)/'course.rally', (COURSE, track), (3, struct.pack('<3i', *map(int, pressures))), (max(known)+1, kinds), (len(road.triangles), faces),
          (len(order), order.tobytes()), (len(borders)//3, borders.tobytes()), (len(ways)//3, ways.tobytes()), (len(cells)//6, cells.tobytes()), (len(grid), grid.tobytes()),
          (1, struct.pack('<3f', line[0][1], 0, line[0][2])), (len(bends)//6, bends.tobytes()),
          (len(notes), b''.join(struct.pack('<2fi', *node[1:4]) for node in notes)), (stands, b''.join(struct.pack('<6fif', *view) for view in views)))


def how_hard(skills, distance, damages):
    """What the opponents hold back at each of the three levels, how they keep their distance, and what a blow breaks."""
    return struct.pack('<27f', *skills, *distance, *damages)


def export_cars(game_root, models):
    """What the five cars can do, with the places of their wheels. `models`: the folder cars of the library."""
    text = archive_entry(Path(game_root)/'DATA/GAME.DAT', 'CARS.DTR')[0].decode('latin-1')
    facts = table(text, 'CAR_PARAMS')
    size = len(facts)//20
    require(len(facts) == 20*22, 'Other data of the cars than expected')
    records = b''
    for car, name in enumerate(NAMES):
        top, rpm, _, gears, steer, _, grip, *rest = facts[22*car:22*car+22]
        cornering, drive, straighten, (stiffness, height, reach), eye = rest[:4], rest[4:8], rest[8], rest[10:13], rest[13:15]
        require(height == reach, 'A spring of another kind')
        model = json.loads((Path(models)/f'{car}-0/model.json').read_text())
        places = {model['part_names'][part['slot']]: (part['slot'], part['position']) for part in model['places']}
        body = [place for part, place in places.items() if part not in sum(WHEELS, ())]
        require(len(body) <= 6, 'A car of too many parts')
        body += [(-1, (0, 0, 0))]*(6-len(body))
        records += (name.encode().ljust(16, b'\0') + struct.pack('<16f', top, rpm, steer, grip, straighten, height, *eye, *cornering, *drive)
                    + b''.join(struct.pack('<3f', *places[wheel][1]) for wheel, _ in WHEELS) + struct.pack('<2i', int(gears), int(stiffness))
                    + struct.pack('<4i', *(places[wheel][0] for wheel, _ in WHEELS)) + struct.pack('<4i', *(places[axle][0] for _, axle in WHEELS))
                    + struct.pack('<6i', *(slot for slot, _ in body)) + b''.join(struct.pack('<3f', *place) for _, place in body))
    rules = archive_entry(Path(game_root)/'DATA/GAME.DAT', 'MISC.DTR')[0].decode('latin-1')
    lists = [table(rules, name) for name in ('SKILLS', 'DISTANCER', 'DAMAGES')]
    require([len(numbers) for numbers in lists] == [21, 3, 3], 'Other rules of the game than expected')
    write(Path(models)/'cars.rally', (CARS,), (len(NAMES), records + how_hard(*lists)))
