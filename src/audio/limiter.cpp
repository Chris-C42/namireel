// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/limiter.h"

#include <cmath>

namespace nr {

void SoftLimiter::process(float* left, float* right, int frames) {
    const float release = 0.99979f;                       // about 100 ms at 48 kHz
    const float knee = 1.f - kLimiterThreshold;           // room between the threshold and full scale
    float env = env_, gain = gain_;
    for (int i = 0; i < frames; ++i) {
        const float al = std::fabs(left[i]), ar = std::fabs(right[i]);
        const float peak = al > ar ? al : ar;
        env *= release;
        if (peak > env) env = peak;
        if (env <= kLimiterThreshold) {
            gain = 1.f;
            continue;                                     // untouched
        }
        // Map levels above the threshold onto threshold..1 with a curve that starts at slope 1.
        const float over = env - kLimiterThreshold;
        const float target = kLimiterThreshold + over / (1.f + over / knee);
        gain = target / env;
        left[i] *= gain;
        right[i] *= gain;
    }
    if (env < 1e-20f) env = 0.f;
    env_ = env;
    gain_ = gain;
}

}  // namespace nr
