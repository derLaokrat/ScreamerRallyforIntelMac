# SPDX-License-Identifier: GPL-3.0-only
"""The connection to the engine: reading its memory, pressing keys, and letting it stand still.

The engine listens on this computer alone (Tools/Engine/rally-bridge.patch).
"""
import base64
import http.client
import io
import json
import struct
import urllib.error
import urllib.parse

from guest_memory import RAM_SIZE, SnapshotError


class NotReady(SnapshotError):
    pass


def sample_time_ns(info, before, after):
    """When the engine really read. It can spend most of a request waiting for the end of a step."""
    taken = info["taken"]
    if type(taken) is not int or not before <= taken <= after:
        raise SnapshotError("The engine has another clock")
    return taken


class LiveAPI:
    def __init__(self, origin, timeout=.3):
        url = urllib.parse.urlsplit(origin)
        if (url.scheme != "http" or url.hostname not in {"localhost", "127.0.0.1", "::1"}
                or url.username or url.password or url.path not in {"", "/"} or url.query or url.fragment):
            raise SnapshotError("Emulator API must be a plain loopback HTTP origin")
        self.origin, self.timeout = origin.rstrip("/"), timeout
        self.address = (url.hostname, url.port or 80)
        self.connection = None      # stays open from one request to the next

    def request(self, method, path, data=None, headers=None, limit=2*1024*1024, timeout=None):
        headers = dict(headers or {})
        if isinstance(data, dict):
            data = json.dumps(data, separators=(",", ":"), allow_nan=False).encode()
            headers["Content-Type"] = "application/json"
        status, reason, body, response_headers = self.exchange(method, path, data, headers, limit, timeout or self.timeout)
        if status >= 400:
            raise urllib.error.HTTPError(self.origin + path, status, reason, response_headers, io.BytesIO(body))
        if len(body) > limit:
            raise SnapshotError("Emulator API response exceeds its bounded read")
        return body

    def exchange(self, method, path, data, headers, limit, timeout):
        """One request on the open connection, or on a new one if the engine has closed that."""
        while True:
            used = self.connection is not None
            if not used:
                self.connection = http.client.HTTPConnection(*self.address, timeout=timeout)
            connection = self.connection
            try:
                connection.timeout = timeout
                if connection.sock is not None:
                    connection.sock.settimeout(timeout)
                connection.request(method, path, body=data, headers=headers)
                response = connection.getresponse()
                body = response.read(limit + 1)
                if not response.isclosed():     # more than allowed: the rest would precede the next answer
                    self.close()
                return response.status, response.reason, body, response.headers
            except (http.client.HTTPException, OSError) as error:
                self.close()
                if used and isinstance(error, (http.client.RemoteDisconnected, ConnectionError)):
                    continue
                if isinstance(error, OSError):
                    raise
                raise urllib.error.URLError(error) from error

    def close(self):
        connection, self.connection = self.connection, None
        if connection is not None:
            connection.close()

    def read(self, address, size):
        if not isinstance(address, int) or not isinstance(size, int) or address < 0 or size <= 0 or address+size > RAM_SIZE:
            raise SnapshotError("Outside the memory")
        body = self.request("GET", f"/api/v1/memory/{address}/{size}",
                               headers={"Accept": "application/octet-stream"}, limit=size, timeout=2 if size>65536 else None)
        if len(body) != size:
            raise SnapshotError("Not all of the memory came")
        return body

    def replace(self, address, expected, data):
        """Write where exactly the expected bytes stand. The emulator compares and writes in one step."""
        if not isinstance(address, int) or address < 0 or not 0 < len(data) == len(expected) <= 4096 or address+len(data) > RAM_SIZE:
            raise SnapshotError("Outside the memory")
        try:
            self.request("PUT", f"/api/v1/memory/{address}", bytes(data), limit=65536, timeout=2,
                         headers={"Content-Type": "application/octet-stream", "If-Match": base64.b64encode(expected).decode()})
        except urllib.error.HTTPError as error:
            if error.code == 412:
                return False
            raise
        return True

    def batch(self, ranges, helper, *, wait="step", full=False, after=None):
        """Several places at one moment.

        wait: "step" for the end of the next step of the game, "held" while it
        stands still there, None for whatever it does just now. after: a place
        and its bytes in a step that is known already; the next one is meant.
        """
        request = {"ranges": [{"address": int(address), "size": int(size)} for address, size in ranges]}
        if wait:
            request["require_eip_ranges"] = [{"address": helper+offset, "size": 1} for offset in (1, 6, 9)]
        if wait == "step":
            request["frame_sync"] = True
            if after:
                request["after"] = {"address": int(after[0]), "data": base64.b64encode(after[1]).decode()}
        try:
            body = self.request("POST", "/api/v1/rally/read", request, limit=24*1024*1024 if full else 2*1024*1024, timeout=3 if full else None)
        except urllib.error.HTTPError as error:
            if error.code in (409, 503):
                raise NotReady("The game is not between two steps") from error
            raise
        result = json.loads(body)
        if wait == "step" and (result.get("frame_sync") is not True or result.get("linear_eip") != helper+6):
            raise SnapshotError("The engine answered at another place")
        if not isinstance(result.get("ranges"), list) or len(result["ranges"]) != len(ranges):
            raise SnapshotError("The engine answered something else")
        decoded = {}
        for (address, size), item in zip(ranges, result["ranges"]):
            raw = base64.b64decode(item["data"], validate=True)
            if item.get("address") != address or len(raw) != size:
                raise SnapshotError("The engine answered something else")
            decoded[address] = raw
        stack = base64.b64decode(result["stack"]["data"], validate=True)
        if len(stack) < 8:
            raise SnapshotError("The engine sent no stack")
        return decoded, {"taken": result["capture_ns"], "stack": int(result["stack"]["address"]), "caller": struct.unpack_from("<I", stack, 4)[0]}

    def hold(self, seconds):
        """Let the emulated computer stand still at the end of a step, for so long at most. 0 goes on."""
        return json.loads(self.request("POST", "/api/v1/rally/hold", {"milliseconds": round(seconds*1000)}, limit=4096)).get("held") is True

    def keys(self, pressed):
        self.request("POST", "/api/v1/rally/keys", {"pressed_keys": sorted(pressed), "release_all": not pressed}, limit=65536)
