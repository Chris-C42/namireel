# SPDX-License-Identifier: GPL-3.0-or-later
"""Makes NamiReel's starter samples for the Drift sampler: eight short original sounds,
16-bit mono 48 kHz WAV, written next to this script.

Everything is synthesised here from scratch (sines, filtered noise, resonators), with a
fixed random seed, so running it again gives the same files byte for byte. Standard library
only. Pitched sounds are tuned to middle C (261.63 Hz), which is the pitch the sampler
assumes; the sub thump is two octaves lower, on C2.

    python3 make_samples.py
"""

import math
import os
import random
import struct
import wave

RATE = 48000
PEAK = 0.8  # every file is normalised to this peak (about -2 dBFS)
C4 = 261.6256
TWO_PI = 2.0 * math.pi
HERE = os.path.dirname(os.path.abspath(__file__))


# --- small building blocks -----------------------------------------------------------


class Biquad:
    """A second-order section with RBJ cookbook coefficients, direct form I."""

    def __init__(self, kind, hz, q):
        w = TWO_PI * hz / RATE
        alpha = math.sin(w) / (2.0 * q)
        c = math.cos(w)
        if kind == "lowpass":
            b0, b1, b2 = (1 - c) / 2, 1 - c, (1 - c) / 2
        elif kind == "highpass":
            b0, b1, b2 = (1 + c) / 2, -(1 + c), (1 + c) / 2
        else:  # band-pass, 0 dB peak
            b0, b1, b2 = alpha, 0.0, -alpha
        a0, a1, a2 = 1 + alpha, -2 * c, 1 - alpha
        self.b = (b0 / a0, b1 / a0, b2 / a0)
        self.a = (a1 / a0, a2 / a0)
        self.x1 = self.x2 = self.y1 = self.y2 = 0.0

    def run(self, x):
        b0, b1, b2 = self.b
        a1, a2 = self.a
        y = b0 * x + b1 * self.x1 + b2 * self.x2 - a1 * self.y1 - a2 * self.y2
        self.x2, self.x1 = self.x1, x
        self.y2, self.y1 = self.y1, y
        return y


class Resonator:
    """A decaying sine mode excited by whatever is fed in: y = b x + c1 y1 - c2 y2."""

    def __init__(self, hz, decay_s):
        r = math.exp(-1.0 / (decay_s * RATE))
        w = TWO_PI * hz / RATE
        self.c1, self.c2 = 2 * r * math.cos(w), r * r
        self.b = math.sin(w)
        self.y1 = self.y2 = 0.0

    def run(self, x):
        y = self.b * x + self.c1 * self.y1 - self.c2 * self.y2
        self.y2, self.y1 = self.y1, y
        return y


def seconds(s):
    return int(s * RATE)


def fade_edges(x, fade_in_s=0.0, fade_out_s=0.02):
    n_in, n_out = seconds(fade_in_s), seconds(fade_out_s)
    n = len(x)
    for i in range(min(n_in, n)):
        x[i] *= 0.5 - 0.5 * math.cos(math.pi * i / n_in)
    for i in range(min(n_out, n)):
        x[n - 1 - i] *= 0.5 - 0.5 * math.cos(math.pi * i / n_out)
    return x


def normalise(x):
    peak = max(abs(v) for v in x) or 1.0
    return [v * PEAK / peak for v in x]


def write(name, x):
    x = normalise(x)
    path = os.path.join(HERE, name)
    frames = b"".join(struct.pack("<h", max(-32767, min(32767, int(round(v * 32767))))) for v in x)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(frames)
    print("%-14s %5.2f s" % (name, len(x) / RATE))


# --- the sounds ----------------------------------------------------------------------


def tine(rng):
    """A struck metal tine: the modes of a bar clamped at one end (1 : 6.27 : 17.55), the
    upper ones dying fast, plus the hammer's brief contact noise."""
    n = seconds(1.6)
    modes = [(1.0, 1.0, 0.85), (2.0, 0.10, 0.35), (6.267, 0.35, 0.09), (17.55, 0.12, 0.025)]
    hammer = Biquad("bandpass", 3200.0, 0.9)
    out = []
    for i in range(n):
        t = i / RATE
        y = 0.0
        for ratio, amp, decay in modes:
            y += amp * math.exp(-t / decay) * math.sin(TWO_PI * C4 * ratio * t)
        if i < seconds(0.004):
            y += 0.25 * hammer.run(rng.uniform(-1, 1)) * (1 - i / seconds(0.004))
        out.append(y)
    return fade_edges(out, 0.0, 0.05)


def chiff(rng):
    """A breathy pipe: a puff of band-passed noise as the note speaks, then a soft tone with
    a little breath left in it."""
    n = seconds(0.9)
    puff = Biquad("bandpass", 2400.0, 1.2)
    breath = Biquad("bandpass", 1800.0, 0.7)
    out = []
    for i in range(n):
        t = i / RATE
        speak = 1.0 - math.exp(-t / 0.035)
        vib = 1.0 + 0.003 * math.sin(TWO_PI * 5.1 * t) * min(1.0, t / 0.3)
        ph = TWO_PI * C4 * t * vib
        tone = math.sin(ph) + 0.22 * math.sin(2 * ph) + 0.06 * math.sin(3 * ph)
        y = 0.7 * speak * tone
        y += 1.6 * math.exp(-t / 0.045) * puff.run(rng.uniform(-1, 1))
        y += 0.12 * breath.run(rng.uniform(-1, 1))
        out.append(y)
    return fade_edges(out, 0.002, 0.08)


