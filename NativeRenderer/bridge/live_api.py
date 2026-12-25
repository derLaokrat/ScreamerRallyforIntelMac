# SPDX-License-Identifier: GPL-3.0-only
"""The connection to the engine: reading its memory, pressing keys, and letting it stand still.

The engine listens on this computer alone (Tools/Engine/rally.patch).
"""
import base64
import http.client
import json
import struct

from guest_memory import RAM_SIZE, SnapshotError

HEAD = struct.Struct("<Q2I")    # before the bytes of a reading: when it was taken, the stack, and who called the wait


class NotReady(SnapshotError):
    pass


def sample_time_ns(info, before, after):
    """When the engine really read. It can spend most of a request waiting for the end of a step."""
    taken = info["taken"]
    if type(taken) is not int or not before <= taken <= after:
        raise SnapshotError("The engine has another clock")
    return taken


class LiveAPI:
    """One connection, which stays open from one request to the next. Every thread needs its own."""

    def __init__(self, port, timeout=.3):
        self.port, self.timeout, self.connection = port, timeout, None

    def request(self, method, path, data=None, limit=2 << 20, timeout=None):
        """The status of the answer and what is in it. An OSError when the engine is not there."""
        body = None if data is None else json.dumps(data, separators=(",", ":"), allow_nan=False).encode()
        while True:
            used = self.connection is not None
            if not used:
                self.connection = http.client.HTTPConnection("127.0.0.1", self.port)
            connection = self.connection
            try:
                connection.timeout = timeout or self.timeout
                if connection.sock is not None:
                    connection.sock.settimeout(connection.timeout)
                connection.request(method, path, body=body, headers={"Content-Type": "application/json"} if body else {})
                response = connection.getresponse()
                answer = response.read(limit+1)
            except (http.client.HTTPException, OSError) as error:
                self.close()
                if used and isinstance(error, (http.client.RemoteDisconnected, ConnectionError)):
                    continue        # the engine had closed it in the meantime
                raise error if isinstance(error, OSError) else ConnectionError(str(error)) from error
            if len(answer) > limit:
                self.close()        # the rest would precede the next answer
                raise SnapshotError("The engine answered more than was asked")
            return response.status, answer

    def ask(self, *arguments, **options):
        status, answer = self.request(*arguments, **options)
        if status == 409:
            raise NotReady("The game is not between two steps")
        if status != 200:
            raise SnapshotError(f"The engine refused: {status} {answer[:200].decode(errors='replace')}")
        return answer

    def close(self):
        connection, self.connection = self.connection, None
        if connection is not None:
            connection.close()

    def read(self, address, size):
        """One place, whatever the game does at the moment."""
        return self.batch([(address, size)], None, when="now", full=True)[0][address]

    def batch(self, ranges, wait, *, when="step", full=False, after=None):
        """Several places at one moment.

        when: "step" for the end of the next step of the game, "held" while it stands
        still there, "now" for whatever it does. wait: where the game waits between two
        steps. after: a place and its bytes in a step that is known already; the next
        one is meant.
        """
        ranges = [(int(address), int(size)) for address, size in ranges]
        if any(address < 0 or size <= 0 or address+size > RAM_SIZE for address, size in ranges):
            raise SnapshotError("Outside the memory")
        request = {"when": when, "ranges": ranges}
        if when != "now":
            request["wait"] = wait
        if after:
            request["after"] = [int(after[0]), base64.b64encode(after[1]).decode()]
        length = HEAD.size+sum(size for _, size in ranges)
        answer = self.ask("POST", "/api/v1/rally/read", request, limit=max(length, 4096), timeout=3 if full else None)
        if len(answer) != length:
            raise SnapshotError("The engine answered something else")
        taken, stack, caller = HEAD.unpack_from(answer)
        data, at = {}, HEAD.size
        for address, size in ranges:
            data[address] = answer[at:at+size]
            at += size
        return data, {"taken": taken, "stack": stack, "caller": caller}

    def hold(self, seconds):
        """Let the emulated computer stand still at the end of a step, for so long at most. 0 goes on."""
        return json.loads(self.ask("POST", "/api/v1/rally/hold", {"milliseconds": round(seconds*1000)}))["held"] is True

    def keys(self, down):
        self.ask("POST", "/api/v1/rally/keys", {"down": sorted(down)})
