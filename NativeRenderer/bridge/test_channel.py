"""The socket between app and bridge, with an authored app at the other end."""
import json
from pathlib import Path
import socket
import struct
import tempfile
import threading
import time
import unittest

from channel import Channel
from input_lease import InputLease


class App:
    """Listens like the app does."""

    def __init__(self, folder):
        self.path = Path(folder)/"app.sock"
        self.listener = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.listener.bind(str(self.path))
        self.listener.listen(1)
        self.link = None

    def answer(self):
        self.listener.settimeout(2)
        self.link, _ = self.listener.accept()
        self.link.settimeout(2)

    def read(self, size):
        data = b""
        while len(data) < size:
            more = self.link.recv(size-len(data))
            if not more:
                raise EOFError
            data += more
        return data

    def message(self):
        return json.loads(self.read(struct.unpack(">I", self.read(4))[0]))

    def say(self, value, pieces=1):
        data = json.dumps(value).encode()
        data = struct.pack(">I", len(data)) + data
        for n in range(pieces):
            self.link.sendall(data[len(data)*n//pieces:len(data)*(n+1)//pieces])
            time.sleep(.002)

    def close(self):
        for end in (self.link, self.listener):
            if end:
                end.close()


class ChannelTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory(prefix="rally-", dir="/tmp")
        self.app, self.got = App(self.folder.name), []
        self.channel = Channel(self.app.path, self.got.append)

    def tearDown(self):
        self.channel.close()
        self.app.close()
        self.folder.cleanup()

    def wait(self, condition):
        end = time.monotonic()+2
        while not condition() and time.monotonic() < end:
            time.sleep(.002)
        self.assertTrue(condition())

    def test_both_directions_keep_whole_messages(self):
        self.assertTrue(self.channel.send(b'{"seq":1}'))
        self.app.answer()
        big = dict(seq=2, text="ä"*200_000)
        reader = threading.Thread(target=lambda: self.got.append((self.app.message(), self.app.message())))
        reader.start()
        self.assertTrue(self.channel.send(json.dumps(big).encode()))
        reader.join(2)
        self.assertEqual(self.got.pop(), (dict(seq=1), big))
        self.app.say(dict(keys=["up"]), pieces=5)
        self.app.say(dict(keys=[]))
        self.wait(lambda: len(self.got) == 2)
        self.assertEqual(self.got, [dict(keys=["up"]), dict(keys=[])])

    def test_without_an_app_the_file_has_to_do(self):
        self.app.close()
        self.app.path.unlink()
        self.assertFalse(self.channel.send(b"{}"))
        self.assertFalse(self.channel.open)

    def test_an_app_that_left_is_found_again(self):
        self.assertTrue(self.channel.send(b"{}"))
        self.app.answer()
        self.app.link.close()
        self.wait(lambda: not self.channel.open)
        self.channel.tried = float("-inf")
        self.assertTrue(self.channel.send(b'{"seq":9}'))
        self.app.answer()
        self.assertEqual(self.app.message(), dict(seq=9))

    def test_an_app_that_does_not_listen_costs_a_moment_only(self):
        self.channel.send(b"{}")
        self.app.answer()
        before = time.monotonic()
        while self.channel.send(b" "*1_000_000):
            self.assertLess(time.monotonic()-before, 5)
        self.assertFalse(self.channel.open)

    def test_nonsense_ends_the_connection(self):
        self.channel.send(b"{}")
        self.app.answer()
        self.app.link.sendall(struct.pack(">I", 1 << 30))
        self.wait(lambda: not self.channel.open)
        self.assertEqual(self.got, [])


class DirectKeys(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory(prefix="rally-")
        self.path = Path(self.folder.name)/"input.json"
        self.lease = InputLease(self.path, "test")

    def tearDown(self):
        self.folder.cleanup()

    def message(self, seq, keys=(), **more):
        return dict(schema="screamer-input/v1", epoch="test", seq=seq, focused=True, pressed_keys=list(keys), **more)

    def test_a_message_counts_like_the_file(self):
        self.lease.accept(self.message(1, ["up"], original_unseen=True), now=10)
        self.assertEqual((self.lease.desired(10.1), self.lease.original_unseen), ({"up"}, True))
        self.assertEqual(self.lease.desired(10.6), set())          # silence releases the keys
        self.lease.accept(self.message(2, ["nonexistent"]), now=11)
        self.assertEqual(self.lease.desired(11), set())
        self.assertIn("nonexistent", self.lease.error)

    def test_an_old_file_cannot_interfere(self):
        self.path.write_text(json.dumps(self.message(1, ["down"])))
        self.assertEqual(self.lease.desired(10), {"down"})
        self.lease.accept(self.message(2, ["up"]), now=10.1)
        self.path.write_text(json.dumps(self.message(1, ["down", "left"])))
        self.assertEqual(self.lease.desired(10.2), {"up"})
        # Without the socket, the file is what counts again.
        self.assertEqual(self.lease.desired(10.7), {"down", "left"})


if __name__ == "__main__":
    unittest.main()
