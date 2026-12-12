// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp/limiter.h"

#include <cmath>

#include "core/types.h"

namespace nr {

namespace {
constexpr float kThresholdRatio = 0.891251f;  // -1 dB

float followerCoef(float seconds, float sampleRate) { return 1.f - std::exp(-1.f / (seconds * sampleRate)); }

// Identity up to `thr`; above it, a curve that leaves with slope 1 and closes on `ceil`.
// The comparisons are written so that NaN falls through to the ceiling.
inline float clipToCeiling(float x, float thr, float ceil) {
    const float a = std::fabs(x);
    if (a <= thr) return x;
    const float room = ceil - thr;
    const float u = (a - thr) / room;
    float y = thr + room * (u / (1.f + u));
    if (!(y <= ceil)) y = ceil;
    return x < 0.f ? -y : y;
}
}  // namespace

void StereoLimiter::prepare(float sampleRate) {
    if (!(sampleRate > 1000.f)) sampleRate = 48000.f;
    attack_ = followerCoef(0.00005f, sampleRate);
    releaseFast_ = followerCoef(0.060f, sampleRate);
    releaseSlow_ = followerCoef(0.900f, sampleRate);
    densityUp_ = followerCoef(0.100f, sampleRate);
    densityDown_ = followerCoef(0.700f, sampleRate);
    reset();
}

void StereoLimiter::reset() { env_ = density_ = 0.f; }

void StereoLimiter::setCeiling(float linear) {
    ceiling_ = clamp(linear, 0.01f, 4.f);
    threshold_ = ceiling_ * kThresholdRatio;
}

void StereoLimiter::process(float* left, float* right, int frames) {
    const float thr = threshold_, ceil = ceiling_;
    float env = env_, density = density_;
    for (int i = 0; i < frames; ++i) {
        const float l = left[i], r = right[i];
        const float al = std::fabs(l), ar = std::fabs(r);
        const float peak = al > ar ? al : ar;
        // How much gain has to come off (0 = none, towards 1 = all of it) to bring this
        // sample down to the threshold.
        const bool over = peak > thr;
        const float need = over ? 1.f - thr / peak : 0.f;
        density += ((over ? 1.f : 0.f) - density) * (over ? densityUp_ : densityDown_);
        if (need > env) env += (need - env) * attack_;
        else env += (need - env) * (releaseFast_ + (releaseSlow_ - releaseFast_) * density);
        // Let both reach zero instead of trailing off into denormals.
        if (env < 1e-7f) env = 0.f;
        if (density < 1e-7f) density = 0.f;
        const float g = 1.f - env;
        left[i] = clipToCeiling(l * g, thr, ceil);
        right[i] = clipToCeiling(r * g, thr, ceil);
    }
    env_ = env;
    density_ = density;
}

}  // namespace nr
