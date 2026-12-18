#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare offline Metal frames with fixed reference frames. No game files needed."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
from tempfile import TemporaryDirectory

from check_conditions import compile_probe


IDENTITY = [1, 0, 0, 0, 1, 0, 0, 0, 1]


def check(folder, binary, shader):
    # Two solid textures make the selected frame unambiguous, including at zero.
    textures = []
    for name, pixel in [('red', b'\xff\0\0\xff'), ('green', b'\0\xff\0\xff')]:
        (folder / name).write_bytes(pixel)
        textures.append(dict(rgba_file=name, width=1, height=1))
    (folder / 'indices').write_bytes(struct.pack('<6I', 0, 1, 2, 2, 1, 3))

    def mesh(name, z):
        points = [(x, y) for y in (-240, 240) for x in (-240, 240)]
        (folder / name).write_bytes(b''.join(
            struct.pack('<9f', x, y, z, 0, 0, 1, 1, 1, 1) for x, y in points))
        return dict(vertices={'file': name}, indices={'file': 'indices'}, textures=textures)

    world = dict(mesh('world', -800), bounds={'min': [-500]*3, 'max': [500]*3},
                 batches=[dict(first_index=0, index_count=6, texture=-1)])
    car = dict(id='scene:0', model=1, position=[0, 0, 0], rotation=IDENTITY, animation=-1)
    material = dict(first_index=0, index_count=6, texture=1, instance_id=car['id'])
    cars = dict(mesh('body', 0), dynamic_instances=[car], batches=[material])
    camera = dict(position=[0, 0, 1000], rotation=[-n for n in IDENTITY],
                  projection=dict(width=640, height=480, fx=256, fy=307.2, cx=319, cy=240, near=128))
    samples = [dict(t=t, camera=camera, instances=[car], source={'animation_clock': clock})
               for t, clock in [(0, 0), (1, 0xffffe000), (2, 0)]]
    replay = dict(schema='screamer-replay/v1', coordinates='game-x-left-y-up-z-back', samples=samples)

    def render(recording=None, time=0, *, world_only=False):
        def write(name, value):
            path = folder / (name + '.json')
            path.write_text(json.dumps(value))
            return path

        png = folder / 'view.png'
        args = [binary, '--shader', shader, '--scene', write('scene', world),
                '--cars', write('cars', cars), '--width', '128', '--height', '96',
                '--offscreen', png, '--frames', '1', '--time', str(time)]
        if world_only:
            args.append('--no-cars')
        if recording:
            args.extend(['--replay', write('replay', recording)])
        subprocess.run(args, check=True, stdout=subprocess.DEVNULL, timeout=20)
        return png.read_bytes()

    material['texture'] = 0
    first, first_replay = render(), render(replay)
    material['texture'] = 1
    second, second_replay = render(), render(replay)
    assert first != second and first_replay != second_replay, 'Car must be visible in both views'
    material['animation_textures'] = [0, 1]
    assert render() == second, 'Missing clock should retain exported texture'
    cars['animation_clock'] = 0
    assert render() == first, 'Zero is a valid scene clock'
    cars['animation_clock'] = 0x2000
    assert render() == second, 'Standalone preview lost captured car clock'
    assert render(replay, 0.75) == first_replay, 'Recorded zero must override the scene clock'
    assert render(replay, 1) == second_replay, 'Replay lost 32-bit source clock'
    interpolated = dict(t=1.5, camera=camera, instances=[car], source={'bracket_times': [1, 2]})
    legacy = dict(replay, samples=[samples[0], interpolated, samples[-1]], captured_samples=samples)
    cars['animation_clock'] = 0
    assert render(legacy, 1.5) == second_replay, 'Resampled replay lost its lower bracket clock'
    print('Standalone and replay car animation clocks passed.')

    # The resampled camera skips both changes. Only the actor timeline has
    # the wheel at its displaced position and the one-tick active slot.
    part = dict(slot=2, position=[0, 0, 0], rotation=IDENTITY, wheel=True)
    articulated = dict(car, parts=[part])
    moved = dict(car, parts=[dict(part, position=[260, 0, 0])])
    fx = dict(car, id='fx:1:0', position=[-220, 0, 100])
    saved = cars.copy()
    cars.update(dynamic_instances=[articulated], effect_instances=[fx],
                batches=[dict(material, texture=0, part_slot=2, animation_textures=[0]),
                         dict(material, texture=1, instance_id=fx['id'], animation_textures=[1])])
    ticks = [dict(t=t, instances=items) for t, items in
             [(0, [articulated]), (.5, [moved]), (1, [moved, fx]), (1.5, [moved]), (2, [articulated])]]
    recording = dict(replay, samples=[samples[0],samples[-1]],
                     captured_samples=ticks, actor_timeline='captured_samples')
    resting, displaced = render(recording), render(recording, .5)
    assert resting != displaced, 'The captured wheel slot was frozen'
    assert render(recording, 1.25) != displaced, 'Missed a short-lived effect'
    assert render(recording, 1.5) == displaced, 'A disabled effect remained visible'
    cars.clear()
    cars.update(saved)
    print('Independent replay part and effect sampling passed.')

    # Use two deliberately different translations with the same texture.
    world.update(mesh('tile', 0))
    batch = world['batches'][0]
    left, right = [IDENTITY + [x, 0, 0] for x in (-200, 200)]
    batch.update(texture=0, transform_frames=[left])
    left_image = render(world_only=True)
    batch['transform_frames'] = [right]
    right_image = render(world_only=True)
    assert left_image != right_image, 'Both placements must be visible'
    batch['transform_frames'] = [left, right]
    world['animation_clock'] = 0x8000
    assert render(world_only=True) == right_image, 'Standalone world reverted to its first placement'
    world['animation_clock'] = 0
    assert render(world_only=True) == left_image
    batch['texture'] = 1
    green_image = render(world_only=True)
    assert green_image != left_image
    batch.update(texture=0, animation=-1, animation_textures=[0, 1])
    world['animation_clock'] = 0x2000
    assert render(world_only=True) == green_image, 'Clock-driven world texture lost its phase'
    replay_zero = render(replay, 0, world_only=True)
    replay_later = render(replay, 1, world_only=True)
    assert replay_zero != replay_later, 'Replay clock did not override the world clock'
    del world['animation_clock']
    batch['texture'] = 1
    assert render(world_only=True) == green_image, 'Legacy world lost its exported texture'
    print('Standalone world placement and texture clocks passed.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--binary', type=Path, help='Use an existing build of the Metal frontend')
    args = parser.parse_args()
    sources = Path(__file__).resolve().parents[1] / 'Sources'
    with TemporaryDirectory(prefix='screamer-clocks-') as directory:
        folder = Path(directory)
        binary = args.binary or folder / 'preview'
        if not args.binary:
            production = sources / 'NativePreview.mm'
            compile_probe(production, production, binary)
        check(folder, binary.resolve(), sources / 'World.metal')


if __name__ == '__main__':
    main()
