// SPDX-License-Identifier: GPL-3.0-or-later
// Smoothed values: a one-pole follower for controls that move at any time, and a linear
// ramp for values that are set once per block and must arrive exactly.
#pragma once

#include <cmath>

#include "core/types.h"

namespace nr {

// Exponential follower: value += (target - value) * coef on every next().
class OnePoleSmoother {
public:
    // `seconds` is the time constant (63% of the way); `rate` is how often next() runs.
    void setTime(float seconds, float rate) {
        const float n = seconds * rate;
        coef_ = n > 0.01f ? 1.f - std::exp(-1.f / n) : 1.f;
    }
    void setCoef(float coef) { coef_ = clamp(coef, 0.f, 1.f); }
    void setTarget(float target) { target_ = target; }
    void snap(float value) { value_ = target_ = value; }

    float next() {
        value_ += (target_ - value_) * coef_;
        return value_;
    }
    float value() const { return value_; }
    float target() const { return target_; }
    // True once the value is within `eps` of the target. A slow follower stops a hair short
    // of its target in float arithmetic (about 1e-5 for a 10 ms time at 48 kHz), so do not
    // ask for much less than the default.
    bool settled(float eps = 1e-4f) const { return std::fabs(target_ - value_) <= eps; }

private:
    float value_ = 0.f, target_ = 0.f, coef_ = 1.f;
};

// Straight line to a target over a fixed number of steps, landing on it exactly.
class LinearRamp {
public:
    void snap(float value) {
        value_ = target_ = value;
        inc_ = 0.f;
        left_ = 0;
    }
    // After `steps` calls to next() the value equals `target`.
    void setTarget(float target, int steps) {
        target_ = target;
        if (steps <= 0) {
            snap(target);
            return;
        }
        inc_ = (target - value_) / (float)steps;
        left_ = steps;
    }
    float next() {
        if (left_ > 0) {
            value_ += inc_;
            if (--left_ == 0) value_ = target_;
        }
        return value_;
    }
    float value() const { return value_; }
    float target() const { return target_; }
    bool moving() const { return left_ > 0; }

private:
    float value_ = 0.f, target_ = 0.f, inc_ = 0.f;
    int left_ = 0;
};

}  // namespace nr
