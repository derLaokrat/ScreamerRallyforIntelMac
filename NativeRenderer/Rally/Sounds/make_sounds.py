#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The sounds of a race, from freely licensed recordings: make_sounds.py STUNTRALLY3 RALLYE-JS 350CHEV OUT

The folders are copies of these projects on GitHub: stuntrally/stuntrally3, t-MURO/rallye-js and
Jxstrr0/350Chev. CREDITS.md says who made what. Loops are cut where their ends fit, and what
nobody has recorded is drawn here. ffmpeg has to be there.
"""
from pathlib import Path
import subprocess
import sys
import wave
import numpy as np

RATE = 44100
rng = np.random.default_rng(1998)

# Real rally cars, recorded at their starts. Each bank has five places of the run, twenty
# cycles of the engine (two turns) each: file, cylinders, revs, an idling engine of the same kind.
ENGINES = {"motrail": ("celica", 4, (2370, 4230, 4740, 5310, 5610), ("f4t_idle", 722)),
           "skendell": ("focus", 4, (2790, 4290, 5040, 5730, 6420), ("f4t_idle", 722)),
           "kino": ("205", 4, (2310, 3240, 4275, 4920, 5790), ("i4t_idle", 1463)),
           "sonell": ("rs200", 4, (3780, 4770, 6240, 6450, 6900), ("i4t_idle", 1463)),
           "shield": ("quattro", 5, (2900, 4000, 4500, 5000, 6300), ("i5_idle", 998))}
LOOPS = {   # name: file, seconds, loudness
    "gravel": ("surface/gravel_10.wav", 1.4, .16), "gravel-fast": ("surface/gravel_20.wav", 1.4, .16),
    "grass": ("surface/grass_10.wav", 2.4, .14), "slide": ("surface/gravel_20.wav", 1.4, .2), "grass-slide": ("surface/grass_20.wav", 2.4, .2),
    "squeal": ("surface/tire_squeal_10.wav", 2., .16), "scrape": ("crash/scrap.wav", 2.6, .2),
    }
SHOTS = {"hit-1": "crash/04.wav", "hit-2": "crash/02.wav", "hit-3": "crash/09.wav", "hit-4": "crash/06.wav",
         "hit-5": "crash/07.wav", "hit-6": "crash/08.wav", "hit-7": "crash/11.wav", "dirt-1": "hit/dirt1.wav", "dirt-2": "hit/dirt2.wav",
         "land-1": "vehicle/bump_front1.wav", "land-2": "vehicle/bump_rear1.wav", "gear": "engines/gear_shift4a.wav"}
# From real turbos: what leaves the valve, and what burns in the exhaust when the driver lifts off.
TURBO = {**{f"sigh-{n}": (f"bov{n}", .8) for n in (1, 2, 3, 4)}, **{f"bang-{n}": (f"als{n}", .85) for n in (1, 2, 3, 4)},
         **{f"bang-{n+4}": (f"bf{n}", .8) for n in (1, 2, 3)}}


def read(path, rate=RATE):
    with wave.open(str(path)) as file:
        assert file.getnchannels() == 1 and file.getsampwidth() == 2 and file.getframerate() == rate, path
        return np.frombuffer(file.readframes(file.getnframes()), "<i2").astype(float)/32768


def read_any(path):
    """With the help of ffmpeg."""
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", str(path), "-f", "s16le", "-ar", str(RATE), "-ac", "1", "-"], check=True, capture_output=True).stdout
    return np.frombuffer(raw, "<i2").astype(float)/32768


def write(path, sound):
    peak = np.abs(sound).max()
    if peak > .98:
        sound = sound*(.98/peak)
    with wave.open(str(path), "wb") as file:
        file.setnchannels(1)
        file.setsampwidth(2)
        file.setframerate(RATE)
        file.writeframes((np.clip(sound, -1, 1)*32767).round().astype("<i2").tobytes())


def loud(sound, level):
    return sound*(level/max(np.sqrt(np.mean(sound**2)), 1e-9))


def loop(sound, seconds, level):
    """The piece of about this length whose end runs best into its beginning."""
    sound = sound-sound.mean()
    fade, probe = int(.03*RATE), int(.06*RATE)
    most = min(int(seconds*RATE), len(sound)-2*probe-fade)
    best = (-1., 0, most)
    for start in range(probe, max(probe+1, len(sound)-most-probe-fade), int(.05*RATE)):
        head = sound[start:start+probe]
        area = sound[start+int(most*.75):start+most+probe]
        match = np.correlate(area, head, "valid")
        size = np.sqrt(np.convolve(area**2, np.ones(probe), "valid")*np.sum(head**2))+1e-9
        at = int(np.argmax(match/size))
        best = max(best, (float(match[at]/size[at]), start, int(most*.75)+at))
    _, start, length = best
    piece = sound[start:start+length].copy()
    ramp = np.linspace(0, 1, fade)
    # What came before the beginning fades in under the end.
    piece[-fade:] = piece[-fade:]*(1-ramp)+sound[start-fade:start]*ramp if start >= fade else piece[-fade:]
    return loud(piece, level), best[0]


def steady(sound, turns, size):
    """An engine that runs evenly, as whole cycles of `size` samples each."""
    sound = sound-sound.mean()
    nominal = 120/turns*RATE
    count = int(len(sound)*.6/nominal)
    window = sound[:len(sound)-int((count+.4)*nominal)-1]
    lags = np.arange(int((count-.4)*nominal), int((count+.4)*nominal))
    match = [np.dot(sound[lag:lag+len(window)], window)/np.linalg.norm(sound[lag:lag+len(window)]) for lag in lags]
    cycle = lags[int(np.argmax(match))]/count
    whole = int((len(sound)-2)/cycle)
    return np.interp(np.arange(whole*size)*cycle/size, np.arange(len(sound)), sound).reshape(whole, size), 120*RATE/cycle


def write_engine(out, car, bank, cylinders, revs, idle, banks, idles):
    """All cycles of a car in one file, and in engines.txt how to read them."""
    raw, zones, last, words = read(banks/f"{bank}.wav", 24000), [], None, [car]
    slow, turns = steady(read_any(idles/f"{idle[0]}.mp3"), idle[1], 4096)
    zones.append((turns, slow))
    for place, turning in enumerate(revs):
        one = raw[place*30720:place*30720+20*512]
        zones.append((turning, one.reshape(20, 512)))
    data = []
    for turning, cycles in zones:
        cycles = loud(cycles-cycles.mean(), .2)
        # Every cylinder has to fire at the same moment in all of them.
        mean = np.fft.rfft(np.interp((np.arange(1024)+.5)/1024*cycles.shape[1], np.arange(cycles.shape[1]), cycles.mean(0)))
        beat = np.angle(mean[cylinders])/(2*np.pi*cylinders)
        cycles = np.roll(cycles.reshape(-1), round(beat*cycles.shape[1])).reshape(cycles.shape)
        # One more cycle at the end: what would come next.
        data.append(np.concatenate([cycles.reshape(-1), cycles[0]]))
        words.append(f"{turning:.0f}:{cycles.shape[0]}:{cycles.shape[1]}")
    write(out/f"engine-{car}.wav", np.concatenate(data))
    return " ".join(words)


def dull(sound, high):
    spectrum = np.fft.rfft(sound)
    return np.fft.irfft(spectrum/(1+(np.fft.rfftfreq(len(sound), 1/RATE)/high)**4), len(sound))


def shot(sound, level, tail=.04):
    sound = sound-sound.mean()
    first = int(np.argmax(np.abs(sound) > .02*np.abs(sound).max()))
    sound = sound[max(first-40, 0):].copy()
    end = int(tail*RATE)
    sound[-end:] *= np.linspace(1, 0, end)
    return sound*(level/np.abs(sound).max())


def noise(seconds, low, high):
    """Noise between two frequencies."""
    count = int(seconds*RATE)
    spectrum = np.fft.rfft(rng.standard_normal(count))
    at = np.fft.rfftfreq(count, 1/RATE)
    spectrum *= 1/(1+(low/np.maximum(at, 1))**4)/(1+(at/high)**4)
    return np.fft.irfft(spectrum, count)


def tone(seconds, pitch, decay, colour=(1., .35, .12)):
    t = np.arange(int(seconds*RATE))/RATE
    sound = sum(share*np.sin(2*np.pi*pitch*(n+1)*t) for n, share in enumerate(colour))
    return sound*np.exp(-t/decay)*np.minimum(t/.004, 1)*np.minimum((t[-1]-t)/.02, 1)


def snow(seconds):
    """Packed snow: soft, with many small crunches."""
    count = int(seconds*RATE)
    grains = np.zeros(count)
    for at in rng.integers(0, count, int(seconds*420)):
        length = int(rng.integers(60, 420))
        end = min(at+length, count)
        grains[at:end] += rng.standard_normal(end-at)*np.exp(-np.arange(end-at)/(length*.3))*rng.uniform(.2, 1)
    spectrum, at = np.fft.rfft(grains), np.fft.rfftfreq(count, 1/RATE)
    grains = np.fft.irfft(spectrum/(1+(500/np.maximum(at, 1))**2)/(1+(at/5200)**4), count)
    return grains/np.sqrt(np.mean(grains**2))+.6*loud(noise(seconds, 90, 900), 1)


def main():
    source, banks, turbos, out = Path(sys.argv[1])/"data/sounds", Path(sys.argv[2])/"sounds", Path(sys.argv[3])/"sounds", Path(sys.argv[4])
    out.mkdir(parents=True, exist_ok=True)
    (out/"engines.txt").write_text("\n".join(write_engine(out, car, *facts, banks, turbos) for car, facts in ENGINES.items())+"\n")
    for name, (file, level) in TURBO.items():
        write(out/f"{name}.wav", shot(read_any(turbos/f"{file}.mp3"), level))
    for name, (file, seconds, level) in LOOPS.items():
        sound, fit = loop(read(source/file), seconds, level)
        write(out/f"{name}.wav", sound)
        print(f"{name}: {len(sound)/RATE:.2f} s, ends fit {fit:.2f}")
    write(out/"snow.wav", loop(snow(2.6), 2.2, .14)[0])
    write(out/"wind.wav", loop(noise(3.2, 160, 900), 2.8, .14)[0])
    write(out/"wood.wav", loop(dull(read(source/"surface/gravel_05.wav"), 900), 1.4, .16)[0])
    write(out/"asphalt.wav", loop(noise(2.6, 70, 420)+.25*noise(2.6, 700, 1800), 2.2, .12)[0])
    write(out/"stone.wav", loop(read(source/"surface/gravel_05.wav"), 1.4, .15)[0])
    write(out/"sand.wav", loop(dull(read(source/"surface/gravel_10.wav"), 2300)+.35*loud(noise(2, 60, 500), .1)[:len(read(source/"surface/gravel_10.wav"))], 1.4, .16)[0])
    for name, file in SHOTS.items():
        write(out/f"{name}.wav", shot(read(source/file), .9))
    # The countdown, a finished lap, a record, and the menus.
    write(out/"count.wav", .5*tone(.32, 523.25, .11))
    write(out/"go.wav", .5*tone(.9, 1046.5, .3))
    write(out/"lap.wav", .34*np.concatenate([tone(.12, 783.99, .1), tone(.45, 1046.5, .16)]))
    write(out/"best.wav", .34*np.concatenate([tone(.11, 783.99, .1), tone(.11, 987.77, .1), tone(.11, 1174.66, .1), tone(.7, 1567.98, .24)]))
    write(out/"move.wav", .16*tone(.05, 1318.5, .012, (1., .2)))
    write(out/"choose.wav", .2*np.concatenate([tone(.05, 880, .02, (1., .2)), tone(.12, 1318.5, .04, (1., .2))]))
    write(out/"back.wav", .18*np.concatenate([tone(.05, 1046.5, .02, (1., .2)), tone(.1, 698.46, .035, (1., .2))]))


if __name__ == "__main__":
    main()
