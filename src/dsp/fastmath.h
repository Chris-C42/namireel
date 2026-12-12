// SPDX-License-Identifier: GPL-3.0-or-later
// Cheap maths for the audio thread: saturators, sine, tangent, powers of two, and the pitch
// and level conversions built on them. Nothing here allocates, loops, or calls libm, so all
// of it is safe per sample. Stated accuracies are checked in tests/dsp/test_fastmath.cpp.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

#include "core/types.h"

namespace nr {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

// ---------------------------------------------------------------------------------------
// Saturation

// A tanh-like soft clipper: x(27 + x^2) / (27 + 9x^2), with the input held at +-3.
// Slope 1 at the origin; reaches +-1 at |x| = 3 with zero slope, so the clamp leaves no
// corner. Monotonic (to within float rounding on the flat top). The output is always within
// [-1, 1]: the second clamp is there for the last bit of rounding. One division.
inline float softClip(float x) {
    x = clamp(x, -3.f, 3.f);
    const float x2 = x * x;
    return clamp(x * (27.f + x2) / (27.f + 9.f * x2), -1.f, 1.f);
}

// tanh to within 2e-3 everywhere, from Lambert's continued fraction cut after the x^2/9 term.
// The result is held at +-1, where the approximant would otherwise creep past it (|x| > 3.6).
inline float fastTanh(float x) {
    x = clamp(x, -5.f, 5.f);
    const float x2 = x * x;
    const float y = x * (945.f + x2 * (105.f + x2)) / (945.f + x2 * (420.f + 15.f * x2));
    return clamp(y, -1.f, 1.f);
}

// ---------------------------------------------------------------------------------------
// Sine

namespace detail {
// sin(q * pi/2) on [-1, 1] as an odd polynomial a q + b q^3 + c q^5 + d q^7.
// a and b are the Taylor terms; c and d are then fixed by sin = 1 and slope = 0 at q = 1,
// which keeps the curve seamless where the quarter waves join. Worst error about 7e-6.
constexpr double kHalfPiD = 1.57079632679489661923;
constexpr double kSinA = kHalfPiD;
constexpr double kSinB = -(kHalfPiD * kHalfPiD * kHalfPiD) / 6.0;
constexpr double kSinD = ((-kSinA - 3.0 * kSinB) - 5.0 * (1.0 - kSinA - kSinB)) / 2.0;
constexpr double kSinC = (1.0 - kSinA - kSinB) - kSinD;

inline float sinQuarter(float q) {
    const float q2 = q * q;
    return q * (float(kSinA) + q2 * (float(kSinB) + q2 * (float(kSinC) + q2 * float(kSinD))));
}
}  // namespace detail

// sin(2 pi p) for a phase p already in [0, 1]. The cheapest form; oscillators use this.
inline float fastSin01(float p) {
    float f = p + 0.25f;
    if (f >= 1.f) f -= 1.f;
    return detail::sinQuarter(1.f - 4.f * std::fabs(f - 0.5f));
}

// sin(2 pi x) for any x (in turns) with |x| below about a million.
inline float fastSinTurns(float x) {
    x += 0.25f;
    int i = (int)x;
    if ((float)i > x) --i;  // floor
    return detail::sinQuarter(1.f - 4.f * std::fabs(x - (float)i - 0.5f));
}

inline float fastSin(float radians) { return fastSinTurns(radians * (1.f / kTwoPi)); }
inline float fastCos(float radians) { return fastSinTurns(radians * (1.f / kTwoPi) + 0.25f); }

// ---------------------------------------------------------------------------------------
// Tangent

// tan(x) for |x| <= 1.45, from the continued fraction cut after the x^2/9 term. Relative
// error below 2e-4 over that range (far better below 1). One division.
inline float fastTan(float x) {
    const float y = x * x;
    return x * (945.f + y * (y - 105.f)) / (945.f + y * (15.f * y - 420.f));
}

// g = tan(pi fc / fs): the integrator gain of a trapezoidal (zero-delay-feedback) filter.
// The cutoff is held between 1 Hz-ish and 0.45 fs.
inline float prewarp(float hz, float sampleRate) {
    return fastTan(kPi * clamp(hz / sampleRate, 0.00002f, 0.45f));
}

// ---------------------------------------------------------------------------------------
// Powers of two, pitch, level

// 2^x for x in [-60, 60] (held outside). Relative error below 4e-7: the exponent is split
// into a whole part, applied through the float's exponent bits, and a fraction in
// [-0.5, 0.5] that goes through the degree-6 Taylor series of e^(f ln 2).
inline float fastExp2(float x) {
    x = clamp(x, -60.f, 60.f);
    const int n = (int)(x + (x >= 0.f ? 0.5f : -0.5f));  // nearest whole number
    const float f = (x - (float)n) * 0.69314718056f;
    const float p = 1.f + f * (1.f + f * (0.5f + f * (1.f / 6.f + f * (1.f / 24.f + f * (1.f / 120.f + f * (1.f / 720.f))))));
    const uint32_t bits = (uint32_t)(n + 127) << 23;
    float scale;
    std::memcpy(&scale, &bits, sizeof scale);
    return p * scale;
}

// log2(x) for normal positive x. Absolute error below 1e-6. Values at or below 1e-30
// return -100. One division.
inline float fastLog2(float x) {
    if (!(x > 1e-30f)) return -100.f;
    uint32_t bits;
    std::memcpy(&bits, &x, sizeof bits);
    int e = (int)((bits >> 23) & 0xffu) - 127;
    bits = (bits & 0x007fffffu) | 0x3f800000u;
    float m;
    std::memcpy(&m, &bits, sizeof m);  // mantissa in [1, 2)
    if (m > 1.41421356f) {
        m *= 0.5f;
        ++e;
    }
    // ln m = 2 atanh((m - 1) / (m + 1)), with |s| <= 0.172 so four series terms are plenty.
    const float s = (m - 1.f) / (m + 1.f);
    const float s2 = s * s;
    const float ln = 2.f * s * (1.f + s2 * (1.f / 3.f + s2 * (1.f / 5.f + s2 * (1.f / 7.f))));
    return (float)e + ln * 1.44269504089f;
}

// Frequency ratio for a pitch offset. Well under 0.01 cent of error across +-60 semitones
// (and far beyond), with no pow().
inline float semitonesToRatio(float semitones) { return fastExp2(semitones * (1.f / 12.f)); }
inline float ratioToSemitones(float ratio) { return 12.f * fastLog2(ratio); }

// MIDI note number (fractional allowed) to Hz, A4 = note 69 = 440 Hz.
inline float noteToHz(float note) { return 440.f * fastExp2((note - 69.f) * (1.f / 12.f)); }

// Decibels and linear gain. gainToDb returns about -600 for zero or negative input.
inline float dbToGain(float db) { return fastExp2(db * 0.16609640474f); }
inline float gainToDb(float gain) { return fastLog2(gain) * 6.02059991328f; }

// lo * (hi / lo)^v: the Exp parameter curve, for mapping a 0..1 value the way the host
// displays it. Control rate only (two divisions).
inline float expMap(float lo, float hi, float v) { return lo * fastExp2(v * fastLog2(hi / lo)); }

}  // namespace nr
