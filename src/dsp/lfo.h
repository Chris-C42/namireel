// SPDX-License-Identifier: GPL-3.0-or-later
// Low-frequency oscillator and the tempo arithmetic that goes with it.
#pragma once

#include <cmath>
#include <cstdint>

#include "core/types.h"
#include "dsp/fastmath.h"
#include "dsp/osc.h"

namespace nr {

// ---------------------------------------------------------------------------------------
// Tempo helpers. Lengths are in beats (quarter notes): a sixteenth is 0.25, a dotted eighth
// 0.75, a bar of 4/4 is 4.

inline double beatsToSeconds(double beats, double bpm) { return beats * 60.0 / bpm; }

// The rate of an LFO that completes one cycle every `beatsPerCycle` beats.
inline float tempoSyncHz(double bpm, double beatsPerCycle) { return (float)(bpm / (60.0 * beatsPerCycle)); }

// Where in its cycle (0..1) such an LFO is at tape position `beat`. Setting an LFO's phase
// from this every block locks it to the tape, so it survives stops, jumps, and loops.
inline float beatPhase(double beat, double beatsPerCycle) {
    const double x = beat / beatsPerCycle;
    return (float)(x - std::floor(x));
}

// ---------------------------------------------------------------------------------------

enum class LfoShape : uint8_t { Sine = 0, Triangle, Saw, Square, SampleHold };

// Output is -1..1. Sine and triangle start at zero and rise; saw rises from -1; square
// starts high; sample-and-hold picks a new random level at the start of each cycle.
//
// next() can run per sample or once per control period: setRate() takes whichever rate
// next() will be called at.
class Lfo {
public:
    void reset(float phase = 0.f, uint32_t seed = 0x2545f491u) {
        noise_.seed(seed);
        held_ = noise_.next();
        setPhase(phase);
    }
    void setShape(LfoShape shape) { shape_ = shape; }
    void setRate(float hz, float callsPerSecond) { inc_ = clamp(hz / callsPerSecond, 0.f, 0.5f); }
    // Jumps to a phase in cycles; only the fraction is kept. Does not draw a new
    // sample-and-hold level.
    void setPhase(float phase) {
        int i = (int)phase;
        if ((float)i > phase) --i;
        phase_ = phase - (float)i;
    }
    float phase() const { return phase_; }

    // The value at the current phase, without advancing.
    float value() const {
        switch (shape_) {
        case LfoShape::Sine:
            return fastSin01(phase_);
        case LfoShape::Triangle: {
            float f = phase_ + 0.25f;
            if (f >= 1.f) f -= 1.f;
            return 1.f - 4.f * std::fabs(f - 0.5f);
        }
        case LfoShape::Saw:
            return 2.f * phase_ - 1.f;
        case LfoShape::Square:
            return phase_ < 0.5f ? 1.f : -1.f;
        case LfoShape::SampleHold:
            return held_;
        }
        return 0.f;
    }

    // Returns the value at the current phase, then advances one step.
    float next() {
        const float v = value();
        phase_ += inc_;
        if (phase_ >= 1.f) {
            phase_ -= 1.f;
            held_ = noise_.next();
        }
        return v;
    }

private:
    float phase_ = 0.f, inc_ = 0.f, held_ = 0.f;
    LfoShape shape_ = LfoShape::Sine;
    Noise noise_;
};

}  // namespace nr
