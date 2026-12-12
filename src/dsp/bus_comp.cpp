// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp/bus_comp.h"

#include <cmath>

#include "core/types.h"
#include "dsp/fastmath.h"

namespace nr {

namespace {

// The share of a change a one-pole covers in one step, for a time constant in ms.
float stepCoef(float ms, float sampleRate) {
    const float frames = clamp(ms, 0.01f, 60000.f) * 0.001f * sampleRate;
    return 1.f - std::exp(-(float)BusComp::kStep / frames);
}

}  // namespace

void BusComp::prepare(float sampleRate) {
    sampleRate_ = sampleRate > 0.f ? sampleRate : 48000.f;
    attackMs_ = releaseMs_ = -1.f;   // worked out again by the next set()
    reset();
}

void BusComp::reset() {
    makeup_ = makeupTarget_;
    makeupLeft_ = 0;
    env_ = 0.f;
    phase_ = 0;
    stepPeak_ = 0.f;
    from_ = to_ = dbToGain(makeup_);
}

void BusComp::set(float thresholdDb, float ratio, float attackMs, float releaseMs, float makeupDb, bool jump) {
    threshold_ = thresholdDb;
    ratio_ = ratio >= 1.f ? ratio : 1.f;
    // The coefficients cost an exp() each: only when the times change.
    if (attackMs != attackMs_) attack_ = stepCoef(attackMs_ = attackMs, sampleRate_);
    if (releaseMs != releaseMs_) release_ = stepCoef(releaseMs_ = releaseMs, sampleRate_);
    if (jump) {
        makeup_ = makeupTarget_ = makeupDb;
        makeupLeft_ = 0;
        from_ = to_ = dbToGain(makeup_ - env_);
    } else if (makeupDb != makeupTarget_) {
        makeupTarget_ = makeupDb;
        makeupStep_ = (makeupTarget_ - makeup_) * (1.f / (float)kMakeupGlideSteps);
        makeupLeft_ = kMakeupGlideSteps;
    }
}

bool BusComp::active() const {
    return ratio_ > 1.f || makeup_ != 0.f || makeupTarget_ != 0.f || env_ != 0.f || from_ != 1.f || to_ != 1.f;
}

float BusComp::reductionFor(float levelDb, float thresholdDb, float ratio) {
    if (!(ratio > 1.f)) return 0.f;
    const float slope = 1.f - 1.f / ratio;
    const float over = levelDb - thresholdDb;
    const float half = kKneeDb * 0.5f;
    if (over <= -half) return 0.f;
    if (over >= half) return slope * over;
    const float x = over + half;   // inside the knee the slope eases in along a parabola
    return slope * x * x / (2.f * kKneeDb);
}

void BusComp::endStep() {
    if (makeupLeft_ > 0) {
        --makeupLeft_;
        makeup_ = makeupLeft_ == 0 ? makeupTarget_ : makeup_ + makeupStep_;
    }
    const float gr = reductionFor(gainToDb(stepPeak_), threshold_, ratio_);
    env_ += (gr - env_) * (gr > env_ ? attack_ : release_);
    if (gr == 0.f && env_ < kSettledDb) env_ = 0.f;
    if (!(env_ >= 0.f && env_ < 1000.f)) env_ = 0.f;   // never let a broken input stick
    from_ = to_;
    to_ = dbToGain(makeup_ - env_);
    phase_ = 0;
    stepPeak_ = 0.f;
}

void BusComp::process(float* left, float* right, int frames) {
    if (frames <= 0 || !active()) return;
    int i = 0;
    while (i < frames) {
        const int n = frames - i < kStep - phase_ ? frames - i : kStep - phase_;
        float* l = left + i;
        float* r = right + i;
        float pk = stepPeak_;
        for (int t = 0; t < n; ++t) {
            const float a = std::fabs(l[t]), b = std::fabs(r[t]);
            const float m = a > b ? a : b;
            pk = m > pk ? m : pk;
        }
        stepPeak_ = pk;
        if (from_ == to_) {
            const float g = to_;
            for (int t = 0; t < n; ++t) {
                l[t] *= g;
                r[t] *= g;
            }
        } else {
            // Written per frame of the step, so a step cut across two calls gets the same gains.
            const float d = (to_ - from_) * (1.f / (float)kStep);
            for (int t = 0; t < n; ++t) {
                const float g = from_ + d * (float)(phase_ + t + 1);
                l[t] *= g;
                r[t] *= g;
            }
        }
        phase_ += n;
        i += n;
        if (phase_ == kStep) endStep();
    }
}

}  // namespace nr