def vowel(rng):
    """A sung "ah": a buzzy pulse train through three formant resonances."""
    n = seconds(1.2)
    formants = [(730.0, 8.0, 1.0), (1090.0, 10.0, 0.5), (2440.0, 14.0, 0.25)]
    filters = [(Biquad("bandpass", f, q), g) for f, q, g in formants]
    out = []
    phase = 0.0
    for i in range(n):
        t = i / RATE
        f = C4 * (1.0 + 0.004 * math.sin(TWO_PI * 5.4 * t) * min(1.0, t / 0.25))
        phase += f / RATE
        phase -= math.floor(phase)
        # A smoothed glottal pulse: a sharp close once a cycle, a slow open.
        src = (phase - 0.5) + 0.3 * math.sin(TWO_PI * phase) + 0.01 * rng.uniform(-1, 1)
        y = sum(g * flt.run(src) for flt, g in filters)
        out.append(y * min(1.0, t / 0.04))
    return fade_edges(out, 0.0, 0.1)


def glass(rng):
    """A bowed glass: a nearly pure tone that swells in, two faint upper modes that beat
    slowly, and a shimmer in the level."""
    n = seconds(1.6)
    out = []
    for i in range(n):
        t = i / RATE
        swell = min(1.0, t / 0.25) ** 2
        shimmer = 1.0 + 0.06 * math.sin(TWO_PI * 3.3 * t)
        y = math.sin(TWO_PI * C4 * t)
        y += 0.08 * math.sin(TWO_PI * C4 * 2.32 * t) + 0.07 * math.sin(TWO_PI * C4 * 2.325 * t)
        y += 0.03 * math.sin(TWO_PI * C4 * 4.25 * t)
        y += 0.004 * rng.uniform(-1, 1)
        out.append(y * swell * shimmer)
    return fade_edges(out, 0.0, 0.2)


def sweep(rng):
    """Noise through a resonant band-pass that rises from 200 Hz to 8 kHz and comes back."""
    n = seconds(1.2)
    out = []
    for i in range(n):
        t = i / n
        # Up for two thirds of the time, back down for the rest, on a log scale.
        u = t / 0.66 if t < 0.66 else 1.0 - (t - 0.66) / 0.34
        hz = 200.0 * (40.0 ** u)
        if i % 32 == 0:
            flt_now = Biquad("bandpass", hz, 6.0)
            if i:
                flt_now.x1, flt_now.x2, flt_now.y1, flt_now.y2 = flt.x1, flt.x2, flt.y1, flt.y2
            flt = flt_now
        level = math.sin(math.pi * t) ** 0.5
        out.append(level * flt.run(rng.uniform(-1, 1)))
    return fade_edges(out, 0.005, 0.03)


def knock(rng):
    """A knock on wood: a short tap exciting a handful of quickly damped modes."""
    n = seconds(0.35)
    modes = [Resonator(f, d) for f, d in [(182.0, 0.06), (557.0, 0.04), (1240.0, 0.025), (2310.0, 0.015), (3650.0, 0.008)]]
    gains = [1.0, 0.8, 0.55, 0.35, 0.2]
    tap = Biquad("lowpass", 4000.0, 0.7)
    out = []
    for i in range(n):
        x = tap.run(rng.uniform(-1, 1) * (1 - i / 48.0)) if i < 48 else tap.run(0.0)
        out.append(sum(g * m.run(x) for m, g in zip(modes, gains)))
    return fade_edges(out, 0.0, 0.02)


def stab(rng):
    """A short chord stab: C major seventh on detuned saws, under a closing low-pass."""
    n = seconds(0.8)
    notes = [0, 4, 7, 11, 12]
    voices = []
    for k in notes:
        f = C4 * 2.0 ** (k / 12.0)
        for d in (-0.07, 0.07):
            voices.append([f * 2.0 ** (d / 12.0), rng.random()])
    out = []
    lp1, lp2 = 0.0, 0.0
    for i in range(n):
        t = i / RATE
        y = 0.0
        for v in voices:
            v[1] += v[0] / RATE
            v[1] -= math.floor(v[1])
            y += 2.0 * v[1] - 1.0
        cutoff = 300.0 + 6000.0 * math.exp(-t / 0.09)
        a = math.exp(-TWO_PI * cutoff / RATE)
        lp1 = y + a * (lp1 - y)
        lp2 = lp1 + a * (lp2 - lp1)
        out.append(lp2 * math.exp(-t / 0.32) * min(1.0, t / 0.003))
    return fade_edges(out, 0.0, 0.05)


def sub(rng):
    """A sub thump on C2: a sine that drops in from two octaves up and dies away."""
    n = seconds(0.7)
    f0 = C4 / 4.0
    out = []
    phase = 0.0
    for i in range(n):
        t = i / RATE
        f = f0 * (1.0 + 3.0 * math.exp(-t / 0.018))
        phase += f / RATE
        y = math.sin(TWO_PI * phase) * math.exp(-t / 0.22)
        out.append(math.tanh(1.5 * y))
    return fade_edges(out, 0.0, 0.04)


def main():
    rng = random.Random(20261130)
    for name, make in [
        ("01-tine.wav", tine),
        ("02-chiff.wav", chiff),
        ("03-vowel.wav", vowel),
        ("04-glass.wav", glass),
        ("05-sweep.wav", sweep),
        ("06-knock.wav", knock),
        ("07-stab.wav", stab),
        ("08-sub.wav", sub),
    ]:
        write(name, make(rng))


if __name__ == "__main__":
    main()
