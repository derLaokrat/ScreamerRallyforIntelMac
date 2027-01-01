#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The library of the app: all courses and cars, read once from the files of the game.

    library/course-0 to 6       a course as one scene (course_files.py), and as a car feels it (drive_files.py)
    library/cars, effects, environments     models of everything that moves (car_files.py)
    library/course-7 and on     guests from other games, if the player's private pack has any, with guests.txt about them.
                                It may also have other looks for our own courses, or one of them made anew
    library/library.json        written last: which game this was made of, and by which code

The app builds it when it finds none, while its first page is up.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from car_files import CARS, export_car, export_environment, export_splinter
from course_files import COURSES, export_course
from drive_files import export_cars, export_drive, paint_grounds
from original_3dfx import require, sha

GAME = 'DATA/GAME.DAT'
KNOWN_GAMES = {'750fce438ceae61210f4963eebe0b822f0e195bed056a98eef929be98e33f750'}
MODELS = 'models'
CODE = ('car_files.py', 'course_files.py', 'drive_files.py', 'library.py', 'materials.py', 'original_3dfx.py', 'world_motion.py')


def landscapes():
    """Beside this file in the app, and among the other artwork in the sources."""
    here = Path(__file__).resolve().parent
    return next((folder for folder in (here / 'Landscapes', here.parent / 'RallyArtwork/Landscapes') if folder.is_dir()), here / 'Landscapes')


def guests():
    """Finished courses that came from other games, beside this file in the app."""
    return Path(__file__).resolve().parent / 'Guests'


def add_guests(root):
    """They only have to be put in their places. The list of them comes last.

    A folder for one of our own courses brings other looks, and the road, the walls and the line of
    the opponents stay those of the player's copy of the game. Only if the folder has a road, too,
    the course is a new one. Where a ground looks different now, grounds.json has its color.
    """
    for folder in sorted(guests().glob('course-*')):
        place, road = root / folder.name, None
        if not (folder / 'course.rally').is_file():
            road = (place / 'course.rally').read_bytes()
            if (folder / 'grounds.json').is_file():
                colors = json.loads((folder / 'grounds.json').read_text())
                road = paint_grounds(road, {int(kind): int(color, 16) for kind, color in colors.items()})
        shutil.rmtree(place, ignore_errors=True)
        shutil.copytree(folder, place)
        if road:
            (place / 'course.rally').write_bytes(road)
    if (guests() / 'guests.txt').is_file():
        shutil.copyfile(guests() / 'guests.txt', root / 'guests.txt')


def stamp(game_root):
    """What a library depends on. Whoever changes any of it gets a new one."""
    game = sha((Path(game_root) / GAME).read_bytes())
    require(game in KNOWN_GAMES, 'Another version of the game')
    made_by = hashlib.sha256()
    for path in [Path(__file__).resolve().parent / name for name in CODE] + sorted(landscapes().glob('*.*')) + sorted(guests().rglob('*.*')):
        made_by.update(f'{path.name}\0'.encode() + path.read_bytes())
    return {'game': game, 'made_by': made_by.hexdigest()}


def current(root, game_root):
    """Whether this library is complete and belongs to these files."""
    try:
        return json.loads((Path(root) / 'library.json').read_text()) == stamp(game_root)
    except (OSError, ValueError):
        return False


def course_folder(root, track):
    return Path(root) / f'course-{track}'


def export_models(game_root, root):
    for night in (0, 1):
        for car in range(CARS):
            export_car(game_root, car, night, root / f'cars/{car}-{night}')
        for track in range(COURSES):
            export_environment(game_root, track, night, root / f'environments/{track}-{night}')
    for track in range(COURSES):
        export_splinter(game_root, track, root / f'effects/{track}/aztri')


class Building:
    """Builds the missing parts, several at a time, in processes of their own.

    Parts appear under their final name only when they are complete.
    """

    def __init__(self, game_root, root, workers=None):
        self.game_root, self.root = Path(game_root), Path(root)
        self.stamp, self.error, self.running = stamp(game_root), None, {}
        self.workers = workers or max(1, (os.cpu_count() or 2)//2)
        if not current(root, game_root):
            # Parts that another version made, or a visit that ended early.
            known = self.root / 'building.json'
            try:
                same = json.loads(known.read_text()) == self.stamp
            except (OSError, ValueError):
                same = False
            if not same:
                shutil.rmtree(self.root, ignore_errors=True)
                self.root.mkdir(parents=True)
                known.write_text(json.dumps(self.stamp))
        self.missing = [part for part in (MODELS, *range(COURSES)) if not self.has(part)]

    def has(self, part):
        return (self.root / 'cars/ready' if part == MODELS else course_folder(self.root, part) / 'course.rally').is_file()

    def done(self):
        return not self.missing and not self.running

    def step(self):
        """Look after the processes. Returns whether everything is there."""
        for part, process in list(self.running.items()):
            if process.poll() is None:
                continue
            del self.running[part]
            if process.returncode or not self.has(part):
                self.error = f'{"The cars" if part == MODELS else f"Course {part}"} could not be prepared'
        while self.missing and len(self.running) < self.workers and not self.error:
            part = self.missing.pop(0)
            self.running[part] = subprocess.Popen([sys.executable, str(Path(__file__).resolve()), '--game-root', str(self.game_root), '--output', str(self.root), '--part', str(part)],
                                                  start_new_session=True, env=dict(os.environ, PYTHONDONTWRITEBYTECODE='1'))
        if self.done() and not self.error and not (self.root / 'library.json').is_file():
            add_guests(self.root)
            (self.root / 'library.json').write_text(json.dumps(self.stamp) + '\n')
            (self.root / 'building.json').unlink(missing_ok=True)
        return self.done()

    def stop(self):
        for process in self.running.values():
            if process.poll() is None:
                try:
                    os.killpg(process.pid, signal.SIGTERM)
                except ProcessLookupError:
                    pass


def build_part(game_root, root, part):
    if part == MODELS:
        for name in ('cars', 'environments', 'effects'):
            shutil.rmtree(root / name, ignore_errors=True)
        export_models(game_root, root)
        export_cars(game_root, root / 'cars')
        (root / 'cars/ready').write_text('')
    else:
        shutil.rmtree(course_folder(root, int(part)), ignore_errors=True)
        export_course(game_root, int(part), course_folder(root, int(part)), landscapes())
        export_drive(game_root, int(part), course_folder(root, int(part)))      # last: this file says that the part is complete


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--game-root', type=Path, required=True, help='The folder SR of the game')
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--part', help='Only this part: "models" or the number of a course')
    args = parser.parse_args()
    if args.part:
        build_part(args.game_root, args.output, args.part)
        return 0
    if current(args.output, args.game_root):
        print('The library is up to date', flush=True)
        return 0
    building = Building(args.game_root, args.output)
    total, left = len(building.missing), None
    while not building.step() and not building.error:
        waiting = len(building.missing) + len(building.running)
        if waiting != left:
            left = waiting
            print(f'{total-left} of {total}', flush=True)
        for process in list(building.running.values())[:1]:
            process.wait()
    building.stop()
    if building.error:
        raise SystemExit(building.error)
    print(f'{total} of {total}', flush=True)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
