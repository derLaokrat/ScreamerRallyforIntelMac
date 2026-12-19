"""Validity of the original display consumed by the two Glide bridges."""

DISPLAY_MAX_AGE_NS = 150_000_000


def fresh_display(frame, overlay, now_ns):
    """A new camera sample cannot refresh a cached display or its overlay."""
    if not isinstance(frame, dict):
        return False
    stamp = frame.get('capture_ns')
    sequence = frame.get('sequence')
    if type(stamp) is not int or stamp <= 0 or not 0 <= now_ns - stamp <= DISPLAY_MAX_AGE_NS:
        return False
    if type(sequence) is not int or sequence < 0:
        return False
    if overlay is None:  # Legacy framebuffer-only producer
        return True
    return isinstance(overlay, dict) and all(
        type(overlay.get(key)) is int and overlay[key] == frame[key]
        for key in ('sequence', 'capture_ns'))
