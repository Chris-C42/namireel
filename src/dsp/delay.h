// SPDX-License-Identifier: GPL-3.0-or-later
// Delay line with interpolated reads, an allpass built on it, and the interpolator itself.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/types.h"

namespace nr {

// Four-point, third-order Hermite (Catmull-Rom) interpolation. Returns the curve through y0
// (t = 0) and y1 (t = 1), with slopes taken from the neighbours ym1 and y2.
inline float hermite4(float ym1, float y0, float y1, float y2, float t) {
    const float c1 = 0.5f * (y1 - ym1);
    const float c2 = ym1 - 2.5f * y0 + 2.f * y1 - 0.5f * y2;
    const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
    return ((c3 * t + c2) * t + c1) * t + y0;
}

// A circular buffer whose size is a power of two.
//
// Delays count back from the write position: readInt(1) is the sample written last, and a
// loop that reads before it writes gets y[n] = x[n - d] from read(d).
class DelayLine {
public:
    // Allocates. Call from prepare(), never while rendering. Fractional reads may then use
    // any delay from 2 to maxDelaySamples; whole-sample reads any from 1.
    void prepare(int maxDelaySamples) {
        if (maxDelaySamples < 4) maxDelaySamples = 4;
        maxDelay_ = maxDelaySamples;
        size_t size = 8;
        while (size < (size_t)maxDelaySamples + 4) size <<= 1;
        buf_.assign(size, 0.f);
        mask_ = (uint32_t)(size - 1);
        w_ = 0;
    }
    void clear() {
        std::fill(buf_.begin(), buf_.end(), 0.f);
        w_ = 0;
    }
    int maxDelay() const { return maxDelay_; }
    // How many samples the buffer holds: after this many writes, nothing older is left.
    int size() const { return (int)buf_.size(); }

    void write(float x) {
        buf_[w_ & mask_] = x;
        ++w_;
    }

    // The sample written `delay` writes ago (1 = the latest). No range check.
    float readInt(int delay) const { return buf_[(w_ - (uint32_t)delay) & mask_]; }

    // A fractional delay, Hermite interpolated. Held to [2, maxDelay].
    float read(float delay) const {
        delay = clamp(delay, 2.f, (float)maxDelay_);
        const int di = (int)delay;
        const float t = delay - (float)di;
        const uint32_t i = w_ - (uint32_t)di;
        return hermite4(buf_[(i + 1) & mask_], buf_[i & mask_], buf_[(i - 1) & mask_], buf_[(i - 2) & mask_], t);
    }

private:
    std::vector<float> buf_;
    uint32_t mask_ = 0, w_ = 0;
    int maxDelay_ = 0;
};

// Schroeder allpass: flat magnitude, smeared phase. H(z) = (z^-D - g) / (1 - g z^-D).
class Allpass {
public:
    void prepare(int maxDelaySamples) {
        line_.prepare(maxDelaySamples);
        delay_ = maxDelaySamples;
    }
    void clear() { line_.clear(); }
    void setDelay(int samples) { delay_ = clamp(samples, 1, line_.maxDelay()); }

    // |g| < 1.
    float process(float x, float g) {
        const float d = line_.readInt(delay_);
        const float v = x + g * d;
        line_.write(v);
        return d - g * v;
    }

private:
    DelayLine line_;
    int delay_ = 1;
};

}  // namespace nr
