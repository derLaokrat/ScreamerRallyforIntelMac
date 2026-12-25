# SPDX-License-Identifier: GPL-3.0-only
"""Things of a course that turn or swing, and which surfaces are seen from both sides."""
import struct


def polygon_double_sided(vertices, indices, normal):
    """Guest culls once per polygon. Metal culls the individual fan triangles.

    The record normal opposes the cross product in these left-handed local
    coordinates. Keep zero normals and folded or reversed fans visible without
    changing the culling of unrelated surfaces sharing their texture.
    """
    if not normal or not any(normal):
        return True
    x, y, z = vertices[indices[0]]
    for corner in range(1, len(indices) - 1):
        a, b, c = vertices[indices[corner]]
        d, e, f = vertices[indices[corner + 1]]
        a, b, c = a - x, b - y, c - z
        d, e, f = d - x, e - y, f - z
        p, q, r = b*f - c*e, c*d - a*f, a*e - b*d
        if (p or q or r) and p*normal[0] + q*normal[1] + r*normal[2] >= 0:
            return True
    return False


def transform_frames(count, read, address, rotation, position):
    """Compose the object's world transform with each forward Q14 placement.

    Each 0x30-byte frame stores a local transform and its inverse. The live
    placement index is (count * (clock & 0xffff)) >> 16, independent of the
    material phase. The original animated models can reflect an axis, which
    requires swapping the final two indices of every emitted triangle.
    """
    if not 1 <= count <= 256:
        raise ValueError('Invalid original world animation frame count')
    frames = []
    mirrored = None
    for frame in range(count):
        raw = read(address + 0x1c + frame * 0x30, 24)
        if len(raw) != 24:
            raise ValueError('Truncated original world placement')
        values = struct.unpack('<12h', raw)
        a, b, c, d, e, f, g, h, i = values[:9]
        det = (a*(e*i - f*h) - b*(d*i - f*g) + c*(d*h - e*g)) / 16384**3
        if not .99 <= abs(det) <= 1.01 or (mirrored is not None and mirrored != (det < 0)):
            raise ValueError('Invalid original world placement handedness')
        mirrored = det < 0
        matrix = [sum(row[k] * values[k + col * 3] for k in range(3)) / 16384
                  for row in rotation for col in range(3)]
        translation = [position[j] + sum(row[k] * values[k + 9] for k in range(3))
                       for j, row in enumerate(rotation)]
        frames.append(matrix + translation)
    return frames, mirrored


def motion_fields(counts, frames, textures, animation):
    """Limit output size after splitting materials into animated draw batches."""
    fields = {}
    if frames:
        counts['placement_frames'] += len(frames)
        if counts['placement_frames'] > 65536:
            raise ValueError('World placement animation budget exceeded')
        fields['transform_frames'] = frames
    if textures:
        counts['texture_frames'] += len(textures)
        if counts['texture_frames'] > 65536:
            raise ValueError('World texture animation budget exceeded')
        fields.update(animation_textures=textures, animation=animation)
    return fields
