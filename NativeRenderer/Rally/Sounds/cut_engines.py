#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Engines of real rally cars, cut out of recordings of their starts: cut_engines.py RECORDINGS OUT

RECORDINGS holds the five files of CREDITS.md as they are on Wikimedia Commons. A car that
pulls away turns faster and faster. So the firing of its cylinders is followed through the
recording first. Then every cycle of the engine (two turns) is cut out and stretched to the
same length. The game plays such cycles one after the other at the speed that it needs, and
now and then goes on with another one of the same speed. No loop comes round like that, and
nothing is computed: each cycle is a real one. numpy and ffmpeg have to be there.
"""
from pathlib import Path
import subprocess
import sys
import wave
import numpy as np

RATE, HOP, SIZE = 44100, 441, 1024      # samples a second, between two looks, and for a cycle
# The car in the game: recording, cylinders, the part of it to use, and in some places what the
# firing frequency is (second, Hz), where the picture of the spectrum leaves a doubt.
CARS = {
    "motrail": ("Toyota_WRC_Celica_ST185_GT-Four_(1992)", 4, (.3, 8.6),
                ((.5, 46), (1.5, 60), (2.5, 55), (3, 79), (3.4, 72), (3.9, 66), (4.3, 126), (4.55, 158), (4.9, 140), (5.4, 232), (5.9, 170), (6.15, 141), (6.5, 120), (7.1, 187), (7.5, 130), (8.05, 177))),
    "skendell": ("Ford_Focus_RS_WRC_(2010)", 4, (.7, 13.), ((1, 93), (2.6, 143), (5.8, 168), (8.24, 191), (8.65, 214))),
    "kino": ("Renault_5_Maxi_Turbo_(1985)", 4, (.2, 10.9), ((3.5, 77), (5.1, 108), (6.1, 142), (7, 164), (8.6, 193))),
    "sonell": ("Ford_RS200", 4, (.1, 9.9),
               ((.3, 115), (1, 100), (2, 103), (3, 100), (5.3, 185), (6.6, 150), (7, 150), (7.4, 152), (7.8, 159), (8.2, 185), (8.7, 215), (9.2, 222), (9.6, 200))),
    "shield": ("Audi_Sport_Quattro_S1_(1985)", 5, (.3, 12.6), ()),
}
STEP, LEAST, MOST = 450, 10, 72         # turns a minute between two zones; cycles in a zone
BANDS = [(60*2**(n/2), 60*2**((n+1)/2)) for n in range(15)]


def read(folder, name):
    plain = name.replace("(", "").replace(")", "")
    path = next(path for path in Path(folder).glob("*.ogg") if path.stem.endswith((name, plain)))
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", str(path), "-f", "f32le", "-ar", str(RATE), "-ac", "2", "-"], check=True, capture_output=True).stdout
    return np.frombuffer(raw, "<f4").reshape(-1, 2).astype(float)


def without_wind(sound, lowest=55):
    spectrum, at = np.fft.rfft(sound), np.fft.rfftfreq(len(sound), 1/RATE)
    return np.fft.irfft(spectrum/np.sqrt(1+(lowest/np.maximum(at, 1e-3))**8), len(sound))


def firing(sound, hints, low=45, high=340, step=.5, size=4096):
    """The firing frequency at every hop: the best way through the spectrum, by dynamic programming."""
    padded, count, points = np.pad(sound, size//2), 1+(len(sound)-1)//HOP, 1 << 15
    spectrum = np.array([np.abs(np.fft.rfft(padded[n*HOP:n*HOP+size]*np.hanning(size), points)) for n in range(count)])
    level = np.log(spectrum+1e-3*np.median(spectrum)+1e-9)[:, :int(2600*points/RATE)]
    wide = int(150*points/RATE)
    level -= np.array([np.convolve(np.pad(row, wide, mode="edge"), np.ones(2*wide+1)/(2*wide+1), "valid") for row in level])
    pitch, score = np.arange(low, high, step), 0
    at = lambda f: level[:, np.clip((f*points/RATE).round().astype(int), 0, level.shape[1]-1)]
    for harmonic, weight in ((1, 1.2), (2, 1), (3, .8), (4, .6), (5, .5), (6, .4)):
        score = score+weight*at(harmonic*pitch)-.35*weight*(at((harmonic-.33)*pitch)+at((harmonic+.33)*pitch))
    for second, hint in hints:
        n = int(second*RATE/HOP)
        score[max(n-4, 0):n+5] -= ((pitch-hint)/(.05*hint))**2*.6
    reach, best, back = int(9/step), score[0], np.zeros((count, len(pitch)), int)
    for n in range(1, count):
        moved = np.stack([np.concatenate([np.full(max(-d, 0), -1e9), best[max(d, 0):len(pitch)+min(d, 0)], np.full(max(d, 0), -1e9)])-.1*abs(d)*step for d in range(-reach, reach+1)])
        choice = moved.argmax(0)
        value, jump = moved[choice, np.arange(len(pitch))], best.max()-9     # another gear
        back[n] = np.where(value < jump, best.argmax(), np.arange(len(pitch))+choice-reach)
        best = np.maximum(value, jump)+score[n]
    path = [int(best.argmax())]
    for n in range(count-1, 0, -1):
        path.append(back[n][path[-1]])
    return pitch[np.array(path[::-1])]


def counted(sound, pitch, cylinders):
    """The number of cycles up to each sample, and the firing frequency there."""
    window = np.hanning(9)[1:-1]
    fire = np.interp(np.arange(len(sound)), np.arange(len(pitch))*HOP, np.convolve(np.pad(pitch, 3, mode="edge"), window/window.sum(), "valid"))
    smooth = np.hanning(2*int(RATE*.03)+1)
    for _ in range(2):          # what the firing itself says about the way so far
        turned = sound*np.exp(-2j*np.pi*np.cumsum(fire)/RATE)
        points = 1 << int(np.ceil(np.log2(len(turned)+len(smooth))))
        slow = np.fft.ifft(np.fft.fft(turned, points)*np.fft.fft(smooth, points))[len(smooth)//2:][:len(sound)]
        fire = fire+np.clip(np.gradient(np.unwrap(np.angle(slow)))*RATE/(2*np.pi), -6, 6)
    return np.cumsum(fire)/RATE/cylinders, fire


def cycles(folder, name, cylinders, part, hints):
    """All cycles of a recording, their speed, and how much each is like those around it."""
    both, results = read(folder, name), []
    pitch = firing(without_wind(both.mean(1)), hints)
    for side in (0, 1):         # the microphone that hears the engine better
        sound = without_wind(both[:, side])
        count, fire = counted(sound, pitch, cylinders)
        begin, end = (int(second*RATE) for second in part)
        first, last = int(np.ceil(count[begin])), int(count[end])
        places = np.interp(np.arange(first*SIZE, last*SIZE)/SIZE, count, np.arange(len(sound)))
        cut = np.interp(places, np.arange(len(sound)), sound).reshape(-1, SIZE)
        speed = fire[places.reshape(-1, SIZE)[:, SIZE//2].astype(int)]*120/cylinders
        unit = cut/np.linalg.norm(cut, axis=1, keepdims=True)
        alike = np.array([np.mean([unit[n]@unit[m] for m in range(max(n-4, 0), min(n+5, len(unit))) if m != n]) for n in range(len(unit))])
        results.append((cut, speed, alike))
    return max(results, key=lambda result: np.percentile(result[2], 70))


def runs(chosen):
    """Cycles that follow each other, as pairs of first and last."""
    found, begin = [], None
    for n, good in enumerate([*chosen, False]):
        if good and begin is None:
            begin = n
        elif not good and begin is not None:
            if n-begin >= 3:
                found.append((begin, n))
            begin = None
    return found


def bands(sound, speed):
    """How loud each half octave is, at the speed of the recording."""
    power = np.abs(np.fft.rfft(sound.reshape(-1, SIZE), axis=1))**2
    at = np.arange(power.shape[1])*speed/120
    return np.array([10*np.log10(power[:, (at >= low) & (at < high)].sum()/power.sum()+1e-6) if ((at >= low) & (at < high)).any() else np.nan for low, high in BANDS])


def engine(folder, out, car, name, cylinders, part, hints):
    cut, speed, alike = cycles(folder, name, cylinders, part, hints)
    # The car drives away, but the player sits in it. Neighbours help each other over the noise of the crowd.
    loud = np.sqrt((cut**2).mean(1))
    loud = np.exp(np.convolve(np.pad(np.log(loud), 5, mode="edge"), np.ones(11)/11, "valid"))
    cut = cut/loud[:, None]
    share = np.clip(.95-alike, .05, .62)[:, None]
    around = np.concatenate([cut[:1], cut[:-1]])*.5+np.concatenate([cut[1:], cut[-1:]])*.5
    cut = cut*(1-share)+around*share
    zones = []
    for low in range(int(speed.min()//STEP)*STEP, int(speed.max())+1, STEP):
        inside = (speed >= low) & (speed < low+STEP)
        if inside.sum() < LEAST:
            continue
        for part_of_best in (.6, .75, .9, 1.):          # the clearest ones, if there are enough
            chosen = runs(inside & (alike >= np.quantile(alike[inside], 1-part_of_best)))
            if sum(last-first for first, last in chosen) >= LEAST*2:
                break
        while sum(last-first for first, last in chosen) > MOST:
            chosen.remove(min(chosen, key=lambda run: alike[run[0]:run[1]].mean()))
        chosen = [(first, min(last, len(cut)-1)) for first, last in chosen]
        if sum(last-first for first, last in chosen) >= (LEAST-2 if zones else 6):       # an engine at rest is short
            zones.append((np.mean([speed[first:last].mean() for first, last in chosen]), chosen))
    # Far cars sound dull. Each zone is brought near to what the others say about its speed.
    speeds = np.array([zone for zone, _ in zones])
    heard = np.array([bands(np.concatenate([cut[first:last] for first, last in chosen]).reshape(-1), zone) for zone, chosen in zones])
    words, data = [car, str(SIZE)], []
    for number, (zone, chosen) in enumerate(zones):
        gains = np.zeros(len(BANDS))
        for band in range(len(BANDS)):
            known = np.isfinite(heard[:, band])
            if known[number] and known.sum() > 3:
                line = np.polyval(np.polyfit(speeds[known], heard[known, band], 1), zone)
                gains[band] = np.clip((line-heard[number, band])*.8, -8, 8)
        at = np.arange(SIZE//2+1)*zone/120
        curve = 10**(np.interp(np.log2(np.maximum(at, 30)), [np.log2(np.sqrt(low*high)) for low, high in BANDS], gains)/20)
        pieces = []
        for first, last in chosen:
            piece = cut[first:last+1].reshape(-1)       # with the one that comes next
            spectrum = np.fft.rfft(piece)
            pieces.append(np.fft.irfft(spectrum*np.interp(np.arange(len(spectrum))/(last+1-first), np.arange(SIZE//2+1), curve), len(piece)))
        whole = np.concatenate(pieces)
        data.append(whole*(.17/np.sqrt((whole**2).mean())))
        words.append(f"{zone:.0f}:" + ",".join(str(last-first) for first, last in chosen))
    sound = np.concatenate(data)
    with wave.open(str(out/f"engine-{car}.wav"), "wb") as file:
        file.setnchannels(1)
        file.setsampwidth(2)
        file.setframerate(RATE)
        file.writeframes((np.tanh(sound)*32767).round().astype("<i2").tobytes())
    print(f"{car}: {len(zones)} speeds from {speeds.min():.0f} to {speeds.max():.0f}, {sum(last-first for _, chosen in zones for first, last in chosen)} cycles")
    return " ".join(words)


def main():
    folder, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    (out/"engines.txt").write_text("\n".join(engine(folder, out, car, *facts) for car, facts in CARS.items())+"\n")


if __name__ == "__main__":
    main()
