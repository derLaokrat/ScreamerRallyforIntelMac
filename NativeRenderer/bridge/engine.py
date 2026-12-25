# SPDX-License-Identifier: GPL-3.0-only
"""The original inside its emulated computer: DOSBox Staging without a window.

It plays the sounds, and everything else about it stays unseen. The bridge reads
its memory through the connection that Tools/Engine/rally.patch adds.
"""
import collections
import fcntl
import hashlib
import os
from pathlib import Path
import re
import shutil
import signal
import socket
import struct
import subprocess
import sys

import game_program
import saved_game
from guest_memory import RAM_SIZE, SUPPORTED_EXECUTABLES, Layout, SnapshotError

GLIDE = "6981a7bd77445be7b360ca367af1e527927db396546db15b69803b16a67676a9"
WAIT_IN_CODE = 0x504DC-0x20000          # the wait between two steps, from the beginning of the code
SESSION = re.compile(r"[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}", re.I)
OLD_SESSIONS = 3
CONFIGURATION = """[sdl]
fullscreen = false
window_size = 640x480
output = texture
[dosbox]
machine = svga_s3
memsize = 16
startup_verbosity = quiet
[cpu]
core = auto
cpu_cycles = max
cpu_cycles_protected = max
[dos]
shell_history_file =
[capture]
capture_dir = {session}/capture
[midi]
mididevice = none
[sblaster]
sbtype = sb16
sbbase = 220
irq = 7
dma = 1
hdma = 5
[voodoo]
voodoo = on
voodoo_memsize = 4
voodoo_threads = auto
[webserver]
webserver_enabled = on
webserver_bind_address = 127.0.0.1
webserver_port = {port}
[autoexec]
@echo off
mount c "."
imgmount d "{disc}" -t iso
c:
cd SR
NATIVE3D.EXE
exit
"""


def digest(path):
    with open(path, "rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def plain(path):
    """A path that can stand in a configuration."""
    if any(letter in str(path) for letter in '"\r\n'):
        raise SnapshotError(f"The game cannot start from a folder with such a name: {path}")
    return path


class Engine:
    def __init__(self, program, content, data, session, sound=True):
        self.program, self.content, self.data, self.session, self.sound = program, content, data, session, sound
        self.game, self.process, self.log, self.lock = data/"Game/SR", None, None, None

    def start(self):
        self.data.mkdir(parents=True, exist_ok=True)
        self.lock = (self.data/".running.lock").open("a+b")
        try:
            fcntl.flock(self.lock.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as error:
            raise SnapshotError("The game is already running") from error
        self.forget_old_sessions()
        source = self.content/"game/SR"
        if digest(source/"STRT3FX.EXE") not in SUPPORTED_EXECUTABLES or digest(source/"GLIDE2X.OVL") != GLIDE:
            raise SnapshotError("Another version of the game")
        if not (self.game/"STRT3FX.EXE").is_file():
            # The game writes into its own folder, so every player gets a copy.
            new = self.data/"Game.new"
            shutil.rmtree(new, ignore_errors=True)
            shutil.copytree(source, new/"SR")
            if saved_game.path(self.game).is_file():        # somebody has played already, without the original
                saved_game.path(new/"SR").parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(saved_game.path(self.game), saved_game.path(new/"SR"))
            shutil.rmtree(self.data/"Game", ignore_errors=True)
            new.rename(self.data/"Game")
        named = saved_game.prepare(self.game)
        (self.game/"NATIVE3D.EXE").write_bytes(game_program.prepared((source/"STRT3FX.EXE").read_bytes(), named))
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as free:
            free.bind(("127.0.0.1", 0))
            self.port = free.getsockname()[1]
        configuration = self.session/"dosbox.conf"
        configuration.write_text(CONFIGURATION.format(session=plain(self.session), port=self.port, disc=plain(self.content/"game/cd/srally.cue")))
        environment = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_RENDER_DRIVER="software")
        environment.pop("SDL_AUDIODRIVER", None)
        if not self.sound:
            environment["SDL_AUDIODRIVER"] = "dummy"
        elif sys.platform == "darwin":
            environment["SDL_AUDIODRIVER"] = "coreaudio"
        self.log = (self.session/"runtime.log").open("wb")
        self.process = subprocess.Popen([str(self.program), "--noprimaryconf", "--nolocalconf", "--conf", str(configuration)],
                                        cwd=self.data/"Game", env=environment, stdout=self.log, stderr=subprocess.STDOUT)

    def running(self):
        return self.process is not None and self.process.poll() is None

    def forget_old_sessions(self):
        """Each run has a folder for its notes. The last few are enough. Nobody else is running, or the lock would be taken."""
        if self.session.parent.name != "Sessions" or not SESSION.fullmatch(self.session.name):
            return
        old = [folder for folder in self.session.parent.iterdir()
               if folder != self.session and SESSION.fullmatch(folder.name) and folder.is_dir() and not folder.is_symlink()]
        for folder in sorted(old, key=lambda folder: folder.stat().st_mtime, reverse=True)[OLD_SESSIONS:]:
            shutil.rmtree(folder, ignore_errors=True)

    def find_program(self, api):
        """Where the pieces of the program have been loaded to, or None as long as they are not all there."""
        memory = api.read(0, RAM_SIZE)
        program = game_program.Program((self.game/"STRT3FX.EXE").read_bytes())
        code_base = None
        at = memory.find(bytes.fromhex("83f8037cf658c3"))
        while at >= 0 and code_base is None:
            wait = at-6
            if memory[wait:wait+2] == b"\x50\xa1" and struct.unpack_from("<I", memory, wait+2)[0] == wait+0x36:
                code_base = wait-WAIT_IN_CODE
            at = memory.find(bytes.fromhex("83f8037cf658c3"), at+1)
        if code_base is None:
            return None
        # The addresses in the code tell where the other pieces are. All of them have to agree.
        code, votes = program.objects[1], collections.defaultdict(collections.Counter)
        for source, (value, base, _, _) in program.addresses.items():
            if code[0] <= source < code[0]+code[1]-4:
                votes[base][struct.unpack_from("<I", memory, code_base+source-code[0])[0]-(value-base)] += 1
        found = {code[0]: code_base}
        for base, size, _ in program.objects:
            if base in votes:
                place, count = votes[base].most_common(1)[0]
                if 0 <= place and place+size <= RAM_SIZE and count >= .9*votes[base].total():
                    found[base] = place
        if found.get(code[0]) != code_base or program.objects[5][0] not in found:
            return None
        return Layout([(base, found[base], size) for base, size, _ in program.objects if base in found])

    def stop(self):
        if self.running():
            self.process.send_signal(signal.SIGTERM)
            try:
                self.process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait(timeout=3)
        for file in (self.log, self.lock):
            if file:
                file.close()
