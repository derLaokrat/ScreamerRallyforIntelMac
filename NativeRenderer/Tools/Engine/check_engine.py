#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check what a built engine does for the bridge, without any file of the game.

Runs a tiny authored DOS program (check_engine.asm.txt) that waits for ticks the way
the game does. The pair of values it publishes only agrees during that wait, so a
read taken at any other moment is recognizably torn. A read that knows the last
step has to bring the next one. While the engine stands still, everything stays as
it is, and afterwards the program goes on at its usual pace. Keys that do not exist
are refused. The times the engine stamps on its data must come from the clock of the
app. On a Mac the check runs a second time as if the computer had slept for hours
since it was started.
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
sys.path.insert(0, str(ROOT / 'bridge'))
from clock_shared import now_ns
from engine import CONFIGURATION
from live_api import LiveAPI, NotReady, sample_time_ns

HELPER, PAIR = 0x201000, 0x202000
STEPS_PER_SECOND = 60  # of the program, on a computer that is fast enough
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


def read_pair(api, when, known=None):
    before = now_ns()
    data, info = api.batch([(PAIR, 8)], HELPER, when=when, after=None if known is None else (PAIR, struct.pack('<I', known)))
    sample_time_ns(info, before, now_ns())      # raises an error when the engine reads another clock than the app
    value, complement = struct.unpack('<2I', data[PAIR])
    # Recompilers keep registers in the processor; the place on the stack must be current too.
    return value, value ^ complement == 0xffffffff and (when != 'step' or info['stack'] == WAIT_STACK)


def read_step(api, known=None):
    """The next step, also of a Mac that is busy with something else for a moment."""
    until = time.monotonic() + 2
    while True:
        try:
            return read_pair(api, 'step', known)
        except NotReady:
            if time.monotonic() > until:
                raise


@contextmanager
def running_engine(engine, extra_environment=()):
    """The connection to an engine that runs the authored program in place of the game."""
    with tempfile.TemporaryDirectory() as temporary, socket.socket() as probe:
        run = Path(temporary)
        (run / 'Game/SR').mkdir(parents=True)
        (run / 'Game/SR/NATIVE3D.EXE').write_bytes(PROGRAM)
        probe.bind(('127.0.0.1', 0))
        port = probe.getsockname()[1]
        probe.close()
        config = run / 'dosbox.conf'
        config.write_text(CONFIGURATION.format(session=run, port=port, disc=run / 'no-disc.cue'))
        environment = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_RENDER_DRIVER='software', SDL_AUDIODRIVER='dummy', **dict(extra_environment))
        with (run / 'engine.log').open('wb') as log:
            process = subprocess.Popen(
                [str(engine), '--noprimaryconf', '--nolocalconf', '--conf', str(config)],
                cwd=run / 'Game', env=environment, stdout=log, stderr=subprocess.STDOUT)
        try:
            api = LiveAPI(port, timeout=2)
            deadline = time.monotonic() + 60
            while True:
                try:
                    if read_pair(api, 'now')[0] > 20:
                        break
                except (OSError, ValueError):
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


def stand_still(api):
    """Three times: stop, look often, go on. Returns what was wrong and how fast it went on."""
    wrong, paces = [], []
    for seconds in (.3, .8, .1):
        until = time.monotonic() + .5
        while not api.hold(5):
            if time.monotonic() > until:
                return ['it did not stand still'], paces
            time.sleep(.001)
        first, good = read_pair(api, 'held')
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if read_pair(api, 'held') != (first, True) or not good:
                wrong.append('something changed meanwhile')
            time.sleep(.01)
        api.hold(0)
        # No time is made up for: the next second has as many steps as any other.
        read_step(api, first)
        began, value = time.monotonic(), read_step(api)[0]
        while time.monotonic() - began < 1:
            last = read_step(api)[0]
        paces.append((last - value) / (time.monotonic() - began))
    return wrong, paces


def knows_its_keys(api):
    for down in ({'enter', 'up'}, {'z', 'f12'}, ()):
        api.keys(down)
    try:
        api.keys({'no such key'})
    except NotReady:
        return False
    except ValueError:
        return True
    return False


def check(engine, reads, extra_environment=()):
    result = {'consistent': 0, 'torn': 0, 'not_ready': 0, 'next': 0, 'again': 0}
    with running_engine(engine, extra_environment) as api:
        began, first = time.monotonic(), read_step(api)[0]
        for _ in range(reads):
            try:
                result['consistent' if read_pair(api, 'step')[1] else 'torn'] += 1
            except NotReady:
                result['not_ready'] += 1
        known = None
        for _ in range(reads):
            try:
                value = read_pair(api, 'step', known)[0]
            except NotReady:
                continue
            result['again' if value == known else 'next'] += 1
            known = value
        pace = (known - first) / (time.monotonic() - began)
        result['wrong while it stood still'], paces = stand_still(api)
        result['keys'] = knows_its_keys(api)
        result['pace'], result['paces after standing still'] = round(pace, 1), [round(value, 1) for value in paces]
    return result


def reliable(result, reads):
    # A busy machine may miss a step now and then, but never tear one.
    return (result['keys'] and not result['torn'] and result['consistent'] >= .9 * reads and result['next'] >= .85 * reads and result['again'] <= .05 * reads
            and not result['wrong while it stood still'] and len(result['paces after standing still']) == 3
            and all(value < 1.1 * STEPS_PER_SECOND for value in result['paces after standing still']))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--engine', type=Path, required=True)
    parser.add_argument('--reads', type=int, default=300)
    args = parser.parse_args()
    engine = args.engine.expanduser().resolve(strict=True)
    result = check(engine, args.reads)
    print(json.dumps(result))
    if not reliable(result, args.reads):
        raise SystemExit('This engine is of no use to the bridge')
    if sys.platform == 'darwin':
        with slept_mac() as environment:
            result = check(engine, args.reads, environment)
        print('After sleep:', json.dumps(result))
        if not reliable(result, args.reads):
            raise SystemExit('This engine is of no use once the Mac has slept')


if __name__ == '__main__':
    main()
