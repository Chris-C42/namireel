// SPDX-License-Identifier: GPL-3.0-or-later
// Band-limited oscillators.
//
// The wave functions take a phase t in [0, 1) and the phase increment dt (cycles per
// sample), so an engine can read several shapes from one phase. Steps are smoothed with a
// two-sample polynomial band-limited step (polyBLEP) and corners with its integral
// (polyBLAMP): both are the residual left when the ideal step or corner is replaced by one
// drawn through a triangular two-sample kernel.
#pragma once

#include <cstdint>

#include "core/types.h"
#include "dsp/fastmath.h"

namespace nr {

// Residual of a unit-height band-limited step centred on the phase wrap (t = 0), scaled for
// a step of height 2. Zero except within one sample either side of the wrap.
inline float polyBlep(float t, float dt) {
    if (t < dt) {
        const float x = t / dt;  // 0..1 after the step
        return x + x - x * x - 1.f;
    }
    if (t > 1.f - dt) {
        const float x = (t - 1.f) / dt;  // -1..0 before the step
        return x * x + x + x + 1.f;
    }
    return 0.f;
}

// Residual of a band-limited corner at the phase wrap: (1 - |x|)^3 / 6 within one sample
// either side, for a slope change of one unit per sample.
inline float polyBlamp(float t, float dt) {
    if (t < dt) {
        const float x = 1.f - t / dt;
        return x * x * x * (1.f / 6.f);
    }
    if (t > 1.f - dt) {
        const float x = 1.f - (1.f - t) / dt;
        return x * x * x * (1.f / 6.f);
    }
    return 0.f;
}

// Rising saw, -1 at t = 0 to +1 at the wrap.
inline float naiveSaw(float t) { return 2.f * t - 1.f; }
inline float blepSaw(float t, float dt) { return 2.f * t - 1.f - polyBlep(t, dt); }

// Pulse: +1 while t < width, -1 after. Its mean is 2 * width - 1; subtract that for a
// pulse with no DC. Keep width within [dt, 1 - dt] or the two edges overlap.
inline float blepPulse(float t, float dt, float width) {
    float t2 = t + 1.f - width;  // phase measured from the falling edge
    if (t2 >= 1.f) t2 -= 1.f;
    return (t < width ? 1.f : -1.f) + polyBlep(t, dt) - polyBlep(t2, dt);
}

// Triangle: -1 at t = 0, +1 at t = 0.5.
inline float blampTriangle(float t, float dt) {
    float t2 = t + 0.5f;  // phase measured from the top corner
    if (t2 >= 1.f) t2 -= 1.f;
    const float naive = t < 0.5f ? 4.f * t - 1.f : 3.f - 4.f * t;
    return naive + 8.f * dt * (polyBlamp(t, dt) - polyBlamp(t2, dt));
}

// A phase accumulator with one wave read per sample. Each wave call returns the value at
// the current phase and then advances.
class Oscillator {
public:
    // Jumps to a phase (in cycles; any value, only the fraction is kept).
    void reset(float phase = 0.f) {
        int i = (int)phase;
        if ((float)i > phase) --i;
        phase_ = phase - (float)i;
    }
    void setFrequency(float hz, float sampleRate) { setIncrement(hz / sampleRate); }
    void setIncrement(float cyclesPerSample) { inc_ = clamp(cyclesPerSample, 0.f, 0.49f); }
    float phase() const { return phase_; }
    float increment() const { return inc_; }

    float saw() { return blepSaw(advance(), inc_); }
    float pulse(float width) { return blepPulse(advance(), inc_, width); }
    float square() { return blepPulse(advance(), inc_, 0.5f); }
    float triangle() { return blampTriangle(advance(), inc_); }
    float sine() { return fastSin01(advance()); }

private:
    float advance() {
        const float t = phase_;
        phase_ += inc_;
        if (phase_ >= 1.f) phase_ -= 1.f;
        return t;
    }
    float phase_ = 0.f, inc_ = 0.f;
};

// White noise in [-1, 1) from a 32-bit xorshift generator. The same seed gives the same
// sequence, which keeps renders repeatable.
class Noise {
public:
    void seed(uint32_t s) { state_ = s ? s : 0x9e3779b9u; }
    float next() {
        uint32_t x = state_;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state_ = x;
        return (float)(int32_t)x * (1.f / 2147483648.f);
    }

private:
    uint32_t state_ = 0x9e3779b9u;
};

}  // namespace nr
