// SPDX-License-Identifier: GPL-3.0-or-later
// The master bus limiter.
#pragma once

namespace nr {

// A stereo-linked soft limiter with no lookahead and so no added latency.
//
// Two stages:
//  1. Gain riding. The louder channel's peak sets how much gain must come off to hold the
//     signal at a threshold just under the ceiling, and a follower tracks that amount with
//     a 50 microsecond attack. Its release depends on the programme: a second, slow value
//     ("density") measures how much of the recent past was over the threshold, and slides
//     the release time from 60 ms (a stray peak, let go at once) to 900 ms (dense material,
//     held at a steady gain so it neither pumps nor distorts).
//  2. A soft clip from the threshold up to the ceiling, for whatever gets through during
//     the attack. It is exactly transparent below the threshold and approaches the ceiling
//     without reaching it, so no output sample is ever past the ceiling, whatever comes in
//     (including infinities and NaN, which come out as the ceiling).
//
// A signal that never crosses the threshold passes through bit for bit.
class StereoLimiter {
public:
    void prepare(float sampleRate);
    void reset();

    // Largest output magnitude, linear. The default is 0.98 (about -0.2 dBFS). The
    // threshold sits 1 dB below it.
    void setCeiling(float linear);
    float ceiling() const { return ceiling_; }
    float threshold() const { return threshold_; }

    void process(float* left, float* right, int frames);

    // The gain being applied by stage 1 right now, 1 = none. For meters.
    float gain() const { return 1.f - env_; }

private:
    float ceiling_ = 0.98f, threshold_ = 0.98f * 0.891251f;
    float env_ = 0.f, density_ = 0.f;
    float attack_ = 0.34f, releaseFast_ = 3.5e-4f, releaseSlow_ = 2.3e-5f;
    float densityUp_ = 2.1e-4f, densityDown_ = 3e-5f;
};

}  // namespace nr
