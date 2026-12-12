// SPDX-License-Identifier: GPL-3.0-or-later
// Small DSP pieces used only by the instruments in this folder (Shingle, Halyard, Drift).
// Kept here rather than in src/dsp so the instrument work stays in one place.
#pragma once

#include <cmath>
#include <cstdint>

#include "core/types.h"
#include "dsp/fastmath.h"

namespace nr {
namespace inst {

// atan(x) for |x| <= 1, as the odd polynomial of Abramowitz and Stegun 4.4.49
// (absolute error below 1e-5).
inline float atanUnit(float x) {
    const float x2 = x * x;
    return x * (0.9998660f + x2 * (-0.3302995f + x2 * (0.1801410f + x2 * (-0.0851330f + x2 * 0.0208351f))));
}

// atan2(y, x) to within about 1e-5 radians, any quadrant. atan2(0, 0) is 0. Control rate.
inline float fastAtan2(float y, float x) {
    const float ax = std::fabs(x), ay = std::fabs(y);
    if (ax == 0.f && ay == 0.f) return 0.f;
    float r;
    if (ay <= ax) r = atanUnit(ay / ax);
    else r = 0.5f * kPi - atanUnit(ax / ay);
    if (x < 0.f) r = kPi - r;
    return y < 0.f ? -r : r;
}

// e^x through fastExp2.
inline float fastExpE(float x) { return fastExp2(x * 1.44269504089f); }

// Per-step multiplier of an exponential decay that falls by 60 dB in `seconds`, for a
// decay stepped `rate` times a second.
inline float decay60(float seconds, float rate) {
    const float steps = seconds * rate;
    return steps > 1e-3f ? fastExp2(-9.96578428f / steps) : 0.f;  // log2(1000) = 9.966
}

// Per-step coefficient of a one-pole follower with time constant `seconds`.
inline float followCoef(float seconds, float rate) {
    const float steps = seconds * rate;
    return steps > 0.01f ? 1.f - fastExp2(-1.44269504089f / steps) : 1.f;
}

// A repeatable white value in [-1, 1) for any 32-bit counter: a few rounds of
// multiply-and-fold. Lets an excitation be evaluated at any time offset without storing it.
inline float hashNoise(uint32_t n) {
    n *= 0x7a3d5e1bu;
    n ^= n >> 15;
    n *= 0x3b1f9c27u;
    n ^= n >> 13;
    n *= 0x7a3d5e1bu;
    n ^= n >> 16;
    return (float)(int32_t)n * (1.f / 2147483648.f);
}

// Coefficients of a trapezoidal state-variable filter, shared by any number of states.
// (The same structure as dsp/filters.h's Svf, split so one set of coefficients can serve
// several voices.)
struct SvfCoef {
    float g = 0.1f, k = 1.414f, d = 0.87f;
    void set(float hz, float q, float sampleRate) {
        g = prewarp(hz, sampleRate);
        k = 1.f / clamp(q, 0.25f, 1000.f);
        d = 1.f / (1.f + g * (g + k));
    }
};

struct SvfState {
    float s1 = 0.f, s2 = 0.f;
    void reset() { s1 = s2 = 0.f; }
    // One step; writes all three outputs.
    void run(const SvfCoef& c, float x, float& lp, float& bp, float& hp) {
        hp = (x - (c.k + c.g) * s1 - s2) * c.d;
        const float v1 = c.g * hp;
        bp = v1 + s1;
        s1 = bp + v1;
        const float v2 = c.g * bp;
        lp = v2 + s2;
        s2 = lp + v2;
    }
    float lowpass(const SvfCoef& c, float x) {
        float lp, bp, hp;
        run(c, x, lp, bp, hp);
        return lp;
    }
    float bandpass(const SvfCoef& c, float x) {
        float lp, bp, hp;
        run(c, x, lp, bp, hp);
        return bp;
    }
    float highpass(const SvfCoef& c, float x) {
        float lp, bp, hp;
        run(c, x, lp, bp, hp);
        return hp;
    }
};

// A one-pole smoothing coefficient for a cutoff: s += a (x - s) is the low-pass, x - s the
// high-pass. One multiply-add per sample on the recursive path, so it is quick.
struct OnePoleCoef {
    float a = 1.f;
    void set(float hz, float sampleRate) {
        hz = clamp(hz, 1.f, 0.45f * sampleRate);
        a = 1.f - fastExpE(-kTwoPi * hz / sampleRate);
    }
};

// Two one-pole high-passes in a row (12 dB per octave, no resonance).
struct HighPass2 {
    float s1 = 0.f, s2 = 0.f;
    void reset() { s1 = s2 = 0.f; }
    float run(const OnePoleCoef& c, float x) {
        s1 += c.a * (x - s1);
        const float h1 = x - s1;
        s2 += c.a * (h1 - s2);
        return h1 - s2;
    }
};

// Two one-pole low-passes in a row.
struct LowPass2 {
    float s1 = 0.f, s2 = 0.f;
    void reset() { s1 = s2 = 0.f; }
    float run(const OnePoleCoef& c, float x) {
        s1 += c.a * (x - s1);
        s2 += c.a * (s1 - s2);
        return s2;
    }
};

// A two-pole band-pass with zeros at DC and Nyquist and about unity gain at its centre:
// y = b (x - x[n-2]) + c1 y[n-1] - c2 y[n-2], poles at r e^(+-j theta), b = (1 - r^2) / 2.
// Only one multiply-add waits on the previous output, which makes it much quicker to run
// than a state-variable filter when many are needed.
struct BandCoef {
    float b = 0.f, c1 = 0.f, c2 = 0.f;
    void set(float hz, float q, float sampleRate) {
        hz = clamp(hz, 10.f, 0.45f * sampleRate);
        const float bw = hz / clamp(q, 0.3f, 100.f);
        const float r = fastExpE(-kPi * bw / sampleRate);
        c1 = 2.f * r * fastCos(kTwoPi * hz / sampleRate);
        c2 = r * r;
        b = 0.5f * (1.f - c2);
    }
};

struct BandState {
    float x1 = 0.f, x2 = 0.f, y1 = 0.f, y2 = 0.f;
    void reset() { x1 = x2 = y1 = y2 = 0.f; }
    float run(const BandCoef& c, float x) {
        const float y = c.b * (x - x2) + c.c1 * y1 - c.c2 * y2;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        return y;
    }
};

// A two-pole resonator, y = b x + c1 y[n-1] - c2 y[n-2], with its poles at r e^(+-j theta)
// and b chosen for unity gain at the centre frequency.
struct ResonatorCoef {
    float b = 0.f, c1 = 0.f, c2 = 0.f;
    void set(float hz, float q, float sampleRate) {
        hz = clamp(hz, 10.f, 0.45f * sampleRate);
        const float theta = kTwoPi * hz / sampleRate;
        const float bw = hz / clamp(q, 0.5f, 500.f);
        const float r = fastExpE(-kPi * bw / sampleRate);
        c1 = 2.f * r * fastCos(theta);
        c2 = r * r;
        b = (1.f - r) * std::sqrt(1.f - 2.f * r * fastCos(2.f * theta) + r * r);
    }
};

}  // namespace inst
}  // namespace nr
