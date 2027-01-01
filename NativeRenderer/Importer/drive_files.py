# SPDX-License-Identifier: GPL-3.0-only
"""What a race has to know about a course and the cars, read from the files of the game.

course_files.py makes the picture of a course. This module reads what cars drive on:
the pieces of the road with their kind (asphalt, gravel, snow ...) and its color, its borders and
its direction, the line of the computer drivers, the notes of the co-driver and the
cameras beside the course. For the cars it is what they can do, and where their wheels
belong. The game in Rally/ loads both files, course.rally and cars.rally.

The layouts of map and models follow the notes of Rick Barber in ScreamerRally-Recomp
(GPL-3.0), docs/re/native/world.md and extract.md.
"""
from array import array
from collections import defaultdict
import json
import math
from pathlib import Path
import re
import struct

from course_files import Ground, of_the_road
from original_3dfx import archive_entry, require

COURSE, CARS = 0x34455352, 0x33475352           # RSE4 and RSG3
CELL, MIDDLE, CELLS = 8192, 0x100000, 256
NOTHING = (0, 0xFFFFFFFF)
STRIDE = 100.                                   # the line is measured in strides of 25 cm
NAMES = ('Motrail', 'Skendell', 'Kino', 'Sonell', 'Shield')
WHEELS = (('flx', 'fli'), ('blx', 'rli'), ('frx', 'fri'), ('brx', 'rri'))       # with its axle


def table(text, name):
    """The numbers of one list in the game's own text files. Lines with a star are remarks."""
    lines = text[text.index(name):].split('END_LIST')[0].splitlines()[1:]
    return [float(value) for line in lines if not line.lstrip().startswith('*') for value in re.findall(r'[df](-?[\d.]+)', line)]


