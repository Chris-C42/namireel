# SPDX-License-Identifier: GPL-3.0-or-later
"""Makes NamiReel's shipped textures: twelve sounds for the samplers, nine of them long and
slowly changing, three short and played. 16-bit mono WAV at 24 kHz (they hold little above
10 kHz, and the app travels over Wi-Fi), written next to this script.

Everything is synthesised here from scratch (sines, filtered noise, resonators, a small
reverb), with a fixed seed for each sound, so running it again gives the same files. Standard
library only. Pitched sounds are tuned to middle C (261.63 Hz), which is the pitch the samplers
assume. The long ones are loops: their end runs into their start, so a held note can go round.

    python3 make_textures.py [NAME...]
"""

import math
import os
import random
import struct
import sys
import wave

RATE = 24000
PEAK = 0.8  # every file is normalised to this peak (about -2 dBFS), as the starter samples are
C4 = 261.6256
TAU = 2.0 * math.pi
HERE = os.path.dirname(os.path.abspath(__file__))
sin, cos, exp, pi = math.sin, math.cos, math.exp, math.pi


def count(s):
    return int(s * RATE)


class Band:
    """A resonant band-pass (two-pole state variable) whose frequency may move."""

    def __init__(self, hz, q):
        self.lo = self.bp = 0.0
        self.k = 1.0 / q
        self.tune(hz)

    def tune(self, hz):
        self.g = math.tan(pi * min(hz, 0.45 * RATE) / RATE)

    def run(self, x):
        g, k = self.g, self.k
        hp = (x - (k + g) * self.bp - self.lo) / (1.0 + g * (g + k))
        v = g * hp
        bp = v + self.bp
        self.bp = v + bp
        w = g * bp
        lo = w + self.lo
        self.lo = w + lo
        self.low = lo
        return bp * k


