#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check on a GPU what Rally's models expect of the drawing order.

The original painted without a depth buffer: a car over the road its tires
stand in, the body over the wheels, and the paint of a window over its
reflection. An authored car with the same quirks is rendered from several sides,
with and without the layer in question, and the pictures are compared. A wall
right beside the camera has to reach the edge of a wide picture. A second part
checks that the painted panoramas meet the ground of the original backdrop,
a third one that the app's own instruments show the values of a race, the next
one that a car with flat wheels gets round ones, with wells around them, and a
last one that a private pack can bring larger pictures. No game data is involved.
Needs a Mac with a Metal device, but no window.
"""
import argparse
import json
from pathlib import Path
import math
import platform
import shutil
import subprocess

from live_fixture import IDENTITY, MAIN, Mesh, camera, china_digest, png

TESTS = Path(__file__).resolve().parent
NATIVE = TESTS.parents[1]
WIDTH, HEIGHT = 1280, 720
SUNK = 45  # how deep the tires stand in the road
TINT, OPACITY = (20, 40, 60), 150
PARTS = [('body', (0, 0, 0)), ('hatch', (0, 0, 0)), ('fli', (300, 110, -340)), ('fri', (-300, 110, -340)),
         ('rli', (300, 110, 360)), ('rri', (-300, 110, 360))]
# Seen from outside, starting at the upper left. One corner of each pane is
# bent, so that the two layers split it into different triangles.
PANES = {'windshield': (0, [(200, 400, -180), (-200, 400, -215), (-220, 250, -380), (220, 250, -380)]),
         'right': (0, [(215, 400, 250), (215, 400, -150), (255, 250, -250), (235, 250, 300)]),
         'left': (0, [(-215, 400, -150), (-215, 400, 250), (-235, 250, 300), (-255, 250, -250)]),
         'rear': (1, [(-200, 400, 280), (200, 400, 315), (220, 250, 430), (-220, 250, 430)])}
VIEWS = {'behind': (150, 420, 1500), 'far': (500, 500, 4200), 'front': (-350, 380, -1400), 'side': (1500, 350, 500),
         'flat': (700, 300, 2600), 'above': (-900, 600, -900)}
SKY, GROUND = (80, 120, 230), (40, 150, 40)
# Digests of the road and of the fence beside it, for two courses.
ENLARGED, UNFIT = ('e' * 64, 'c' * 64), ('f' * 64, 'd' * 64)
HOT, BLUE, LEAF = (255, 74, 36), (92, 150, 255), (126, 205, 112)
RACE = {'lap': 2, 'laps': 3, 'cars': 6, 'place': 4, 'lap_time': 41.264, 'total_time': 113.58, 'best_lap': 72.316, 'best_total': None,
        'speed_kmh': 154.2, 'engine': .74, 'gear': 3, 'sectors': None, 'leader': 'scene:157', 'replay': False,
        'course': [{'share': share, 'own': own == 2} for own, share in enumerate((.1, .3, .25, .6, .5, .42))],
        'messages': {'countdown': None, 'turn': None, 'gap': None, 'new_best_lap': False, 'wrong_way': False}}
RACES = {'race': {}, 'messages': {'engine': .93, 'place': 1, 'messages': {'countdown': None, 'turn': 3, 'gap': -2.48, 'new_best_lap': True, 'wrong_way': True}},
         'clock': {'place': None, 'cars': 1, 'course': [], 'leader': None, 'sectors': [{'time': 12.31, 'best': 12.5}, {'time': None, 'best': 14.98}]*2,
                   'messages': {'countdown': 2, 'turn': 4, 'gap': 1.36, 'new_best_lap': False, 'wrong_way': False}},
         'camera': {'camera': 'External', 'instruments': False}}
QUIET = {'countdown': None, 'turn': None, 'gap': None, 'new_best_lap': False, 'wrong_way': False}
DUEL = [RACE | {'cars': 2, 'place': 1, 'player': 1, 'name': 'MIL', 'finished': None, 'leader': None, 'messages': QUIET | {'gap': -2.48},
                'course': [{'share': .42, 'own': True, 'player': 1}, {'share': .3, 'own': False, 'player': 2}]},
        RACE | {'cars': 2, 'place': 2, 'player': 2, 'name': 'ABC', 'finished': None, 'leader': 'scene:157', 'messages': QUIET | {'gap': 2.48}, 'engine': .4,
                'course': [{'share': .42, 'own': False, 'player': 1}, {'share': .3, 'own': True, 'player': 2}]}]
DUELS = {'race': DUEL, 'arrived': [DUEL[0] | {'finished': 1}, DUEL[1]]}


def world(folder, title='Screamer Rally: captured original track', track=1, road=0, half=6000, obstacles=False, paved=False, wall=False, picture=None, fence=None):
    """A road, lowered on demand, and things that have to stay in front of the car."""
    mesh = Mesh()
    # Only a course with a picture to repaint gets a painted panorama.
    paving = mesh.texture(folder, 'textures/road.png', (64, 64), lambda x, y: (115, 115, 115, 255),
                          china_digest('Road') if track == 2 else picture) if paved else -1
    mesh.quad([(-half, road, 9000), (half, road, 9000), (half, road, -9000), (-half, road, -9000)], color=(1, 1, 1, 1) if paved else (.45, .45, .45, 1))
    mesh.batch(0, texture=paving)
    if obstacles:
        first = len(mesh.indices)
        mesh.box((-320, 400, 900), (600, 800, 100), (0, 0, .8, 1))
        mesh.batch(first)
        first = len(mesh.indices)
        for near, far in (((0, 1200), (260, 1000)), ((260, 1000), (0, 800))):
            mesh.quad([(0, near[0], near[1]), (700, near[0], near[1]), (700, far[0], far[1]), (0, far[0], far[1])], color=(.7, .5, .15, 1))
        mesh.batch(first)
    if fence:       # a picture with an outline, solid in its left half
        net = mesh.texture(folder, 'textures/fence.png', (64, 64), lambda x, y: (60, 60, 200, 255 if x < 32 else 0), fence, straight=True)
        first = len(mesh.indices)
        mesh.quad([(-1600, 0, 0), (-1100, 0, 0), (-1100, 500, 0), (-1600, 500, 0)], (0, 0, 1))
        mesh.batch(first, texture=net, alpha_test=True)
    if wall:
        first = len(mesh.indices)
        mesh.box((1700, 500, 0), (100, 2000, 18000), (0, 0, .8, 1))
        mesh.batch(first)
    mesh.write(folder, title, cull_back_faces=True, sky={'source': 'original-owned-Rally-DAT-BCK-low16', 'track_id': track})


def car(folder, reflection=True, tint=True, wheels=True):
    mesh, name = Mesh(), 'scene:157'
    shine = mesh.texture(folder, 'car-0/environment/textures/sky.png', (64, 64), lambda x, y: (0, 200, 200, 255))
    pane = mesh.texture(folder, 'car-0/textures/pane.png', (16, 16), lambda x, y: (*TINT, OPACITY), straight=True)
    def part(slot, build, **fields):
        first = len(mesh.indices)
        build()
        mesh.batch(first, instance_id=name, part_slot=slot, **fields)
    part(0, lambda: mesh.box((0, 150, 0), (520, 180, 1000), (.8, 0, 0, 1)), source_material_type=128)
    part(0, lambda: mesh.box((0, 325, 50), (400, 150, 420), (.8, 0, 0, 1)), source_material_type=128)
    for slot in range(2, 6 if wheels else 2):
        part(slot, lambda: mesh.box((0, 0, 0), (90, 220, 220), (0, .7, 0, 1)), source_material_type=128)
    for kind, wanted in (('reflection', reflection), ('tint', tint)):
        for side, (slot, corners) in PANES.items():
            if not wanted:
                continue
            # The game's world is left-handed, so its pictures mirror these
            # corners. Front faces have to be clockwise on the screen.
            corners = corners[::-1]
            if kind == 'reflection':
                # All reflections belong to the body, also that of the hatch.
                part(0, lambda: mesh.quad(corners, (0, 0, 1)), texture=shine, source_material_type=160, double_sided=False,
                     texgen='original-reflection', reflection_textures=[shine])
            else:
                if side == 'right':  # an original pane can lie entirely behind its reflection
                    corners = [(x - 12, y, z) for x, y, z in corners]
                part(slot, lambda: mesh.quad(corners[1:] + corners[:1], (0, 0, 1)), texture=pane, blend=True, blend_mode='alpha',
                     source_material_type=256, double_sided=False)
    instance = {'id': name, 'name': 'auto1', 'model': 1590, 'position': [0, 0, 0], 'rotation': IDENTITY,
                'part_names': [part[0] for part in PARTS], 'parts': placements()}
    mesh.write(folder, 'Screamer Rally: original Day cars', dynamic_instances=[instance], statistics={'car_instances': 1})


def placements(parts=PARTS):
    return [{'slot': slot, 'position': list(at), 'rotation': IDENTITY, 'wheel': False} for slot, (_, at) in enumerate(parts)]


# Like the cars of the game: flanks with openings cut out by their picture, and
# for each wheel a plain block and a flat disc.
AXLES = {'fli': (214, 103, -340), 'fri': (-214, 103, -340), 'rli': (214, 103, 360), 'rri': (-214, 103, 360)}
WHEELED = [(name, (0, 0, 0)) for name in ('MV_mauto', 'fauto', 'rauto', 'fai')] + [
    (part, at) for name, at in AXLES.items() for part in (name, {'fli': 'flx', 'fri': 'frx', 'rli': 'blx', 'rri': 'brx'}[name])]


def wheeled_car(folder):
    mesh, name, opening = Mesh(), 'scene:157', 120
    def paint(x, y):
        z, height = (x + .5) / 256 * 1060 - 520, 300 - (y + .5) / 64 * 260
        return 30, 60, 200, 0 if any(math.hypot(z - at[2], height - at[1]) < opening for at in AXLES.values()) else 255
    def disc(x, y):
        r = math.hypot((x + .5) / 32 - 1, (y + .5) / 32 - 1)
        return *([51] * 3 if r > .78 else [204] * 3), 255 if r < 1 else 0
    side, wheel = mesh.texture(folder, 'car-0/textures/side.png', (256, 64), paint), mesh.texture(folder, 'car-0/textures/wheel.png', (64, 64), disc)
    def piece(slot, corners, color=(.8, 0, 0, 1), uv=((0, 1), (1, 1), (1, 0), (0, 0)), **fields):
        first = len(mesh.indices)
        for four in corners:
            mesh.quad(four, uv=uv, color=color)
        mesh.batch(first, instance_id=name, part_slot=slot, **{'double_sided': False, **fields})
    for sign in (1, -1):
        for slot, z0, z1 in ((1, -520, -160), (0, -160, 200), (2, 200, 540)):
            u0, u1 = (z0 + 520) / 1060, (z1 + 520) / 1060
            corners, uv = [(sign * 260, 40, z0), (sign * 260, 300, z0), (sign * 260, 300, z1), (sign * 260, 40, z1)], [(u0, 1), (u0, 0), (u1, 0), (u1, 1)]
            piece(slot, [corners[::sign]], (1, 1, 1, 1), uv[::sign], texture=side, alpha_test=True, source_material_type=64)
    for slot, z0, z1 in ((1, -520, -160), (0, -160, 200), (2, 200, 540)):
        piece(slot, [[(-260, 300, z0), (-260, 300, z1), (260, 300, z1), (260, 300, z0)]])
    # Nobody may look through an opening and see the other walls from inside.
    piece(1, [[(-260, 40, -520), (-260, 300, -520), (260, 300, -520), (260, 40, -520)]])
    piece(2, [[(260, 40, 540), (260, 300, 540), (-260, 300, 540), (-260, 40, 540)]])
    piece(3, [[(-120, 60, -200), (-120, 60, 200), (120, 60, 200), (120, 60, -200)]], double_sided=True, source_material_type=128)
    for slot, (part, at) in enumerate(WHEELED):
        x = 70 if at[0] > 0 else -70
        square = [(x, -103, -103), (x, 103, -103), (x, 103, 103), (x, -103, 103)][::1 if x > 0 else -1]
        if part in AXLES:
            piece(slot, [[(x, -103, z), (x, 103, z), (0, 103, z), (0, -103, z)] for z in (-103, 103)], (.2, .2, .2, 1), double_sided=True, source_material_type=128)
        elif slot > 3:
            piece(slot, [square], (1, 1, 1, 1), texture=wheel, alpha_test=True, source_material_type=64)
    instance = {'id': name, 'name': 'auto1', 'model': 1590, 'position': [0, 0, 0], 'rotation': IDENTITY,
                'part_names': [part for part, _ in WHEELED], 'parts': placements(WHEELED)}
    mesh.write(folder, 'Screamer Rally: six captured original car meshes', dynamic_instances=[instance], statistics={'car_instances': 1})


def look(eye, target):
    x, y, z = (b - a for a, b in zip(eye, target))
    return camera(eye, math.atan2(x, -z), math.atan2(y, math.hypot(x, z)), MAIN)


def project(view, point):
    """Where the renderer puts a point of the world, in pixels."""
    d = [a - b for a, b in zip(point, view['position'])]
    right, down, forward = (sum(m * v for m, v in zip(view['rotation'][3 * n:3 * n + 3], d)) for n in range(3))
    lens = view['projection']
    k = HEIGHT / lens['height']
    return (WIDTH / 2 + ((lens['cx'] - 320) + lens['fx'] * right / forward) * k, (lens['cy'] + lens['fy'] * down / forward) * k)


def fixture(folder, assets, world_name, car_name, view, sky=None, shown=True, race=None, parts=PARTS):
    """The state the live bridge would publish for this one picture."""
    folder.mkdir(parents=True)
    (folder / 'original.bgra').write_bytes(bytes(640 * 480 * 4))
    (folder / 'hud.bgra').write_bytes(bytes(640 * 4))
    state = {'schema': 'screamer-live/v1', 'profile': 'screamerrally-3dfx-v1', 'epoch': 'layers', 'seq': 1,
             'sample_monotonic_ns': 10**9, 'published_monotonic_ns': 10**9, 'physics_period_ms': 30, 'status': 'race', 'mode': 'race',
             'running': True, 'is_attract': False, 'is_split_screen': False, 'race_flags': 1, 'camera_mode': 2,
             'scene_epoch': 'layers', 'cull_back_faces': True, 'animation_clock': 0, 'test_wide': True,
             'hidden_instance_ids': [] if shown else ['scene:157'], 'camera': view,
             'sky': {'enabled': bool(sky), 'kind': 'rally', 'ground_rgb': GROUND, 'flat_rgb': [0, 0, 0]},
             'instances': [{'id': 'scene:157', 'name': 'auto1', 'model': 1590, 'position': [0, -SUNK, 0], 'rotation': IDENTITY,
                            'animation': 0, 'parts': placements(parts), 'reflection_scroll': [0, 0], 'reflection_phase': 0}],
             'assets': {'epoch': 'layers', 'world_scene': str(assets / world_name / 'scene.json'),
                        'cars_scene': str(assets / car_name / 'scene.json'), **({'sky_texture': str(sky)} if sky else {})},
             'framebuffer': {'width': 640, 'height': 480, 'stride': 2560, 'format': 'bgra8', 'sequence': 1, 'path': str(folder / 'original.bgra')},
             'hud': {'schema': 'screamer-hud/v2', 'complete': True, 'layer_revision': 1, 'rects': [], 'layers': [
                 {'x': 0, 'y': 479, 'width': 640, 'height': 1, 'stride': 2560, 'format': 'bgra8', 'anchor': 'stretch',
                  'premultiplied': True, 'path': str(folder / 'hud.bgra')}]}}
    if isinstance(race, list):      # two players, one above the other
        half = {**view['projection'], 'height': 240, 'cy': 153.6}
        state.update(race_huds=race, is_split_screen=True, race_flags=0x41, test_unseen=True, camera={**view, 'projection': half, 'source_view': 'player_one'},
                     second_camera={**view, 'projection': half, 'source_view': 'player_two', 'camera_mode': 2})
        state['hud'].update(instruments=False, layers=[])
    elif race is not None:
        # The rear-view mirror is drawn for changed scenery only. Here it would come from the original.
        state.update(race_hud=race, test_unseen=not race.get('replay'))
        state['hud'].update(instruments=False, layers=[], rects=[{'x': 161, 'y': 34, 'width': 320, 'height': 84, 'anchor': 'center'}] if race.get('replay') else [])
    (folder / 'fixture.json').write_text(json.dumps(state))
    return folder / 'fixture.json'


class Picture:
    def __init__(self, path):
        data = path.with_name('wide.bgra').read_bytes()
        assert len(data) == WIDTH * HEIGHT * 4, path
        self.b, self.g, self.r = data[0::4], data[1::4], data[2::4]

    def __getitem__(self, at):
        return self.r[at], self.g[at], self.b[at]


def differ(one, two, limit):
    return any(abs(a - b) > limit for a, b in zip(one, two))


def inside(marked, border=3):
    """Leave out the edges, where antialiasing and rasterization may differ."""
    return [at for at in marked if all(at + dx + dy * WIDTH in marked for dx in (-border, border) for dy in (-border, border))]


def check_cars(shots):
    results = {}
    for view in VIEWS:
        bare, shine, full = (shots[name, view] for name in ('bare', 'untinted', 'full'))
        panes = inside({at for at in range(WIDTH * HEIGHT) if differ(bare[at], shine[at], 12)})
        share = OPACITY / 255
        wrong = sum(differ(full[at], [a * (1 - share) + t * share for a, t in zip(shine[at], TINT)], 10) for at in panes)
        free, road = shots['floating', view], shots['full', view]
        tires = inside({at for at in range(WIDTH * HEIGHT) if free.g[at] > 120 and free.r[at] < 60 and free.b[at] < 60}, 2)
        lost = sum(differ(free[at], road[at], 40) for at in tires)
        # Wheels only show where the body leaves them room.
        body = shots['wheelless', view]
        painted = inside({at for at in range(WIDTH * HEIGHT) if differ(body[at], (115, 115, 115), 12)}, 2)
        hidden = sum(differ(body[at], road[at], 10) for at in painted)
        results[view] = {'window_pixels': len(panes), 'window_wrong': wrong, 'tire_pixels': len(tires), 'tire_lost': lost,
                         'body_pixels': len(painted), 'body_hidden': hidden}
    alone, both = shots['obstacles', 'behind'], shots['hidden', 'behind']
    solid = inside({at for at in range(WIDTH * HEIGHT) if alone.b[at] > 150 or alone.r[at] > 150})
    results['hidden'] = {'obstacle_pixels': len(solid), 'obstacle_wrong': sum(differ(alone[at], both[at], 4) for at in solid),
                         'car_pixels': sum(both.r[at] > 150 and both.g[at] < 60 for at in range(WIDTH * HEIGHT))}
    problems = []
    for view, found in results.items():
        if view == 'hidden':
            if found['obstacle_pixels'] < 5000 or found['obstacle_wrong'] > found['obstacle_pixels'] * .002 or not found['car_pixels']:
                problems.append(f'{view}: {found}')
        elif found['window_pixels'] < 100 or found['window_wrong'] > max(2, found['window_pixels'] * .01):
            problems.append(f'{view}: window paint {found}')
        elif found['tire_pixels'] < 50 or found['tire_lost'] > max(2, found['tire_pixels'] * .02):
            problems.append(f'{view}: tires {found}')
        elif found['body_pixels'] < 1000 or found['body_hidden'] > found['body_pixels'] * .005:
            problems.append(f'{view}: body {found}')
    return results, problems


def check_wall(picture):
    """The original cuts half a meter before the eye. That showed what is behind the wall.

    In this left-handed world, a larger x lies to the left.
    """
    edge = [picture[y * WIDTH + x] for y in range(20, HEIGHT - 20) for x in (3, 40, 150)]
    return round(sum(b > 60 and b > r + 40 and b > g + 40 for r, g, b in edge) / len(edge), 3)


def check_backdrop(picture):
    """Below the horizon of the original, a panorama has to show ground."""
    column = 60
    rows = [picture[y * WIDTH + column] for y in range(HEIGHT)]
    edge = next(y for y in range(HEIGHT - 1, 0, -1) if differ(rows[y], GROUND, 6))
    # 21 texture rows lie below the horizon, or 75 lines of this picture. The
    # upper quarter belongs to the transition.
    band = [picture[y * WIDTH + x] for y in range(edge - 50, edge - 2) for x in range(20, 420, 7)]
    green = sum(g > r + 15 and g > b + 15 for r, g, b in band) / len(band)
    return {'edge': edge, 'ground_share': round(green, 3)}


def packs(folder):
    """Authored pictures in the place of private ones: a green road, an orange fence that is solid on its other side, orange panes.

    On the second course the road has the wrong size, and the outline of the fence is missing.
    """
    larger = folder / 'RallyWorldHD'
    larger.mkdir()
    for digest, size, color in ((ENLARGED[0], 256, (50, 170, 50, 255)), (UNFIT[0], 128, (50, 170, 50, 255)),
                                (ENLARGED[1], 256, (250, 120, 0, 255)), (UNFIT[1], 256, (250, 120, 0, 255))):
        png(folder / 'color.png', size, size, lambda x, y: color)
        subprocess.run(['sips', '-s', 'format', 'jpeg', str(folder / 'color.png'), '--out', str(larger / f'{digest}.jpg')],
                       check=True, stdout=subprocess.DEVNULL)
    png(larger / f'{ENLARGED[1]}.mask.png', 256, 256, lambda x, y: (255 if x >= 128 else 0,))
    cars = folder / 'RallyCarsHD'
    cars.mkdir()
    # The second picture of the car above are its panes, 16 by 16.
    (cars / f'{1:064x}.rgba').write_bytes(bytes((250, 120, 0, 230)) * 128 * 128)
    return larger, cars


def check_packs(view, enlarged, unfit):
    share = lambda picture, rows, columns, test: sum(test(picture[y * WIDTH + x]) for y in rows for x in columns) / (len(rows) * len(columns))
    around = lambda x, y, z, size=12: (range(round(project(view, (x, y, z))[1]) - size, round(project(view, (x, y, z))[1]) + size),
                                       range(round(project(view, (x, y, z))[0]) - size, round(project(view, (x, y, z))[0]) + size))
    road, pane = (range(640, 700, 3), range(100, 1180, 7)), (range(405, 450, 3), range(610, 700, 5))
    left, right = around(-1475, 250, 0), around(-1225, 250, 0)      # halves of the picture of the fence
    green, orange = (lambda c: c[1] > c[0] + 25 and c[1] > c[2] + 25), (lambda c: c[0] > c[2] + 40 and c[1] < c[0])
    blue = lambda c: c[2] > c[0] + 60
    found = {'road': share(enlarged, *road, green), 'road of another size': share(unfit, *road, green),
             'fence': share(enlarged, *right, orange), 'its new gap': share(enlarged, *left, lambda c: orange(c) or blue(c)),
             'fence without an outline': share(unfit, *left, blue), 'its old gap': share(unfit, *right, lambda c: orange(c) or blue(c)),
             'panes': share(enlarged, *pane, orange)}
    wanted = {'road': 1, 'road of another size': 0, 'fence': 1, 'its new gap': 0, 'fence without an outline': 1, 'its old gap': 0, 'panes': 1}
    return found, [f'packs, {name}: {found[name]:.3f}' for name, value in wanted.items() if abs(found[name] - value) > .1]


def check_instruments(name, race, picture, without):
    """The values have to be where they belong, and nothing else may change."""
    at = lambda x, y: round(y * HEIGHT / 1080) * WIDTH + round(x * WIDTH / 1920)
    def area(x, y, width, height):
        return [row * WIDTH + column for row in range(round(y * HEIGHT / 1080), round((y + height) * HEIGHT / 1080))
                for column in range(round(x * WIDTH / 1920), round((x + width) * WIDTH / 1920))]
    share = lambda places, test: sum(test(picture[place]) for place in places) / max(1, len(places))
    white, hot, leaf = (lambda c: min(c) > 215), (lambda c: not differ(c, HOT, 24)), (lambda c: not differ(c, LEAF, 30))
    found, problems = {}, []
    def expect(what, value, low, high=1.):
        found[what] = round(value, 4)
        if not low <= value <= high:
            problems.append(f'{what} {value:.4f}')
    if race.get('camera'):      # of a replay, from beside the course
        name_of_camera = area(48, 936, 168, 96)
        expect('camera', share(name_of_camera, white), .02, .3)
        rest = set(range(0, WIDTH * HEIGHT, 7)) - set(area(40, 928, 200, 112))
        expect('untouched', sum(not differ(picture[place], without[place], 2) for place in rest) / len(rest), 1)
        return found, [f'{name}: {problem}' for problem in problems]
    dial, turn = (1726, 886), lambda part: math.radians(135 + 270 * part)
    ring = lambda part: at(dial[0] + 117 * math.cos(turn(part)), dial[1] + 117 * math.sin(turn(part)))
    expect('engine', share([ring(part / 50) for part in range(1, int(race['engine'] * 50) - 1)], hot if race['engine'] >= .8 else white), 1)
    expect('rest of the engine', share([ring(part / 50) for part in range(int(race['engine'] * 50) + 3, 49)], white), 0, 0)
    expect('speed', share(area(1656, 846, 140, 60), white), .15, .6)
    expect('gear', share(area(1703, 958, 46, 46), white), .5, .95)
    expect('lap time', share(area(1448, 96, 180, 44), white), .15, .6)
    if race['place']:
        # The digit of a first place stands in a wreath, a little to the right.
        first = race['place'] == 1
        expect('place', share(area(104 if first else 70, 92, 24 if first else 40, 48), white), .15, .8)
        expect('wreath', share(area(72, 82, 92, 72), leaf), *((.05, .5) if first else (0, 0)))
        own = next(car['share'] for car in race['course'] if car['own'])
        marker = 710 + 500 * own
        expect('own marker', share([at(marker + 9 * math.cos(a), 72 + 9 * math.sin(a)) for a in range(6)], hot), .6)
        expect('others', share([at(710 + 500 * car['share'], 72) for car in race['course'] if not car['own']], white), 1)
    messages = race['messages']
    if messages['wrong_way']:
        expect('wrong way', share(area(820, 124, 280, 40), hot), .4, .95)
        expect('best lap', share(area(820, 194, 280, 40), white), .4, .97)
    if messages['countdown'] is not None:
        expect('countdown', share(area(890, 280, 140, 150), white), .15, .8)
    quiet = [y * WIDTH + x for y in range(200, 440, 7) for x in (*range(4, 300, 7), *range(980, 1270, 7))]
    quiet = [place for place in quiet if not (race['sectors'] and place // WIDTH < 260 and place % WIDTH > 640)]
    expect('untouched', sum(not differ(picture[place], without[place], 2) for place in quiet) / len(quiet), 1)
    return found, [f'{name}: {problem}' for problem in problems]


def check_duel(name, both, picture):
    """Everything twice, a little smaller, and each half in the colors of its player."""
    unit, found, problems = .84 * HEIGHT / 1080, {}, []
    share = lambda x0, y0, x1, y1, test: (lambda places: sum(test(picture[at]) for at in places) / max(1, len(places)))(
        [y * WIDTH + x for y in range(round(y0), round(y1)) for x in range(round(x0), round(x1))])
    white, near = (lambda c: min(c) > 205), (lambda color: lambda c: not differ(c, color, 34))
    def expect(what, value, low, high=1.):
        found[what] = round(value, 4)
        if not low <= value <= high:
            problems.append(f'duel {name}: {what} {value:.4f}')
    for half, race in enumerate(both):
        top, bottom, who = half * HEIGHT / 2, (half + 1) * HEIGHT / 2, f'player {half + 1}'
        expect(f'{who}: name', share(100 * unit, bottom - 92 * unit, 150 * unit, bottom - 68 * unit, white), .15, .8)
        expect(f'{who}: color', share(72 * unit, bottom - 86 * unit, 84 * unit, bottom - 74 * unit, near((HOT, BLUE)[half])), .9)
        speed = share(WIDTH - 264 * unit, bottom - 234 * unit, WIDTH - 124 * unit, bottom - 174 * unit, white)
        if race['finished']:
            expect(f'{who}: no speed any more', speed, 0, 0)
            middle = WIDTH / 2
            expect(f'{who}: large wreath', share(middle - 90 * unit, bottom - HEIGHT / 4 - 110 * unit, middle + 90 * unit, bottom - HEIGHT / 4 + 60 * unit, near(LEAF)), .05, .5)
        else:
            expect(f'{who}: speed', speed, .12, .6)
            expect(f'{who}: wreath', share(72 * unit, top + 82 * unit, 164 * unit, top + 154 * unit, near(LEAF)), *((.04, .5) if race['place'] == 1 else (0, 0)))
            own = next(car['share'] for car in race['course'] if car['own'])
            x, y = WIDTH / 2 + (500 * own - 250 + 8) * unit, top + 72 * unit
            expect(f'{who}: marker', share(x - 2, y - 3, x + 2, y + 3, near((HOT, BLUE)[half])), .6)
    expect('border', share(400, HEIGHT / 2 - 1, 880, HEIGHT / 2 + 1, lambda c: max(c) < 60), 1)
    return found, problems


def check_german(name, race, english, german):
    """Other words, but only where words are."""
    changed = [place // WIDTH / HEIGHT for place in range(0, WIDTH * HEIGHT, 3) if differ(english[place], german[place], 40)]
    found = {'words': len(changed), 'elsewhere': sum(row < .8 if race.get('camera') else row > .32 for row in changed)}
    return found, [f'{name} in German: {found}'] if found['words'] < 100 or found['elsewhere'] else []


def check_wheels(view, picture):
    """Rubber all around, a dark well above it, and paint again behind the arch."""
    def share(radius, angles, test):
        hits = []
        for part, (x, y, z) in AXLES.items():
            if x < 0:
                continue
            for angle in angles:
                a = math.radians(angle)
                px, py = project(view, (x + 62, y - SUNK + radius * math.sin(a), z + radius * math.cos(a)))
                hits.append(test(picture[round(py) * WIDTH + round(px)]))
        return round(sum(hits) / len(hits), 3)
    found = {'rubber': share(96, range(20, 161, 5), lambda c: max(c) < 80 and max(c) - min(c) < 12 and min(c) > 30),
             'well': share(111, range(50, 131, 5), lambda c: max(c) < 60),
             'paint': share(134, range(20, 161, 5), lambda c: c[2] > 120 and c[0] < 60)}
    return found, [f'wheels: {what} {value}' for what, value in found.items() if value < .9]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True, help='Fresh folder for the pictures')
    args = parser.parse_args()
    out = args.output.resolve()
    out.mkdir(parents=True)
    binary = out / 'renderer'
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-arch', platform.machine(), '-mmacosx-version-min=12.0', '-O2', '-fobjc-arc',
                    '-Wall', '-Wextra', '-Werror', str(TESTS / 'CaptureRegression.mm'), '-o', str(binary), '-framework', 'AppKit', '-framework', 'CoreText',
                    '-framework', 'Metal', '-framework', 'MetalKit', '-framework', 'QuartzCore'], check=True)
    shutil.copytree(NATIVE / 'RallyArtwork/Art', out / 'RallyTracksHD')
    shutil.copytree(TESTS.parent / 'Fonts', out / 'Fonts')
    assets = out / 'assets'
    world(assets / 'road')
    world(assets / 'void', road=-6000)
    world(assets / 'obstacles', obstacles=True)
    world(assets / 'wall', wall=True)
    car(assets / 'full')
    car(assets / 'untinted', tint=False)
    car(assets / 'bare', reflection=False, tint=False)
    car(assets / 'wheelless', wheels=False)
    sky = assets / 'sky.png'
    png(sky, 256, 256, lambda x, y: (*(SKY if y < 235 else GROUND), 255))
    shader = TESTS.parent / 'Sources/World.metal'
    report, problems = {}, []
    for mode, options in (('plain', []), ('hd', ['--hd-tracks'])):
        cases = {}
        for view, eye in VIEWS.items():
            seen = look(eye, (0, 150, 0))
            for name, (track, body) in {'full': ('road', 'full'), 'untinted': ('road', 'untinted'), 'bare': ('road', 'bare'),
                                        'floating': ('void', 'full'), 'wheelless': ('road', 'wheelless')}.items():
                cases[name, view] = (track, body, seen, None, True)
        seen = look(VIEWS['behind'], (0, 150, 0))
        cases['hidden', 'behind'] = ('obstacles', 'full', seen, None, True)
        cases['obstacles', 'behind'] = ('obstacles', 'full', seen, None, False)
        cases['wall', 'beside'] = ('wall', 'full', look((1500, 420, 1500), (1500, 420, -8000)), None, False)
        paths = {key: fixture(out / mode / '-'.join(key), assets, *case[:3], sky=case[3], shown=case[4]) for key, case in cases.items()}
        subprocess.run([str(binary), str(shader), *options, *map(str, paths.values())], check=True)
        report[mode], found = check_cars({key: Picture(path) for key, path in paths.items()})
        report[mode]['wall'] = check_wall(Picture(paths['wall', 'beside']))
        problems += [f'{mode} {problem}' for problem in found]
        if report[mode]['wall'] < .99:
            problems.append(f'{mode} wall beside the camera: {report[mode]["wall"]}')
        print(mode, json.dumps(report[mode], indent=1), flush=True)
    paths = {}
    for track in range(7):
        world(assets / f'track-{track}', track=track, half=300, paved=True)
        paths[track] = fixture(out / 'backdrop' / str(track), assets, f'track-{track}', 'full', look((0, 420, 1500), (0, 300, 0)), sky=sky)
    subprocess.run([str(binary), str(shader), '--hd-tracks', *map(str, paths.values())], check=True)
    report['backdrop'] = {track: check_backdrop(Picture(path)) for track, path in paths.items()}
    print('backdrop', json.dumps(report['backdrop'], indent=1), flush=True)
    problems += [f'backdrop {track}: {found}' for track, found in report['backdrop'].items() if found['ground_share'] < .97]
    races = {name: RACE | change for name, change in RACES.items()}
    seen = look(VIEWS['behind'], (0, 150, 0))
    paths = {name: fixture(out / 'instruments' / name, assets, 'road', 'full', seen, race=race) for name, race in races.items()}
    paths['without'] = fixture(out / 'instruments/without', assets, 'road', 'full', seen)
    subprocess.run([str(binary), str(shader), '--hd-tracks', *map(str, paths.values())], check=True)
    without, report['instruments'] = Picture(paths['without']), {}
    for name, race in races.items():
        report['instruments'][name], found = check_instruments(name, race, Picture(paths[name]), without)
        problems += found
    words = {name: fixture(out / 'instruments' / f'{name}-german', assets, 'road', 'full', seen, race=race) for name, race in races.items()}
    subprocess.run([str(binary), str(shader), '--hd-tracks', '--german', *map(str, words.values())], check=True)
    for name, race in races.items():
        report['instruments'][f'{name}-german'], found = check_german(name, race, Picture(paths[name]), Picture(words[name]))
        problems += found
    print('instruments', json.dumps(report['instruments'], indent=1), flush=True)
    report['duel'], paths = {}, {name: fixture(out / 'duel' / name, assets, 'road', 'full', seen, race=both) for name, both in DUELS.items()}
    subprocess.run([str(binary), str(shader), '--hd-tracks', *map(str, paths.values())], check=True)
    for name, both in DUELS.items():
        report['duel'][name], found = check_duel(name, both, Picture(paths[name]))
        problems += found
    print('duel', json.dumps(report['duel'], indent=1), flush=True)
    # A course with fewer pixels. The instruments have to stay as they are.
    small = fixture(out / 'scaled/race', assets, 'road', 'full', seen, race=races['race'])
    subprocess.run([str(binary), str(shader), '--hd-tracks', '--scene-scale', '.7', str(small)], check=True)
    whole, scaled = Picture(out / 'instruments/race/fixture.json'), Picture(small)
    report['scaled'], found = check_instruments('scaled', races['race'], scaled, scaled)
    places = range(0, WIDTH * HEIGHT, 5)
    report['scaled']['difference'] = round(sum(abs(a - b) for at in places for a, b in zip(whole[at], scaled[at])) / len(places) / 3, 2)
    print('scaled', json.dumps(report['scaled']), flush=True)
    problems += found + ([f'scaled: differs by {report["scaled"]["difference"]}'] if not 0 < report['scaled']['difference'] < 4 else [])
    wheeled_car(assets / 'wheeled')
    views = {'side': look((1500, 160, 10), (0, 160, 10)), 'behind': look((700, 420, 1300), (0, 150, 0))}
    paths = {name: fixture(out / 'wheels' / name, assets, 'void', 'wheeled', view, parts=WHEELED) for name, view in views.items()}
    subprocess.run([str(binary), str(shader), '--hd-tracks', *map(str, paths.values())], check=True)
    report['wheels'], found = check_wheels(views['side'], Picture(paths['side']))
    problems += found
    print('wheels', json.dumps(report['wheels']), flush=True)
    seen, paths = look(VIEWS['behind'], (0, 150, 0)), {}
    for road, fence in (ENLARGED, UNFIT):
        name = f'packs-{road[0]}'
        world(assets / name, track=5, paved=True, picture=road, fence=fence)
        paths[road] = fixture(out / 'packs' / road[0], assets, name, 'full', seen)
    private = packs(out)
    subprocess.run([str(binary), str(shader), '--hd-tracks', '--hd-cars', *map(str, paths.values())], check=True)
    report['packs'], found = check_packs(seen, *map(Picture, paths.values()))
    problems += found
    print('packs', json.dumps(report['packs']), flush=True)
    for folder in private:
        shutil.rmtree(folder)
    (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    shutil.rmtree(out / 'Fonts')
    shutil.rmtree(out / 'RallyTracksHD')
    print('FAILED ' + '; '.join(problems) if problems else 'The drawing order matches the original')
    return bool(problems)


if __name__ == '__main__':
    raise SystemExit(main())
