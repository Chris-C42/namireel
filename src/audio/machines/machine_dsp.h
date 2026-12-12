// SPDX-License-Identifier: GPL-3.0-or-later
// Small parts shared by the tape machines' own stages (one machine per file in this folder):
// the left and right channels side by side in one vector register, a stereo biquad and
// one-pole on it, a noise source, and what the live stages are told about the tape.
//
// The pair uses GCC's vector extension, which all three of our compilers have and which
// becomes SSE on a PC and NEON on the handheld. Each lane does exactly the arithmetic a float
// would, so a filter run this way gives the same numbers as two run one after the other.
#pragma once

#include <cmath>
#include <cstdint>

#include "core/types.h"

namespace nr {
namespace machines {

typedef float Pair __attribute__((vector_size(16)));   // left in lane 0, right in lane 1

inline Pair pair(float l, float r) {
    const Pair v = {l, r, 0.f, 0.f};
    return v;
}
inline Pair pair(float x) {
    const Pair v = {x, x, x, x};
    return v;
}

// A state that has decayed below anything audible is set to exactly zero, so an idle filter
// never works its way down into the slow denormal range.
inline Pair settled(Pair v) {
    const float l = v[0], r = v[1];
    return pair(std::fabs(l) < 1e-20f ? 0.f : l, std::fabs(r) < 1e-20f ? 0.f : r);
}
inline float settled(float v) { return std::fabs(v) < 1e-20f ? 0.f : v; }

// A second-order section in transposed direct form II, for both channels. The designs are
// Robert Bristow-Johnson's Audio EQ Cookbook, worked out in double when a machine is set up.
struct Biquad2 {
    Pair b0 = pair(1.f), b1 = pair(0.f), b2 = pair(0.f), a1 = pair(0.f), a2 = pair(0.f);
    Pair z1 = pair(0.f), z2 = pair(0.f);

    void clear() { z1 = z2 = pair(0.f); }
    void settle() {
        z1 = settled(z1);
        z2 = settled(z2);
    }
    void lowpass(double hz, double q);
    void highpass(double hz, double q);
    void peaking(double hz, double q, double db);
    void highShelf(double hz, double q, double db);

    Pair run(Pair x) {
        const Pair y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

    // The gain of the section at a frequency. For tests, not the audio thread.
    double magnitude(double hz) const;

private:
    void set(double b0, double b1, double b2, double a0, double a1, double a2);
};

// One-pole low-pass for both channels: y += a (x - y). The high-pass is x minus it.
struct OnePole2 {
    Pair a = pair(1.f), y = pair(0.f);
    void setCutoff(double hz) { a = pair(float(1.0 - std::exp(-6.283185307179586 * hz / double(kSampleRate)))); }
    void clear() { y = pair(0.f); }
    void settle() { y = settled(y); }
    Pair lowpass(Pair x) {
        y += a * (x - y);
        return y;
    }
};

// The same for one channel.
struct OnePole {
    float a = 1.f, y = 0.f;
    void setCutoff(double hz) { a = float(1.0 - std::exp(-6.283185307179586 * hz / double(kSampleRate))); }
    void clear() { y = 0.f; }
    void settle() { y = settled(y); }
    float lowpass(float x) {
        y += a * (x - y);
        return y;
    }
};

// xorshift32: small, fast, and the same on every platform.
struct Rng {
    uint32_t s = 0x6d2b79f5u;
    // Starts a stream for a seed. The salt keeps the streams of different parts apart.
    void seed(uint32_t seed, uint32_t salt) {
        s = seed * 2654435761u + salt;
        if (s == 0) s = 0x6d2b79f5u;
        for (int i = 0; i < 4; ++i) bits();
    }
    uint32_t bits() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    float unit() { return float(bits() >> 8) * (1.f / 16777216.f); }               // 0..1
    float bipolar() { return float(int32_t(bits())) * (1.f / 2147483648.f); }      // -1..1
};

// What the live stage is told about the tape each block.
struct PlayClock {
    float rate = 0.f;   // the tape's signed rate this block, wobble included; 0 when it stands still
    float run0 = 0.f;   // how much the tape is playing at the block's first and last frame, 0..1
    float run1 = 0.f;   // (it fades over one block when the transport starts or stops)
};

}  // namespace machines
}  // namespace nr
