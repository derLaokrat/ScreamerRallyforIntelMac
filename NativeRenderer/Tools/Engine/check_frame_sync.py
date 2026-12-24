#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check a built engine's synchronized reads without any game files.

Runs a tiny authored DOS program (check_frame_sync.asm.txt) that waits for ticks the
way the games do. The pair of values it publishes only agrees during that wait,
so a read taken at any other moment is recognizably torn. A read that knows the
last step has to bring the next one. The times the engine stamps on its data must
come from the clock of the app. On a Mac the check runs a
second time as if the computer had slept for hours since it was started.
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
from clock_shared import now_ns
from launch_engine import configuration
from live_api import LiveAPI, NotReady, sample_time_ns

HELPER, PAIR = 0x201000, 0x202000
WAIT_STACK = 0x1efff8  # the program's stack top below its return address and saved EAX
PROGRAM = zlib.decompress(base64.b64decode(
    'eNrtl71KA0EUhe/EzU8R2bVRIoij+ACmSWEVSBHSpcwTjNjZpLMQ0iSiy5LSLqwPsKDFBoRsSLFpZCM2dm6hQ9BS'
    '/EEl451NSgsf4H5w5545zJnLlPP189jNp3ZmsiuKwelYDGNDdEYifcgAhHvCxP5Zq5boitaXDmqTrbaZyYM8M7cD'
    '8QxIDoRvgX1vB/bEju3pNcAmDAA49PcsgNcLX2sVO7BAKVzOo3nvRrCWuI4zgF3MAE7xQ0yITlaE1RReH1YNsIdT'
    'S3SqmVaYqzUf/Ct9wIUiB+27GRQm2xij661I7nG55RlYDGuGpWTPK8mK8J8KstyOZTlMA+fJ3DCdW6hvlZj94/UM'
    'HNwuiwKwu1rzrafNj4lrYJs2TJ0oWfPEy01dJRuVXIJjeSOKVFY/xCEIgiAIgiAIgiAI4g/qPf2Vbn0uHb03Rv9O'
    '6X/4L+80HXI='))

# Two clocks count on a Mac since it was started, and only one of them stops while
# it sleeps. This library puts the other one, behind std::chrono::steady_clock,
# three hours ahead for a single process.
SLEEP_SECONDS = 3 * 3600
SLEPT = '''
#include <time.h>
static int slept(clockid_t clock, struct timespec *now) {
    int result = clock_gettime(clock, now);
    if (!result && clock == CLOCK_MONOTONIC_RAW) now->tv_sec += SLEEP_SECONDS;
    return result;
}
__attribute__((used, section("__DATA,__interpose"))) static const struct {
    const void *replacement, *original;
} interposed = {(const void *)slept, (const void *)clock_gettime};
'''
DIFFERENCE = '''
#include <chrono>
#include <cstdio>
#include <ctime>
int main() {
    const long long steady = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    std::printf("%lld", (steady - (long long)clock_gettime_nsec_np(CLOCK_UPTIME_RAW)) / 1000000000);
}
'''


@contextmanager
def slept_mac():
    """Environment for a process that finds itself on a Mac that has slept."""
    with tempfile.TemporaryDirectory() as temporary:
        folder = Path(temporary)
        (folder / 'slept.c').write_text(SLEPT)
        (folder / 'difference.cpp').write_text(DIFFERENCE)
        architectures = ['-arch', 'x86_64', '-arch', 'arm64']
        subprocess.run(['xcrun', 'clang', '-dynamiclib', *architectures, f'-DSLEEP_SECONDS={SLEEP_SECONDS}',
                        folder / 'slept.c', '-o', folder / 'slept.dylib'], check=True)
        subprocess.run(['xcrun', 'clang++', '-std=c++17', *architectures,
                        folder / 'difference.cpp', '-o', folder / 'difference'], check=True)
        environment = {'DYLD_INSERT_LIBRARIES': str(folder / 'slept.dylib')}
        seconds = int(subprocess.run([folder / 'difference'], env={**os.environ, **environment},
                                     check=True, capture_output=True, text=True).stdout)
        if seconds < SLEEP_SECONDS - 1:
            raise RuntimeError(f'This Mac cannot imitate its sleep; the clocks differ by {seconds} s')
        yield environment


def read_pair(api, wait, known=None):
    before = now_ns()
    data, info = api.batch([(PAIR, 8)], HELPER, wait=wait, after=None if known is None else (PAIR, struct.pack('<I', known)))
    if wait:
        # Raises an error when the engine reads another clock than the app.
        sample_time_ns(info, before, now_ns())
    value, complement = struct.unpack('<2I', data[PAIR])
    consistent = value ^ complement == 0xffffffff
    # Recompilers keep guest registers in the processor; they must be current too.
    return value, consistent and (not wait or info['linear_esp'] == WAIT_STACK)


@contextmanager
def running_engine(engine, program, started, extra_environment=()):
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
                           SDL_RENDER_DRIVER='software', SDL_AUDIODRIVER='dummy', **dict(extra_environment))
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


def check(engine, reads, extra_environment=()):
    result = {'consistent': 0, 'torn': 0, 'not_ready': 0}
    with running_engine(engine, PROGRAM, lambda api: read_pair(api, False)[0] > 20, extra_environment) as api:
        for _ in range(reads):
            try:
                result['consistent' if read_pair(api, True)[1] else 'torn'] += 1
            except NotReady:
                result['not_ready'] += 1
        known, result['next'], result['again'] = None, 0, 0
        for _ in range(reads):
            try:
                value = read_pair(api, True, known)[0]
            except NotReady:
                continue
            result['again' if value == known else 'next'] += 1
            known = value
        result['frame_sync'] = api.frame_sync
        # The picture has to come from the same clock.
        age = now_ns() - api.frame()[1]['capture_ns']
        result['picture_age_ms'] = round(age / 1e6)
    return result


def reliable(result, reads):
    # A busy build machine may miss a frame now and then, but never tear one.
    return (not result['torn'] and result['frame_sync'] and result['consistent'] >= .9 * reads
            and result['next'] >= .85 * reads and result['again'] <= .05 * reads and 0 <= result['picture_age_ms'] < 60_000)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--engine', type=Path, required=True)
    parser.add_argument('--reads', type=int, default=300)
    args = parser.parse_args()
    engine = args.engine.expanduser().resolve(strict=True)
    result = check(engine, args.reads)
    print(json.dumps(result))
    if not reliable(result, args.reads):
        raise SystemExit('Synchronized reads are unreliable in this engine')
    if sys.platform == 'darwin':
        with slept_mac() as environment:
            result = check(engine, args.reads, environment)
        print('After sleep:', json.dumps(result))
        if not reliable(result, args.reads):
            raise SystemExit('Synchronized reads are unreliable once the Mac has slept')


if __name__ == '__main__':
    main()
