#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check a built engine's synchronized reads without any game files.

Runs a tiny authored DOS program (check_frame_sync.asm.txt) that waits for ticks the
way the games do. The pair of values it publishes only agrees during that wait,
so a read taken at any other moment is recognizably torn.
"""
import argparse
import base64
from contextlib import contextmanager
import json
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / 'bridge'), str(ROOT / 'Tools/Execution')]
from launch_engine import configuration
from live_api import LiveAPI, NotReady

HELPER, PAIR = 0x201000, 0x202000
WAIT_STACK = 0x1efff8  # the program's stack top below its return address and saved EAX
PROGRAM = zlib.decompress(base64.b64decode(
    'eNrtl71KA0EUhe/EzU8R2bVRIoij+ACmSWEVSBHSpcwTjNjZpLMQ0iSiy5LSLqwPsKDFBoRsSLFpZCM2dm6hQ9BS'
    '/EEl451NSgsf4H5w5545zJnLlPP189jNp3ZmsiuKwelYDGNDdEYifcgAhHvCxP5Zq5boitaXDmqTrbaZyYM8M7cD'
    '8QxIDoRvgX1vB/bEju3pNcAmDAA49PcsgNcLX2sVO7BAKVzOo3nvRrCWuI4zgF3MAE7xQ0yITlaE1RReH1YNsIdT'
    'S3SqmVaYqzUf/Ct9wIUiB+27GRQm2xij661I7nG55RlYDGuGpWTPK8mK8J8KstyOZTlMA+fJ3DCdW6hvlZj94/UM'
    'HNwuiwKwu1rzrafNj4lrYJs2TJ0oWfPEy01dJRuVXIJjeSOKVFY/xCEIgiAIgiAIgiAI4g/qPf2Vbn0uHb03Rv9O'
    '6X/4L+80HXI='))


def read_pair(api, wait):
    data, info = api.batch([(PAIR, 8)], HELPER, wait=wait)
    value, complement = struct.unpack('<2I', data[PAIR])
    consistent = value ^ complement == 0xffffffff
    # Recompilers keep guest registers in the processor; they must be current too.
    return value, consistent and (not wait or info['linear_esp'] == WAIT_STACK)


@contextmanager
def running_engine(engine, program, started):
    """The API of an engine that runs an authored program in place of the game."""
    with tempfile.TemporaryDirectory() as temporary, socket.socket() as probe:
        run = Path(temporary)
        (run / 'Game/SR').mkdir(parents=True)
        (run / 'Game/SR/NATIVE3D.EXE').write_bytes(program)
        probe.bind(('127.0.0.1', 0))
        port = probe.getsockname()[1]
        probe.close()
        config = run / 'dosbox.conf'
        config.write_text(configuration(run / 'Game', run / 'no-disc.cue', 'hidden', port, run))
        environment = dict(os.environ, SCREAMER_METAL_BRIDGE='1', SDL_VIDEODRIVER='dummy',
                           SDL_RENDER_DRIVER='software', SDL_AUDIODRIVER='dummy')
        with (run / 'engine.log').open('wb') as log:
            process = subprocess.Popen(
                [str(engine), '--noprimaryconf', '--nolocalconf', '--conf', str(config)],
                cwd=run / 'Game', env=environment, stdout=log, stderr=subprocess.STDOUT)
        try:
            api = LiveAPI(f'http://127.0.0.1:{port}', timeout=2)
            deadline = time.monotonic() + 60
            while True:
                try:
                    if started(api):
                        break
                except OSError:
                    pass
                if process.poll() is not None or time.monotonic() > deadline:
                    raise RuntimeError('The test program did not start:\n' +
                                       (run / 'engine.log').read_text(errors='replace')[-3000:])
                time.sleep(.2)
            yield api
        finally:
            process.terminate()
            try:
                process.wait(10)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def check(engine, reads):
    result = {'consistent': 0, 'torn': 0, 'not_ready': 0}
    with running_engine(engine, PROGRAM, lambda api: read_pair(api, False)[0] > 20) as api:
        for _ in range(reads):
            try:
                result['consistent' if read_pair(api, True)[1] else 'torn'] += 1
            except NotReady:
                result['not_ready'] += 1
        result['frame_sync'] = api.frame_sync
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--engine', type=Path, required=True)
    parser.add_argument('--reads', type=int, default=300)
    args = parser.parse_args()
    result = check(args.engine.expanduser().resolve(strict=True), args.reads)
    print(json.dumps(result))
    # A busy build machine may miss a frame now and then, but never tear one.
    if result['torn'] or not result['frame_sync'] or result['consistent'] < .9 * args.reads:
        raise SystemExit('Synchronized reads are unreliable in this engine')


if __name__ == '__main__':
    main()
