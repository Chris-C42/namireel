// SPDX-License-Identifier: GPL-3.0-or-later
// nami.video: the hi-fi sound track of a video recorder. The three stages (DESIGN.md section 5):
//
//   record     the generic stage only, and lightly: a gentle compression (the noise
//              reduction's squeeze), a soft saturator barely pushed (drive 1.15), and the
//              format's band, 18 Hz to 19 kHz.
//   transport  no wow: the capstan is servo-locked. A tiny flutter and a slow servo drift of
//              0.07 % (the generic TapeWobble).
//   playback   clean, with the faults of the format while the tape plays:
//              - a faint buzz at the picture's field rate (59.94 Hz), where the two audio
//                heads on the drum hand over, rich in harmonics;
//              - tracking that drifts slowly: as it wanders off, the buzz grows by up to half
//                and the level sags a little (at most 0.3 dB);
//              - a soft noise floor that breathes with the music, as the noise reduction's
//                expander lets more through when the music is loud (about 9 dB more).
//              In silence the buzz and the noise come to 0.05 % RMS (-66 dBFS), the buzz
//              alone to -76 dBFS.
//
// The character amount (0..2, 1 as above; audio/machine.h) scales the record stage's numbers
// and the flutter and drift (as for every machine), and here the buzz, the noise, and the sag.
#pragma once

#include "audio/machines/machine_dsp.h"

namespace nr {
namespace machines {

// The live stage. One engine block per call: the tracking moves per call.
class VideoPlay {
public:
    // noiseRms: the RMS of the buzz and noise together at the output; amount: the character.
    void configure(float noiseRms, float amount = 1.f);
    // Another character amount, keeping every state (for a crossfade from a copy of this).
    void setCharacter(float noiseRms, float amount);
    void reset(uint32_t seed);        // tracking, buzz, and noise start over from the seed
    void clear();
    void process(float* left, float* right, int frames, const PlayClock& clock);
    float tracking() const { return track_; }   // 0 on track .. 1 well off it

private:
    OnePole buzzDc_;
    OnePole2 noiseSoft_;
    Rng rng_;
    float level_ = 0.f;                // the noise and buzz scale
    float sag_ = 0.f;                  // level lost when the tracking is far off
    float phase_ = 0.f, burst_ = 0.f;
    float track_ = 0.f, trackTarget_ = 0.f;
    int trackLeft_ = 0;
    float programme_ = 0.f;            // the music's level, for the breathing noise
};

}  // namespace machines
}  // namespace nr
