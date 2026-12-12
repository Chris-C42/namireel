// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/machines/worn.h"

#include <algorithm>

#include "audio/machine.h"

namespace nr {
namespace machines {

namespace {

const double kEmphasisHz = 3000.0, kEmphasisDb = 6.0;
const double kSoftHz = 8000.0, kSoftQ = 0.6;     // just under Butterworth: a rounded corner
const double kSplitHz = 2200.0;                  // a dropout takes more above this
const float kLowDip = 0.5f, kHighDip = 0.9f;     // at full depth: -6 dB below, -20 dB above
const float kBlockSec = float(kBlock) / float(kSampleRate);
const float kMeanGapSec = 6.f;                   // one dropout per this much playing, on average
const float kStartChance = kBlockSec / kMeanGapSec;
const double kEnvSec = 0.004;                    // the dip's edges
// Ordinary material (pink noise at -18 dBFS) loses 1.0 dB to the record stage's band limits and
// saturation and 0.67 dB to the soft highs; given back after them.
const float kRecordMakeup = 1.122f, kPlayMakeup = 1.080f;
const double kOpenHz = 22000.0;                  // the soft highs at a character of nearly none
const float kMostDip = 0.97f;                    // a dropout never takes everything

}  // namespace

void WornRecord::configure(float amount) {
    // The character amount scales the head bump and the emphasis in decibels, and the make-up
    // with them (the losses it makes up scale with the generic stage's drive and band limits).
    const double a = double(amount);
    bump_.peaking(70.0, 0.8, 2.0 * a);
    emphasis_.highShelf(kEmphasisHz, 0.7, kEmphasisDb * a);
    deemphasis_.highShelf(kEmphasisHz, 0.7, -kEmphasisDb * a);
    makeup_ = amount == 1.f ? kRecordMakeup : float(std::pow(double(kRecordMakeup), a));
    reset();
}

void WornRecord::reset() {
    bump_.clear();
    emphasis_.clear();
    deemphasis_.clear();
}

void WornRecord::pre(float* l, float* r, int n) {
    for (int i = 0; i < n; ++i) {
        const Pair y = emphasis_.run(bump_.run(pair(l[i], r[i])));
        l[i] = y[0];
        r[i] = y[1];
    }
    bump_.settle();
    emphasis_.settle();
}

void WornRecord::post(float* l, float* r, int n) {
    for (int i = 0; i < n; ++i) {
        const Pair y = deemphasis_.run(pair(l[i], r[i])) * pair(makeup_);
        l[i] = y[0];
        r[i] = y[1];
    }
    deemphasis_.settle();
}

void WornPlay::configure(float amount) {
    split_.setCutoff(kSplitHz);
    coef_ = float(1.0 - std::exp(-1.0 / (kEnvSec * double(kSampleRate))));
    setCharacter(amount);
    clear();
    env_ = 0.f;
    reset(1);
}

void WornPlay::setCharacter(float amount) {
    // The soft highs move as a band limit does (audio/machine.h); the dropouts come more often
    // and dip deeper (never all the way) with the amount.
    soft_.lowpass(amount == 1.f ? kSoftHz : bandAtCharacter(kSoftHz, amount, kOpenHz), kSoftQ);
    chance_ = kStartChance * amount;
    lowDip_ = std::min(kLowDip * amount, kMostDip);
    highDip_ = std::min(kHighDip * amount, kMostDip);
    makeup_ = amount == 1.f ? kPlayMakeup : float(std::pow(double(kPlayMakeup), double(amount)));
}

void WornPlay::reset(uint32_t seed) {
    rng_.seed(seed, 0xd209u);
    target_ = 0.f;
    left_ = 0;
}

void WornPlay::clear() {
    soft_.clear();
    split_.clear();
}

void WornPlay::process(float* l, float* r, int n, const PlayClock& clock) {
    // A dropout starts only on a playing tape, and one under way ends when the tape stops.
    if (clock.run1 <= 0.f) {
        target_ = 0.f;
        left_ = 0;
    } else if (left_ > 0) {
        if (--left_ == 0) target_ = 0.f;
    } else if (rng_.unit() < chance_) {
        target_ = 0.3f + 0.7f * rng_.unit();
        left_ = 15 + int(rng_.bits() % 76u);   // 20 to 120 ms
    }

    float e = env_;
    const Pair one = pair(1.f);
    for (int i = 0; i < n; ++i) {
        e += (target_ - e) * coef_;
        const Pair x = soft_.run(pair(l[i], r[i])) * pair(makeup_);
        const Pair lo = split_.lowpass(x);
        const Pair y = lo * (one - pair(lowDip_ * e)) + (x - lo) * (one - pair(highDip_ * e));
        l[i] = y[0];
        r[i] = y[1];
    }
    env_ = e < 1e-6f ? 0.f : e;
    soft_.settle();
    split_.settle();
}

}  // namespace machines
}  // namespace nr
