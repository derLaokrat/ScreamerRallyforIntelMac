# SPDX-License-Identifier: GPL-3.0-only
"""Use the live readers for immutable captures and bounded sparse recordings."""
import json

import live_parts
from live_effects import LiveEffects, LINKS


class ReplayMotion:
    def __init__(self, memory, game, cars):
        scene, models = LINKS[game]
        self.layout = live_parts.car_layout(memory, cars, scene, models)
        self.effects = LiveEffects(memory, game)

    def populate(self, cars, read):
        for item, (address, size) in zip(cars, live_parts.ranges(cars, self.layout)):
            item.update(live_parts.pose_fields(read(address, size), self.layout[item['id']]))
        return self.active_effects(read)

    def active_effects(self, read):
        # Large sparse blocks exceed the loopback API's 64 KiB range limit.
        data = {start: b''.join(read(start + n, min(size - n, 65536))
                               for n in range(0, size, 65536))
                for start, size in self.effects.ranges()}
        return self.effects.poses(data)


def with_motion(replay):
    if any('parts' in obj for obj in replay['captured_samples'][0]['instances']):
        # Keep the source timeline even when the camera is downsampled. This
        # avoids losing short-lived effects and training wheels on made-up ticks.
        replay.update(actor_timeline='captured_samples', cull_back_faces=True)
    return replay


def write_replay(path, replay):
    if replay.get('actor_timeline') == 'captured_samples':
        # Keep root transforms in the camera stream for older v1 readers.
        # Full per-slot data is stored exactly once at its original cadence.
        def lightweight(sample):
            roots = [{k: v for k, v in item.items() if k != 'parts'}
                     for item in sample['instances'] if not item['id'].startswith('fx:')]
            return dict(sample, instances=roots)
        replay = dict(replay, samples=[lightweight(s) for s in replay['samples']])
    encoded = json.dumps(replay, separators=(',', ':'), allow_nan=False).encode() + b'\n'
    if len(encoded) > 64 * 1024**2:
        raise ValueError('Recording exceeds the renderer JSON budget. Use a shorter capture.')
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(encoded)
