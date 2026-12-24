"""The short way between the app and its bridge: a socket instead of files.

Each message is a JSON object after its length in four bytes. The bridge sends
what it publishes, the app its keys. Both sides still understand the files, for
the first moments and in case the socket is gone.
"""
import json
import socket
import struct
import threading
import time

LIMIT = 4*1024*1024
PATIENCE = .25      # seconds for the app to take a message


class Channel:
    def __init__(self, path, received):
        self.path, self.received = str(path), received
        self.socket = None
        self.lock = threading.Lock()
        self.stop = False
        self.tried = float("-inf")

    @property
    def open(self):
        return self.socket is not None

    def connect(self):
        """Now and then, until the app answers."""
        now = time.monotonic()
        if self.open or self.stop or now-self.tried < .2:
            return self.open
        self.tried = now
        link = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            link.settimeout(PATIENCE)
            link.connect(self.path)
        except OSError:
            link.close()
            return False
        self.socket = link
        threading.Thread(target=self.listen, args=(link,), name="rally-channel", daemon=True).start()
        return True

    def send(self, data):
        """Whether the app has the message. Half a message would spoil all that follow."""
        if not self.connect():
            return False
        with self.lock:
            link = self.socket
            try:
                link.sendall(struct.pack(">I", len(data)) + data)
                return True
            except (OSError, AttributeError):
                self.drop(link)
                return False

    def drop(self, link):
        if self.socket is link:
            self.socket = None
        if link is not None:
            link.close()

    def listen(self, link):
        waiting = b""
        try:
            while not self.stop and self.socket is link:
                try:
                    more = link.recv(65536)
                except TimeoutError:
                    continue
                if not more:
                    break
                waiting += more
                while len(waiting) >= 4:
                    size = struct.unpack_from(">I", waiting)[0]
                    if size > LIMIT:
                        return
                    if len(waiting) < 4+size:
                        break
                    message, waiting = waiting[4:4+size], waiting[4+size:]
                    try:
                        self.received(json.loads(message))
                    except ValueError:
                        return
        except OSError:
            pass
        finally:
            self.drop(link)

    def close(self):
        self.stop = True
        self.drop(self.socket)
