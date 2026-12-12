// SPDX-License-Identifier: GPL-3.0-or-later
// nami.memo: a pocket voice recorder on a microcassette. The three stages (DESIGN.md section 5):
//
//   record     an automatic gain control first, as voice recorders have: it pulls the level
//              towards -18 dBFS (RMS) by two thirds of the difference, within 12 dB either way,
//              quickly down and slowly back up, so it pumps. Then the generic stage: a 150 Hz
//              low cut, a hard-driven soft saturator (drive 2.6), and a 6.5 kHz band limit.
//   transport  heavy wobble from the tiny capstan: 0.65 % wow at 1.2 Hz, 0.28 % flutter at
//              10.5 Hz, and drift (the generic TapeWobble).
//   playback   the little speaker's narrow band (12 dB an octave below 330 Hz and above
//              3.5 kHz) with a nasal honk of +7 dB at 1.5 kHz; a mono recorder, so the stereo
//              image closes to a quarter of its width; and a band-limited noise floor while the
//              tape plays, 0.35 % RMS (-49 dBFS).
//
// The character amount (0..2, 1 as above; audio/machine.h) scales how hard the gain control
// pulls (at most 90 % of the difference), the honk, and the make-ups in decibels; moves the
// speaker's band edges as band limits (660 Hz to 1.75 kHz at 200 %); closes the image further
// (to mono from 133 %); and scales the noise with the hiss.
#pragma once

#include "audio/machines/machine_dsp.h"

namespace nr {
namespace machines {

class MemoRecord {
public:
    void configure(float amount = 1.f);   // the character amount
    void reset();
    void pre(float* left, float* right, int frames);    // the gain control
    void post(float* left, float* right, int frames);   // back to unity after the generic stage
    float gain() const { return gain_; }                 // the gain control's gain now

private:
    float power_ = 0.f, gain_ = 1.f, attack_ = 0.f, release_ = 0.f;
    float from_ = 1.f, step_ = 0.f;
    int tick_ = 0;
    float amount_ = 0.f, makeup_ = 1.f;
};

// The live stage. One engine block per call.
class MemoPlay {
public:
    // noiseRms: the RMS of the noise floor at the output; amount: the character amount.
    void configure(float noiseRms, float amount = 1.f);
    // Another character amount, keeping every state (for a crossfade from a copy of this).
    void setCharacter(float noiseRms, float amount);
    void reset(uint32_t seed);        // the noise starts over from the seed
    void clear();
    void process(float* left, float* right, int frames, const PlayClock& clock);

private:
    Biquad2 low_, high_, honk_;
    OnePole noiseLow_, noiseHigh_;
    Rng rng_;
    float noiseGain_ = 0.f;
    float width_ = 1.f, makeup_ = 1.f;
};

}  // namespace machines
}  // namespace nr
