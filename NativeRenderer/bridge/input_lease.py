# SPDX-License-Identifier: GPL-3.0-only
"""Which keys are down in the window of the app, and what else it has to say.

The app sends all keys that are held and counts every press, so that a short tap
is never lost. When it falls silent, or its window is in the background, every
key goes up.
"""
import json
from pathlib import Path
import threading
import time

from guest_memory import SnapshotError

SCHEMA = "screamer-rally-input/1"
KEYS = {*"1234567890qwertyuiopasdfghjklzxcvbnm", "up", "down", "left", "right", "enter", "escape", "space", "tab", "backspace",
        "lshift", "rshift", "lctrl", "rctrl", "lalt", "ralt", *(f"f{n}" for n in range(1, 13))}
ALIASES = {"return": "enter", "esc": "escape", "shift": "lshift", "ctrl": "lctrl", "alt": "lalt"}
STALE, TAP = .5, .08            # seconds: without a word from the app, and for a tap


def canonical(key):
    key = ALIASES.get(str(key).lower(), str(key).lower())
    if key not in KEYS:
        raise SnapshotError(f"Unknown key: {key}")
    return key


class Input:
    def __init__(self, path, epoch):
        self.path, self.epoch, self.lock = Path(path), epoch, threading.Lock()
        self.signature, self.direct, self.seen, self.sequence = None, float("-inf"), 0, -1
        self.held, self.taps, self.counts, self.focused, self.error = set(), {}, {}, False, None
        self.painted, self.language = "", "en"      # the race that the app shows by now

    def keys(self, now=None):
        now = time.monotonic() if now is None else now
        with self.lock:
            if now-self.direct > STALE:
                self.look(now)
            if now-self.seen > STALE:
                self.held, self.taps, self.focused = set(), {}, False
            self.taps = {key: until for key, until in self.taps.items() if until > now}
            return self.held | set(self.taps)

    def look(self, now):
        """In its file, for as long as there is no socket."""
        try:
            stat = self.path.stat()
            signature = stat.st_ino, stat.st_mtime_ns, stat.st_size
            if signature != self.signature:
                if stat.st_size > 65536:
                    raise SnapshotError("Too many keys")
                self.take(json.loads(self.path.read_bytes()), now)
                self.signature = signature
        except FileNotFoundError:
            pass
        except (OSError, ValueError, TypeError, KeyError, AttributeError) as error:
            self.refuse(error)

    def accept(self, value, now=None):
        """The same through the socket."""
        now = time.monotonic() if now is None else now
        with self.lock:
            try:
                self.take(value, now)
                self.direct = now
            except (ValueError, TypeError, KeyError, AttributeError) as error:
                self.refuse(error)

    def refuse(self, error):
        self.error, self.held, self.taps, self.focused = str(error), set(), {}, False

    def take(self, value, now):
        if value["schema"] != SCHEMA or value["epoch"] != self.epoch or type(value["focused"]) is not bool or type(value["seq"]) is not int:
            raise SnapshotError("App and bridge do not belong together")
        held, counts = value["pressed_keys"], value["press_counts"]
        if len(held) > 128 or len(counts) > 128 or any(type(count) is not int for count in counts.values()):
            raise SnapshotError("Too many keys")
        held, counts = {canonical(key) for key in held}, {canonical(key): count for key, count in counts.items()}
        if value["seq"] < self.sequence:
            self.counts = {}        # the app began anew
        self.taps.update({key: now+TAP for key, count in counts.items() if count > self.counts.get(key, 0)})
        self.sequence, self.counts, self.focused = value["seq"], counts, value["focused"]
        self.held = held if self.focused else set()
        if not self.focused:
            self.taps.clear()
        self.painted, self.language = str(value.get("painted", "")), "de" if value.get("language") == "de" else "en"
        self.seen, self.error = now, None


class Keyboard:
    """The keys of the emulated computer. It lets go of them by itself when nobody renews them."""

    def __init__(self, api):
        self.api, self.held, self.sent = api, set(), 0

    def send(self, wanted, force=False):
        now = time.monotonic()
        if not force and wanted == self.held and (not wanted or now-self.sent < .15):
            return
        self.api.keys(wanted)
        self.held, self.sent = set(wanted), now
