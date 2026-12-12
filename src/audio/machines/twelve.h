// SPDX-License-Identifier: GPL-3.0-or-later
// nami.twelve: an early 12-bit sampler. The three stages (DESIGN.md section 5):
//
//   record     a mild anti-aliasing filter (12 kHz, second order, so some of the top still
//              folds over), a hard clip at full scale, then the generic stage's converter:
//              held at 26.04 kHz and rounded to 12 bits (steps of 1/2048), with no smoothing
//              afterwards and no dither.
//   transport  none at all: the clock is a crystal. No wow, flutter, or drift, so regions at
//              speed 1 are copied sample for sample.
//   playback   the output converter, run from the tape's clock: everything is held at 26.04 kHz
//              times the tape speed and rounded to 12 bits. With nothing to stop images and
//              aliases, the grit grows as the tape slows (13 kHz at half speed). Silence is
//              exact silence: there is no hiss.
//
// The character amount (0..2, 1 as above; audio/machine.h) moves both converters together: 8
// bits at 13.02 kHz at 200 %, and towards 16 bits at 48 kHz below 100 %, with the guard filter
// moving as a band limit. At none the converters are left out.
#pragma once

#include "audio/machines/machine_dsp.h"

namespace nr {
namespace machines {

constexpr float kTwelveClockHz = 26040.f;   // the converters' own rate
constexpr float kTwelveSteps = 2048.f;      // 12 bits: steps of 1 / 2048 each way

class TwelveRecord {
public:
    void configure(float amount = 1.f);   // the character amount
    void reset();
    void pre(float* left, float* right, int frames);   // before the generic converter

private:
    Biquad2 guard_;
};

class TwelvePlay {
public:
    void configure(float amount = 1.f);
    // Another character amount, keeping every state (for a crossfade from a copy of this).
    void setCharacter(float amount);
    void reset();
    void clear() { reset(); }
    void process(float* left, float* right, int frames, const PlayClock& clock);
    // The converter clock for a tape speed: `clock` (26.04 kHz at 100 %) at speed 1, or when the
    // tape stands still.
    static float clockHz(float rate, float clock = kTwelveClockHz);

private:
    float phase_ = 1.f, held_[2] = {0.f, 0.f};
    float clock_ = kTwelveClockHz, steps_ = kTwelveSteps, invSteps_ = 1.f / kTwelveSteps;
};

}  // namespace machines
}  // namespace nr
