#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The sounds of a race without its engines: make_sounds.py STUNTRALLY3 350CHEV OUT

The folders are copies of these projects on GitHub: stuntrally/stuntrally3 and Jxstrr0/350Chev.
CREDITS.md says who made what. Loops are cut where their ends fit, and what nobody has recorded
is drawn here. numpy and ffmpeg have to be there. The engines come from cut_engines.py.
"""
from pathlib import Path
import subprocess
import sys
import wave
import numpy as np

RATE = 44100
rng = np.random.default_rng(1998)

LOOPS = {   # name: file, seconds, loudness
    "gravel": ("surface/gravel_10.wav", 1.4, .16), "gravel-fast": ("surface/gravel_20.wav", 1.4, .16),
    "grass": ("surface/grass_10.wav", 2.4, .14), "slide": ("surface/gravel_20.wav", 1.4, .2),
    "squeal": ("surface/tire_squeal_10.wav", 2., .16), "scrape": ("crash/scrap.wav", 2.6, .2),
    }
SHOTS = {"hit-1": "crash/04.wav", "hit-2": "crash/02.wav", "hit-3": "crash/09.wav", "hit-4": "crash/06.wav",
         "hit-5": "crash/07.wav", "hit-6": "crash/08.wav", "hit-7": "crash/11.wav", "dirt-1": "hit/dirt1.wav", "dirt-2": "hit/dirt2.wav",
         "land-1": "vehicle/bump_front1.wav", "land-2": "vehicle/bump_rear1.wav", "gear": "engines/gear_shift4a.wav"}
# From real turbos: what leaves the valve, and what burns in the exhaust when the driver lifts off.
TURBO = {**{f"sigh-{n}": (f"bov{n}", .8) for n in (1, 2, 3, 4)}, **{f"bang-{n}": (f"als{n}", .85) for n in (1, 2, 3, 4)},
         **{f"bang-{n+4}": (f"bf{n}", .8) for n in (1, 2, 3)}}


def read(path):
    with wave.open(str(path)) as file:
        assert file.getnchannels() == 1 and file.getsampwidth() == 2 and file.getframerate() == RATE, path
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


def dull(sound, high):
    spectrum = np.fft.rfft(sound)
    return np.fft.irfft(spectrum/(1+(np.fft.rfftfreq(len(sound), 1/RATE)/high)**4), len(sound))


def texture(sound, begin, seconds, level, fade=.7):
    """A loop of a sound without any events: its end is mixed into its beginning for a while."""
    first, count, ramp = int(begin*RATE), int(seconds*RATE), int(fade*RATE)
    piece = sound[first:first+count+ramp]-sound.mean()
    turn = np.linspace(0, np.pi/2, ramp)
    piece[:ramp] = piece[:ramp]*np.sin(turn)+piece[count:]*np.cos(turn)
    return loud(piece[:count], level)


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
    source, turbos, out = Path(sys.argv[1])/"data/sounds", Path(sys.argv[2])/"sounds", Path(sys.argv[3])
    out.mkdir(parents=True, exist_ok=True)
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
    # Rain around the ear, the same on the roof of a car, and water between a tyre and the road.
    write(out/"rain.wav", texture(read_any(source/"ambient/heavy-rain2-2norm.ogg"), 6, 7.5, .12))
    roof = read_any(source/"ambient/rain5-3close-med.ogg")
    write(out/"rain-roof.wav", texture(dull(roof, 850)-dull(roof, 170), 1, 6, .12))
    water = read(source/"fluids/water_cont.wav")
    write(out/"wet.wav", texture(water, .1, 2.2, .13, .5))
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
