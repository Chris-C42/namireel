// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp/adsr.h"

#include <cmath>

#include "core/types.h"

namespace nr {

namespace {
// The per-step multiplier that covers a segment in `seconds` when the segment aims a
// fraction `curve` beyond its end: coef^N = curve / (1 + curve).
float segmentCoef(float seconds, float curve, float rate) {
    float steps = seconds * rate;
    if (!(steps > 1.f)) steps = 1.f;
    return std::exp(std::log(curve / (1.f + curve)) / steps);
}
}  // namespace

void AdsrShape::set(float attackSec, float decaySec, float sustainLevel, float releaseSec, float rate) {
    if (!(rate > 1.f)) rate = 1.f;
    setSustain(sustainLevel);

    attackCoef = segmentCoef(attackSec, Adsr::kAttackCurve, rate);
    attackTarget = 1.f + Adsr::kAttackCurve;

    decayCoef = segmentCoef(decaySec, Adsr::kDecayCurve, rate);

    releaseCoef = segmentCoef(releaseSec, Adsr::kReleaseCurve, rate);

    // A moved sustain control is followed with a 5 ms time constant.
    const float n = 0.005f * rate;
    sustainCoef = n > 0.5f ? 1.f - std::exp(-1.f / n) : 1.f;
}

}  // namespace nr
