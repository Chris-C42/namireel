// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/machines/memo.h"

#include <algorithm>

#include "audio/machine.h"
#include "dsp/fastmath.h"

namespace nr {
namespace machines {

namespace {

// The gain control.
const float kTarget = 0.126f;          // -18 dBFS RMS
const float kAmount = 0.667f;          // how much of the difference it takes away
const float kMinGain = 0.25f, kMaxGain = 4.f;
const float kFloor = 0.0005f;          // below this (-66 dBFS) it leaves the gain where it is
const int kTick = 16;                  // the gain is worked out every 16 frames and ramped between
const double kAttackSec = 0.010, kReleaseSec = 0.6;
// What the saturator and the band limit take from ordinary material (6.3 dB, measured by the
// tests on pink noise at -18 dBFS), given back after them, less 0.6 dB: both stages narrow the
// band, so a print played back through the speaker would otherwise come out 2 dB louder than
// the clip it was made from. With 0.6 dB off each, the record stage, the speaker, and the two
// together all stay within a decibel of unity.
const float kRecordMakeup = 1.922f;

// The speaker.
const double kLowHz = 330.0, kHighHz = 3500.0, kHighQ = 0.75;
const double kHonkHz = 1500.0, kHonkQ = 1.4, kHonkDb = 7.0;
const float kPlayMakeup = 1.192f;      // ordinary material through the narrow band: +2.1 dB, less 0.6 (above)
const float kWidth = 0.25f;            // what is left of the stereo image
// The noise: white, through 500 Hz .. 2.8 kHz one-poles. kNoiseRms is its RMS per unit gain.
const double kNoiseLowHz = 2800.0, kNoiseHighHz = 500.0;
const float kNoiseRms = 0.219f;
// The character amount: where the speaker's band opens to at nearly none, and how much of the
// difference the gain control may take away at most.
const double kOpenLowHz = 20.0, kOpenHighHz = 22000.0;
const float kMostAmount = 0.9f;

}  // namespace

void MemoRecord::configure(float amount) {
    attack_ = float(1.0 - std::exp(-1.0 / (kAttackSec * double(kSampleRate))));
    release_ = float(1.0 - std::exp(-1.0 / (kReleaseSec * double(kSampleRate))));
    // The character amount: how much of the difference the gain control takes away (never all
    // of it, which would flatten the music), and the make-up in decibels with the losses.
    amount_ = std::min(kAmount * amount, kMostAmount);
    makeup_ = amount == 1.f ? kRecordMakeup : float(std::pow(double(kRecordMakeup), double(amount)));
    reset();
}

void MemoRecord::reset() {
    power_ = kTarget * kTarget;   // as if ordinary material had been coming in
    gain_ = from_ = 1.f;
    step_ = 0.f;
    tick_ = 0;
}

void MemoRecord::pre(float* l, float* r, int n) {
    for (int i = 0; i < n; ++i) {
        if (tick_ == 0) {
            // The gain for the next 16 frames: (target / level) to the power kAmount, in the
            // log domain, held within its range. Below the floor it stays put.
            from_ = gain_;
            float want = gain_;
            if (power_ > kFloor * kFloor) {
                const float rmsLog2 = 0.5f * fastLog2(power_);
                want = fastExp2(amount_ * (fastLog2(kTarget) - rmsLog2));
                want = clamp(want, kMinGain, kMaxGain);
            }
            step_ = (want - from_) * (1.f / float(kTick));
            gain_ = want;
        }
        const float g = from_ + step_ * float(tick_ + 1);
        tick_ = tick_ + 1 == kTick ? 0 : tick_ + 1;

        const float x2 = 0.5f * (l[i] * l[i] + r[i] * r[i]);
        power_ += (x2 - power_) * (x2 > power_ ? attack_ : release_);
        l[i] *= g;
        r[i] *= g;
    }
    power_ = settled(power_);
}

void MemoRecord::post(float* l, float* r, int n) {
    for (int i = 0; i < n; ++i) {
        l[i] *= makeup_;
        r[i] *= makeup_;
    }
}

void MemoPlay::configure(float noiseRms, float amount) {
    noiseLow_.setCutoff(kNoiseLowHz);
    noiseHigh_.setCutoff(kNoiseHighHz);
    setCharacter(noiseRms, amount);
    clear();
    reset(1);
}

void MemoPlay::setCharacter(float noiseRms, float amount) {
    // The speaker's band moves as band limits do (audio/machine.h), the honk scales in
    // decibels, the image closes further, and the noise (noiseRms, already scaled) follows.
    if (amount == 1.f) {
        low_.highpass(kLowHz, 0.7071);
        high_.lowpass(kHighHz, kHighQ);
        honk_.peaking(kHonkHz, kHonkQ, kHonkDb);
        width_ = kWidth;
        makeup_ = kPlayMakeup;
    } else {
        low_.highpass(bandAtCharacter(kLowHz, amount, kOpenLowHz), 0.7071);
        high_.lowpass(bandAtCharacter(kHighHz, amount, kOpenHighHz), kHighQ);
        honk_.peaking(kHonkHz, kHonkQ, kHonkDb * double(amount));
        width_ = clamp(1.f - (1.f - kWidth) * amount, 0.f, 1.f);
        makeup_ = float(std::pow(double(kPlayMakeup), double(amount)));
    }
    noiseGain_ = noiseRms > 0.f ? noiseRms / kNoiseRms : 0.f;
}

void MemoPlay::reset(uint32_t seed) { rng_.seed(seed, 0x3e70u); }

void MemoPlay::clear() {
    low_.clear();
    high_.clear();
    honk_.clear();
    noiseLow_.clear();
    noiseHigh_.clear();
}

void MemoPlay::process(float* l, float* r, int n, const PlayClock& clock) {
    const bool noisy = noiseGain_ > 0.f && (clock.run0 > 0.f || clock.run1 > 0.f);
    const float g0 = clock.run0 * noiseGain_, dg = (clock.run1 - clock.run0) * noiseGain_ / float(n > 0 ? n : 1);
    for (int i = 0; i < n; ++i) {
        const Pair y = honk_.run(high_.run(low_.run(pair(l[i], r[i])))) * pair(makeup_);
        // Mid and side: a mono machine, so little of the side is left.
        const float mid = 0.5f * (y[0] + y[1]), side = 0.5f * width_ * (y[0] - y[1]);
        float noise = 0.f;
        if (noisy) {
            const float w = rng_.bipolar();
            const float lo = noiseLow_.lowpass(w);
            noise = (lo - noiseHigh_.lowpass(lo)) * (g0 + dg * float(i));
        }
        l[i] = mid + side + noise;
        r[i] = mid - side + noise;
    }
    low_.settle();
    high_.settle();
    honk_.settle();
    noiseLow_.settle();
    noiseHigh_.settle();
}

}  // namespace machines
}  // namespace nr
