// SPDX-License-Identifier: GPL-3.0-or-later
// nami.worn: a tired open-reel deck. The three stages (DESIGN.md section 5):
//
//   record     the generic stage (a 25 Hz low cut, a soft saturator with a drive of 2.2, and an
//              11 kHz band limit) inside a pre-emphasis pair: the highs are lifted 6 dB going
//              into the saturator and lowered as much coming out, so loud highs squash first,
//              as they do on tape. A 2 dB head bump at 70 Hz. Ordinary material comes out at
//              its own level, so quiet mids come out a decibel up.
//   transport  slow wow (0.16 % at 0.5 Hz), a little flutter, and a wide slow drift (0.35 %),
//              all from the generic TapeWobble.
//   playback   soft highs (a gentle 8 kHz low-pass) on everything the deck plays, and now and
//              then a dropout: for 20 to 120 ms the level dips by up to 6 dB and the top end
//              by up to 20 dB. About one every six seconds of playing. The hiss is the
//              ordinary tape hiss at the master.
//
// The character amount (0..2, 1 as above; audio/machine.h) scales the head bump, the emphasis,
// and the make-ups in decibels, moves the soft highs as a band limit (4 kHz at 200 %), and makes
// the dropouts that much more frequent and deeper (never deeper than -30 dB).
#pragma once

#include "audio/machines/machine_dsp.h"

namespace nr {
namespace machines {

class WornRecord {
public:
    void configure(float amount = 1.f);   // the character amount
    void reset();
    void pre(float* left, float* right, int frames);    // before the generic stage
    void post(float* left, float* right, int frames);   // after it

private:
    Biquad2 bump_, emphasis_, deemphasis_;
    float makeup_ = 1.f;
};

// The live stage. One engine block per call: the dropouts are scheduled per call.
class WornPlay {
public:
    void configure(float amount = 1.f);
    // Another character amount, keeping every state (for a crossfade from a copy of this).
    void setCharacter(float amount);
    void reset(uint32_t seed);   // the dropouts start over from the seed; one in progress fades out
    void clear();                // filter states to zero
    void process(float* left, float* right, int frames, const PlayClock& clock);
    float dropout() const { return env_; }   // how far into a dropout the tape is now, 0..1

private:
    Biquad2 soft_;
    OnePole2 split_;
    Rng rng_;
    float env_ = 0.f, target_ = 0.f, coef_ = 0.f;
    int left_ = 0;
    float chance_ = 0.f, lowDip_ = 0.f, highDip_ = 0.f, makeup_ = 1.f;
};

}  // namespace machines
}  // namespace nr
