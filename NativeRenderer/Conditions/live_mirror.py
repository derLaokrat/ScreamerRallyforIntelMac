# SPDX-License-Identifier: GPL-3.0-only
"""Original per-view visibility and rear camera from one completed guest frame."""
import struct

from live_api import NotReady
from original_draw_distance import attach_camera
from replay import CAMERA_STRUCTURE_OFFSET, VIEW_CAMERAS, camera_from_pose


# Rally 34C60 -> 349B8 and S2 34C04 -> 34954 draw camera slot 2 in mode 5.
# The camera has its own followed car. Its yaw already includes the half-turn.
FOLLOWED = 0xADC
MODE = 0xAE4
HEIGHT = 0x1C
BODY = 0xBF0
SHADOW = 0xBF8
MIRROR_SIZE = MODE + 4 - CAMERA_STRUCTURE_OFFSET


class LiveMirror:
    def __init__(self, memory, game, owner, cars, effects):
        self.s2 = game == 'screamer2'
        self.owner = owner
        self.slot = memory.link(VIEW_CAMERAS + 8, 4)
        rear = memory.pointer(self.slot)
        self.rear = rear if (rear >= 0x1000 and rear != owner and
                             memory.readable(rear, MODE + 4)) else None
        self.stride = 0xCC0 if self.s2 else 0xCC8
        self.count = len(cars)
        self.pool = memory.link(VIEW_CAMERAS + 12, self.stride * self.count)
        self.bodies = {int(car['id'].split(':')[1]): car['id'] for car in cars}
        self.shadows = {fx.index: [fx.identifier(slot) for slot in fx.slots]
                        for fx in effects.effects if fx.name == 'ashadow'}

    def ranges(self):
        # Rally already batches the car records for telemetry and validates
        # the main followed pointer via ViewVisibility. Never follow a pointer
        # from an unverified frame or depend on which camera was drawn last.
        if self.s2:
            yield self.owner + FOLLOWED, 4
            yield self.pool, self.stride * self.count
        if self.rear:
            yield self.slot, 4
            yield self.rear + HEIGHT, 4
            yield self.rear + CAMERA_STRUCTURE_OFFSET, MIRROR_SIZE

    def _hidden(self, data, followed):
        offset = followed - self.pool
        if not 0 <= offset < self.stride * self.count or offset % self.stride:
            return None
        # The live car and effect pose readers separately validate the scene
        # names, slots and pointers against the original captured roster.
        raw = data[self.pool]
        body = self.bodies.get(struct.unpack_from('<I', raw, offset + BODY)[0])
        shadow = self.shadows.get(struct.unpack_from('<I', raw, offset + SHADOW)[0])
        if body is None or (self.shadows and shadow is None):
            return None
        return [body, *(shadow or [])]

    def update(self, pose, data):
        mode = pose['camera_mode']
        if mode in (2, 5) or (self.s2 and mode == 6):
            followed = struct.unpack('<I', data[self.owner + FOLLOWED])[0]
            hidden = self._hidden(data, followed)
            if not hidden or (not self.s2 and pose['hidden_instance_ids'] != hidden[:1]):
                raise NotReady('Followed car or shadow changed during scene transition')
            pose['hidden_instance_ids'] = hidden
        pose['mirror_camera'] = None
        if (not self.rear or not pose['mirror_enabled'] or mode in (None, 1)
                or pose['flags'] & 0xC0):
            return
        if (struct.unpack('<I', data[self.slot])[0] != self.rear or
                struct.unpack('<I', data[self.rear + HEIGHT])[0] != 70):
            return  # Original mirror pixels remain available during transitions.
        address = self.rear + CAMERA_STRUCTURE_OFFSET
        raw = data[address]
        followed, rear_mode = struct.unpack_from('<I4xI', raw, FOLLOWED - CAMERA_STRUCTURE_OFFSET)
        angles = struct.unpack_from('<3i', raw)
        if rear_mode != 5 or any(not 0 <= angle < 2048 for angle in angles):
            return
        hidden = self._hidden(data, followed)
        if not hidden:
            return
        camera = camera_from_pose(struct.unpack_from('<3i', raw, 12), angles)
        # The original projectors negate X and halve the Y focal length
        # (Rally 7ABDB, S2 7C60B). Metal handles the X flip. SetView uses
        # trunc(height * .65) for cy before applying the HUD pixel scales.
        camera.update(source_view='mirror', guest_address=address, camera_mode=rear_mode,
                      hidden_instance_ids=hidden, projection_source='original rear-view grid',
                      projection=dict(width=640, height=70, fx=256., fy=128.,
                                      cx=319., cy=45., near=128.))
        pose['mirror_camera'] = attach_camera(camera, pose['original_draw_distance'])