def wander(rng, n, step_s, lo, hi, loop=None):
    """A smooth random line of n samples between lo and hi, a new target every step_s. With
    `loop`, its targets go round after that many samples."""
    step = count(step_s)
    points = n // step + 3
    if loop:
        step = max(1, loop // max(2, round(loop / step)))
        around = loop // step
        first = [rng.uniform(lo, hi) for _ in range(around)]
        targets = [first[i % around] for i in range(n // step + 3)]
    else:
        targets = [rng.uniform(lo, hi) for _ in range(points)]
    out = []
    for i in range(n):
        k, f = divmod(i, step)
        u = 0.5 - 0.5 * cos(pi * f / step)
        out.append(targets[k] + (targets[k + 1] - targets[k]) * u)
    return out


def space(x, seconds, mix, damp=0.35):
    """A small reverb: four crossed delay lines, each losing some of its top."""
    lens = [count(t) for t in (0.0297, 0.0371, 0.0411, 0.0533)]
    lines = [[0.0] * m for m in lens]
    gains = [10.0 ** (-3.0 * m / RATE / seconds) for m in lens]
    at = [0, 0, 0, 0]
    low = [0.0] * 4
    out = []
    for v in x:
        r = []
        for k in range(4):
            y = lines[k][at[k]]
            low[k] += (1.0 - damp) * (y - low[k])
            r.append(low[k] * gains[k])
        a, b, c, d = r
        half = 0.5 * (a + b + c + d)
        for k in range(4):
            lines[k][at[k]] = v + half - r[k]
            at[k] = (at[k] + 1) % lens[k]
        out.append(v * (1.0 - mix) + 0.5 * mix * (a - b + c - d))
    return out


def looped(x, n):
    """Folds what runs past n back over the start with an equal-power fade, so the end meets it."""
    over = len(x) - n
    out = x[:n]
    for i in range(over):
        u = (i + 0.5) / over * pi / 2.0
        out[i] = x[i] * sin(u) + x[n + i] * cos(u)
    return out


def fade_out(x, s):
    n = count(s)
    for i in range(min(n, len(x))):
        x[len(x) - 1 - i] *= 0.5 - 0.5 * cos(pi * i / n)
    return x


# --- the long ones --------------------------------------------------------------------


def harbour_drone(rng):
    """A low engine note a long way off: C2 to C5 harmonics, each breathing by itself, in pairs a
    fraction of a hertz apart."""
    n, m = count(5.0), count(5.8)
    out = [0.0] * m
    for k in (1, 2, 3, 4, 5, 6, 8, 10, 12, 16):
        level = wander(rng, m, 0.9, 0.15, 1.0)
        for side in (-1, 1):
            f = C4 / 4.0 * k * (1.0 + side * 0.0008 * rng.uniform(0.5, 1.5))
            ph, amp = rng.random() * TAU, 0.9 / k ** 0.75
            w = TAU * f / RATE
            for i in range(m):
                out[i] += amp * level[i] * sin(ph + w * i)
    return looped(space(out, 2.5, 0.35), n)


def far_choir(rng):
    """Many voices holding C, singing slowly from "oo" to "ah" and back."""
    n, m = count(4.5), count(5.3)
    src = [0.0] * m
    for v in range(9):
        f0 = C4 * (0.5 if v % 3 == 0 else 1.0) * 2.0 ** (rng.uniform(-9, 9) / 1200.0)
        rate, ph = rng.uniform(4.6, 5.9), rng.random()
        vib = rng.random() * TAU
        for i in range(m):
            ph += f0 * (1.0 + 0.006 * sin(vib + TAU * rate * i / RATE)) / RATE
            ph -= math.floor(ph)
            src[i] += (ph - 0.5) + 0.3 * sin(TAU * ph)
    forms = [((320, 730), 7.0, 1.0), ((800, 1150), 9.0, 0.6), ((2300, 2500), 12.0, 0.22)]
    filters = [Band(a, q) for (a, _), q, _ in forms]
    out = []
    for i in range(m):
        if i % 32 == 0:
            open_ = 0.5 - 0.5 * cos(TAU * i / n)
            for flt, ((a, b), _, _) in zip(filters, forms):
                flt.tune(a + (b - a) * open_)
        x = src[i] + 0.12 * rng.uniform(-1, 1)
        out.append(sum(g * flt.run(x) for flt, (_, _, g) in zip(filters, forms)))
    return looped(space(out, 2.0, 0.4), n)


def bowed_iron(rng):
    """A rusty bar drawn with a bow: its modes come up and give way to one another."""
    n, m = count(4.0), count(4.8)
    out = [0.0] * m
    for ratio in (1.0, 1.002, 2.756, 2.761, 5.404, 8.93):
        level = wander(rng, m, 0.55, 0.0, 1.0)
        w, ph = TAU * C4 * ratio / RATE, rng.random() * TAU
        amp = 1.0 / ratio ** 0.9
        for i in range(m):
            out[i] += amp * level[i] ** 2 * sin(ph + w * i)
    grit = [Band(C4 * r, 40.0) for r in (1.0, 2.756, 5.404)]
    push = wander(rng, m, 0.35, 0.0, 1.0)
    for i in range(m):
        x = rng.uniform(-1, 1) * push[i]
        out[i] += 1.8 * sum(b.run(x) for b in grit)
    return looped(space(out, 2.2, 0.35), n)


def tide_wash(rng):
    """Two waves coming in over shingle and drawing back, in four bands of noise."""
    n, m = count(4.0), count(4.6)
    bands = [(260.0, 0.8, 0.0, 1.0), (700.0, 0.9, 0.08, 0.8), (1900.0, 0.9, 0.2, 0.55), (5200.0, 0.8, 0.32, 0.4)]
    filters = [Band(f, q) for f, q, _, _ in bands]
    drift = wander(rng, m, 0.4, 0.6, 1.0)
    out = []
    for i in range(m):
        x, y = rng.uniform(-1, 1), 0.0
        for flt, (_, _, late, g) in zip(filters, bands):
            u = (2.0 * i / n - late) % 1.0
            level = (u / 0.35) ** 2 if u < 0.35 else exp(-(u - 0.35) * 4.2)
            y += g * (0.05 + level) * flt.run(x)
        out.append(y * drift[i])
    return looped(out, n)


def rain_on_slate(rng):
    """Drops on a slate roof, each a tap on one of a few small notes of C's pentatonic."""
    n = count(3.5)
    out = [0.0] * n
    notes = [C4 * r for r in (2.0, 2.25, 2.5, 3.0, 10.0 / 3.0, 4.0, 5.0, 6.0)]
    for _ in range(120):
        at, f = rng.randrange(n), rng.choice(notes) * 2.0 ** (rng.uniform(-6, 6) / 1200.0)
        amp, decay = rng.uniform(0.1, 1.0) ** 2, rng.uniform(0.015, 0.09)
        w = TAU * f / RATE
        for i in range(count(decay * 6.0)):
            t = i / RATE
            out[(at + i) % n] += amp * exp(-t / decay) * sin(w * i * (1.0 + 0.04 * exp(-t / 0.006)))
    hiss = Band(3800.0, 0.6)
    for i in range(n):
        out[i] += 0.05 * hiss.run(rng.uniform(-1, 1))
    wet = space(out + out, 1.4, 0.35)   # the second time round holds the first one's tail
    return wet[n:]


def drowned_bells(rng):
    """Bells under water on worn tape: five strikes of a C bell, its pitch swimming."""
    n = count(4.0)
    partials = [(0.5, 0.5, 2.2), (1.0, 1.0, 1.5), (1.183, 0.5, 1.1), (1.506, 0.35, 0.9), (2.0, 0.6, 0.8), (2.514, 0.25, 0.5),
                (3.011, 0.18, 0.35)]
    swim = wander(rng, 2 * n, 0.45, -14.0, 14.0, loop=n)
    out = [0.0] * (2 * n)
    for at_s, step, amp in ((0.0, 0, 1.0), (0.9, 7, 0.6), (1.7, 12, 0.7), (2.4, 4, 0.5), (3.2, 7, 0.55)):
        for turn in (0, n):
            at = count(at_s) + turn
            for ratio, g, decay in partials:
                f, ph = C4 * 2.0 ** (step / 12.0) * ratio, 0.0
                if f > 5000.0:
                    continue
                for i in range(at, 2 * n):
                    t = (i - at) / RATE
                    ph += TAU * f * (1.0 + swim[i] * 0.000578) / RATE
                    out[i] += amp * g * min(1.0, t / 0.006) * exp(-t / decay) * sin(ph)
    return space(out, 2.4, 0.45, 0.55)[n:]


def ice_creak(rng):
    """Pack ice working: creaks that slide in pitch, over a low groan on C."""
    n, m = count(3.0), count(3.5)
    out = [0.0] * m
    level = wander(rng, m, 0.5, 0.3, 1.0)
    for i in range(m):
        t = i / RATE
        out[i] = 0.16 * level[i] * (sin(TAU * C4 / 4.0 * t) + 0.5 * sin(TAU * C4 / 2.0 * 1.003 * t))
    for _ in range(13):
        at, long_ = rng.randrange(m - count(0.5)), rng.uniform(0.12, 0.5)
        f0, bend = C4 * rng.choice((1.0, 1.5, 2.0, 3.0)), rng.uniform(-0.35, 0.5)
        crack, ph, amp = rng.uniform(28.0, 70.0), 0.0, rng.uniform(0.3, 0.9)
        body = Band(f0 * 2.2, 5.0)
        for i in range(count(long_)):
            u = i / (long_ * RATE)
            ph += crack * (1.0 + bend * u) / RATE
            tick = 1.0 if ph >= 1.0 else 0.0
            ph -= math.floor(ph)
            body.g = math.tan(pi * f0 * 2.2 * (1.0 + bend * u) / RATE)
            out[at + i] += amp * sin(pi * u) * 9.0 * body.run(tick + 0.03 * rng.uniform(-1, 1))
    return looped(space(out, 2.6, 0.45), n)


def fog_organ(rng):
    """A reed organ heard through fog: a C and its fifth, the stops drawn and pushed in turn."""
    n, m = count(4.0), count(4.8)
    out = [0.0] * m
    for f, amp in ((0.5, 0.8), (1.0, 1.0), (1.5, 0.5), (2.0, 0.6), (3.0, 0.35), (4.0, 0.3), (6.0, 0.15), (8.0, 0.1)):
        level = wander(rng, m, 0.7, 0.05, 1.0)
        for cents in (-5.0, 0.0, 6.0):
            w, ph = TAU * C4 * f * 2.0 ** ((cents + rng.uniform(-1, 1)) / 1200.0) / RATE, rng.random() * TAU
            for i in range(m):
                y = sin(ph + w * i)
                out[i] += amp * level[i] * (y + 0.22 * y * y * y)
    air = Band(1500.0, 0.7)
    for i in range(m):
        out[i] += 0.22 * air.run(rng.uniform(-1, 1))
    return looped(space(out, 1.8, 0.35), n)


def short_wave(rng):
    """A radio at night: a carrier's whistle finding C, code behind it, static in front."""
    n, m = count(3.0), count(3.5)
    tone = wander(rng, m, 0.5, -1.0, 1.0)
    fade = wander(rng, m, 0.3, 0.25, 1.0)
    hiss, ph, code, key = Band(2400.0, 0.8), 0.0, 0.0, 0
    out = []
    for i in range(m):
        if i % count(0.07) == 0:
            key = 1 if rng.random() < 0.45 else 0
        code += 0.01 * (key - code)
        ph += TAU * C4 * 2.0 * 2.0 ** (tone[i] ** 3 * 0.8) / RATE
        crackle = rng.uniform(-6, 6) if rng.random() < 0.0012 else 0.0
        y = 0.5 * sin(ph) + 0.28 * code * sin(TAU * C4 * 3.0 * i / RATE)
        out.append(y * fade[i] + 0.8 * hiss.run(rng.uniform(-1, 1) + crackle) * (1.3 - fade[i]))
    return looped(out, n)


# --- the short ones -------------------------------------------------------------------


def felt_key(rng):
    """An upright piano's C with felt over the strings, close enough to hear the hammer."""
    n = count(1.8)
    out = [0.0] * n
    for k in range(1, 11):
        stiff = k * math.sqrt(1.0 + 0.0004 * k * k)
        for cents in (-1.2, 0.9):
            w = TAU * C4 * stiff * 2.0 ** (cents / 1200.0) / RATE
            amp, decay = 0.5 / k ** 1.7, 1.1 / k ** 0.8
            for i in range(n):
                t = i / RATE
                out[i] += amp * exp(-t / decay) * min(1.0, t / 0.004) * sin(w * i)
    thud, wood = Band(180.0, 1.5), Band(900.0, 2.0)
    for i in range(count(0.08)):
        x = rng.uniform(-1, 1) * exp(-i / RATE / 0.012)
        out[i] += 0.5 * thud.run(x) + 0.12 * wood.run(x)
    return fade_out(space(out, 0.9, 0.18), 0.25)


def shell_flute(rng):
    """Breath across a shell's edge: a hollow C with air round it."""
    n = count(1.4)
    air, edge = Band(C4 * 2.0, 6.0), Band(3000.0, 0.8)
    out, ph = [], 0.0
    for i in range(n):
        t = i / RATE
        ph += TAU * C4 * (1.0 + 0.004 * sin(TAU * 4.8 * t) * min(1.0, t / 0.5) - 0.02 * exp(-t / 0.03)) / RATE
        x = rng.uniform(-1, 1)
        speak = min(1.0, t / 0.008)
        y = (1.0 - exp(-t / 0.05)) * (sin(ph) + 0.12 * sin(3.0 * ph)) + 1.1 * air.run(x)
        out.append(speak * (y + (0.10 + 0.6 * exp(-t / 0.05)) * edge.run(x)))
    return fade_out(space(out, 1.0, 0.2), 0.3)


def pluck_box(rng):
    """A thumb piano made from a biscuit tin: a C tongue, its buzz, and the lid."""
    n = count(1.2)
    out = []
    lid = Band(430.0, 8.0)
    for i in range(n):
        t = i / RATE
        y = exp(-t / 0.45) * sin(TAU * C4 * t) + 0.3 * exp(-t / 0.07) * sin(TAU * C4 * 5.42 * t)
        buzz = 0.16 * exp(-t / 0.2) * max(0.0, y - 0.35) * sin(TAU * C4 * 9.0 * t)
        tap = rng.uniform(-1, 1) * exp(-t / 0.003)
        out.append(y + 2.0 * buzz + 0.6 * lid.run(tap))
    return fade_out(out, 0.15)


SOUNDS = [
    ("01-harbour drone", harbour_drone), ("02-far choir", far_choir), ("03-bowed iron", bowed_iron),
    ("04-tide wash", tide_wash), ("05-rain on slate", rain_on_slate), ("06-drowned bells", drowned_bells),
    ("07-ice creak", ice_creak), ("08-fog organ", fog_organ), ("09-short wave", short_wave),
    ("10-felt key", felt_key), ("11-shell flute", shell_flute), ("12-pluck box", pluck_box),
]


def write(name, x):
    mean = sum(x) / len(x)
    peak = max(abs(v - mean) for v in x) or 1.0
    frames = b"".join(struct.pack("<h", int(round((v - mean) * PEAK / peak * 32767))) for v in x)
    with wave.open(os.path.join(HERE, name + ".wav"), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(frames)
    print("%-20s %5.2f s %7d bytes" % (name, len(x) / RATE, len(frames) + 44))


def main():
    wanted = sys.argv[1:]
    for i, (name, make) in enumerate(SOUNDS):
        if not wanted or name in wanted:
            write(name, make(random.Random(20261230 + i)))


if __name__ == "__main__":
    main()