class Road:
    """A road that is laid out of pieces, as a toy track is, with its borders and its direction, cell by cell of the map."""

    def __init__(self):
        self.shapes, self.faces, self.pieces, self.cells = array('i'), array('i'), array('i'), array('I')
        self.borders, self.ways, self.grid = array('f'), array('f'), array('i', [-1])*(CELLS*CELLS)

    def shape(self, circle, faces):
        """What many pieces can have in common: a circle around it (radius, x, z) and its faces with three or four corners.
        Four of them make two triangles. Returns the number of the shape."""
        self.shapes.extend((*circle, len(self.faces)//13, len(faces)))
        for corners in faces:
            places = [*corners, (0, 0, 0)][:4]
            self.faces.extend((len(corners), *(place[axis] for axis in range(3) for place in places)))
        return len(self.shapes)//5-1

    def cell(self, row, column, pieces, borders, ways):
        """Pieces: shape, x, y, z, turn, kind. Borders and ways: direction, x, z."""
        self.grid[row*CELLS+column] = len(self.cells)//6
        self.cells.extend((len(self.pieces)//6, len(pieces), len(self.borders)//3, len(borders), len(self.ways)//3, len(ways)))
        for data, ones in (self.pieces, pieces), (self.borders, borders), (self.ways, ways):
            for one in ones:
                data.extend(one)

    def lists(self):
        return [(len(data)//size, data.tobytes()) for data, size in ((self.shapes, 5), (self.faces, 13), (self.pieces, 6), (self.borders, 3), (self.ways, 3), (self.cells, 6), (self.grid, 1))]


def read_road(data, models):
    """The road of one course, from its map and the bank of its models."""
    size, count = struct.unpack_from('<2I', models)
    require(0 < count <= 4096 and 8+4*count+size == len(models), 'Another bank of models')
    bases = [8+4*count+base for base in struct.unpack_from(f'<{count}I', models, 8)]
    road, known = Road(), {}

    def shape(model):
        if model not in known:
            base = bases[model]
            part = base+struct.unpack_from('<I', models, base+0x18)[0]
            radius, x, _, z = struct.unpack_from('<i3h', models, part)
            count, corners, order = (struct.unpack_from('<I', models, part+at)[0] for at in (0x14, 0x1C, 0x28))
            faces = []
            for n in range(count):
                polygon = part+struct.unpack_from('<H', models, part+order+2*n)[0]
                size = 4 if struct.unpack_from('<h', models, polygon+6)[0] == 4 else 3
                faces.append([struct.unpack_from('<3h', models, base+corners+at) for at in struct.unpack_from(f'<{size}H', models, polygon+8)])
            known[model] = road.shape((radius, x, z), faces)
        return known[model]

    def piece(at):
        model, _, x, y, z, _, turn, *_, kind = struct.unpack_from('<16i', data, at)
        return shape(model), x, y, z, turn, kind

    for row, line in enumerate(struct.unpack_from(f'<{CELLS}I', data)):
        for column, cell in enumerate(struct.unpack_from(f'<{CELLS}I', data, line) if line not in NOTHING else ()):
            if cell not in NOTHING:
                pieces, _, ways, borders, _, count, _, way_count, border_count = struct.unpack_from('<9I', data, cell)
                road.cell(row, column, [piece(pieces+64*n) for n in range(count)],
                          [struct.unpack_from('<f2i', data, borders+28*n) for n in range(border_count)],
                          [struct.unpack_from('<f2i', data, ways+12*n) for n in range(way_count)])
    return road


def ground_colors(road, folder):
    """The color in which each kind of road is drawn, 0xRRGGBB. Its dust has it, too."""
    scene, vertices, indices = json.loads((folder/'scene.json').read_text()), array('f'), array('I')
    vertices.frombytes((folder/'vertices.bin').read_bytes())
    indices.frombytes((folder/'indices.bin').read_bytes())
    drawn = Ground(vertices, ((*indices[at:at+3], scene['textures'][batch['texture']]['color'])
                              for batch in scene['batches'] if of_the_road(batch) and batch['texture'] is not None
                              for at in range(batch['first_index'], batch['first_index']+batch['index_count'], 3)))
    found = defaultdict(list)
    for at in range(0, len(road.pieces), 6):
        shape, x, y, z, turn, kind = road.pieces[at:at+6]
        first, count = road.shapes[5*shape+3:5*shape+5]
        cosine, sine = math.cos(turn/1024*math.pi), math.sin(turn/1024*math.pi)
        for face in range(first, first+count):
            corners, *places = road.faces[13*face:13*face+13]
            across, up, along = (sum(places[4*axis:4*axis+corners])/corners for axis in range(3))
            # What lies there is the surface at its height, not the bridge above it.
            near = min(drawn.at(x+across*cosine-along*sine, z+along*cosine+across*sine), key=lambda one: abs(one[0]-y-up), default=None)
            if near:
                found[kind].append(near[1])
    return {kind: sum(round(sum(color[part] for color in colors)/len(colors)) << shift for part, shift in enumerate((16, 8, 0))) for kind, colors in found.items()}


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
    road = read_road(*(archive_entry(root/f'GFX/{name}2.DAT', name+part)[0] for part in ('H.MMP', 'H.UNR')))
    text = archive_entry(archive, name+'DAT.DTR')[0].decode('latin-1')
    facts = table(text, 'TRACK_DATA')           # depth, two backgrounds, two colors of dust, then what is of use here
    require(len(facts) == 14+6*9, 'Other data of a course than expected')
    pressures, known, colors = facts[11:14], {int(facts[at]): facts[at:at+9] for at in range(14, 14+6*9, 9) if facts[at] >= 0}, ground_colors(road, Path(output))
    kinds = b''.join(struct.pack('<3f5iI', *known[n][1:4], *map(int, known[n][4:9]), colors.get(n, 0)) if n in known else bytes(36) for n in range(max(known)+1))
    line, notes = nodes(archive_entry(archive, name+'OPP.SPL')[0]), nodes(archive_entry(archive, name+'DIR.SPL')[0])
    require([node[4] for node in line] == [*range(1, len(line)), 0], 'A way that is not a round')
    bends = array('f', [value for node, far in zip(line, distances(line)) for value in (*node[5:7], *node[8:10], node[3], far)])
    cameras = archive_entry(archive, f'CAMERAS{track+1}.MCM')[0]
    stands = struct.unpack_from('<I', cameras)[0]
    views = [struct.unpack_from('<3i3fif', cameras, 4+32*n) for n in range(stands)]
    write(Path(output)/'course.rally', (COURSE, track), (3, struct.pack('<3i', *map(int, pressures))), (max(known)+1, kinds), *road.lists(),
          (1, struct.pack('<3f', line[0][1], 0, line[0][2])), (len(bends)//6, bends.tobytes()),
          (len(notes), b''.join(struct.pack('<2fi', *node[1:4]) for node in notes)), (stands, b''.join(struct.pack('<6fif', *view) for view in views)))


def paint_grounds(course, colors):
    """The same course file for other looks: {kind of road: 0xRRGGBB}. Dust has the color of its ground."""
    course, first = bytearray(course), 28        # behind the number, the tyres and how many kinds there are
    for kind, color in colors.items():
        require(0 <= kind < struct.unpack_from('<I', course, first-4)[0], 'A kind of road that the course does not have')
        struct.pack_into('<I', course, first+36*kind+32, color)
    return bytes(course)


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
