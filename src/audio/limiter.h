// SPDX-License-Identifier: GPL-3.0-or-later
// A small stereo soft limiter for the master. Below the threshold the signal passes through
// untouched, bit for bit. Above it the level is squeezed smoothly towards full scale and never
// reaches it. The dsp module's limiter replaces this one later.
#pragma once

namespace nr {

constexpr float kLimiterThreshold = 0.70794578f;   // -3 dBFS

class SoftLimiter {
public:
    void reset() { env_ = 0.f; gain_ = 1.f; }
    void process(float* left, float* right, int frames);
    float gain() const { return gain_; }   // gain applied to the last frame; 1 = not limiting

private:
    float env_ = 0.f;    // stereo-linked peak envelope: instant attack, slow release
    float gain_ = 1.f;
};

}  // namespace nr
