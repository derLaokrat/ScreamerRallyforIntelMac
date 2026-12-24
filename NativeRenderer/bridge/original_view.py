"""The original's own drawing of a race, while the app draws that race itself.

In every step the original places its cameras, shadows and cars, and then hands
the scene to its renderer (78D84 for most cameras, 78EB0 for the one over the
bonnet). Nobody sees that picture behind the app's. Without these two calls a
step takes the emulated computer less than half the time, and its emulated 3dfx
card has almost nothing to do. Everything else in the step stays as it is: the
driving, the opponents, the sounds and all the values that the bridge reads.
"""

CALLS = ((0x34A81, bytes.fromhex("e82a440400")), (0x34A8D, bytes.fromhex("e8f2420400")))
NOTHING = b"\x90"*5
RETURNS_AFTER_NS = 120_000_000      # until a complete picture has gone through its three buffers


class OriginalView:
    """Leaves the calls out and puts them back. Anything unexpected means: hands off."""

    def __init__(self, layout):
        self.layout = layout
        self.hidden = self.unknown = False
        self.returned = 0           # when the original began to draw again

    def write(self, api, hide):
        done = []
        for address, call in CALLS:
            old, new = (call, NOTHING) if hide else (NOTHING, call)
            if not api.replace(self.layout.link(address, 5), old, new):
                for at, call_there in done:
                    api.replace(self.layout.link(at, 5), NOTHING if hide else call_there, call_there if hide else NOTHING)
                return False
            done.append((address, call))
        return True

    def show(self, api, wanted, now):
        """Wanted: whether anybody looks at the original's picture."""
        if wanted != self.hidden or self.unknown:
            return
        if self.write(api, not wanted):
            self.hidden = not wanted
            if wanted:
                self.returned = now
        else:
            self.unknown = True
            print("Another version of the game: it goes on drawing its races", flush=True)

    def missing(self, now):
        """The original's picture is not of this moment."""
        return self.hidden or now-self.returned < RETURNS_AFTER_NS
