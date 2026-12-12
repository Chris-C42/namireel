// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/machines/twelve.h"

#include "audio/machine.h"

namespace nr {
namespace machines {

namespace {

const double kGuardHz = 12000.0;
const double kOpenHz = 22000.0;               // the guard filter at a character of nearly none
const float kMinSpeed = 0.125f, kMaxSpeed = 2.f;
// Ordinary material loses a little to the held steps (they droop towards the top); this gives
// it back before the rounding, so the output still sits exactly on the 12-bit steps.
const float kPlayMakeup = 1.f;

}  // namespace

void TwelveRecord::configure(float amount) {
    guard_.lowpass(amount == 1.f ? kGuardHz : bandAtCharacter(kGuardHz, amount, kOpenHz), 0.7071);
    reset();
}

void TwelveRecord::reset() { guard_.clear(); }

void TwelveRecord::pre(float* l, float* r, int n) {
    for (int i = 0; i < n; ++i) {
        const Pair y = guard_.run(pair(l[i], r[i]));
        // The converter's full scale: past it, a hard edge.
        l[i] = clamp(y[0], -1.f, 1.f);
        r[i] = clamp(y[1], -1.f, 1.f);
    }
    guard_.settle();
}

float TwelvePlay::clockHz(float rate, float clock) {
    float speed = std::fabs(rate);
    if (!(speed > 0.f)) speed = 1.f;   // standing still (or not a number): the clock idles at its own rate
    return clock * clamp(speed, kMinSpeed, kMaxSpeed);
}

void TwelvePlay::configure(float amount) {
    setCharacter(amount);
    reset();
}

void TwelvePlay::setCharacter(float amount) {
    // The converter's clock and word length move as the record stage's do (audio/machine.h):
    // 12 bits at 26.04 kHz at 100 %, 8 bits at 13.02 kHz at 200 %, towards 16 bits and 48 kHz
    // below. Its clock reaching the frames' own rate takes every frame.
    if (amount == 1.f) {
        clock_ = kTwelveClockHz;
        steps_ = kTwelveSteps;
    } else {
        clock_ = float(bandAtCharacter(kTwelveClockHz, amount, double(kSampleRate)));
        if (!(clock_ > 0.f)) clock_ = float(kSampleRate);
        const int bits = amount > 0.f ? clamp(int(std::lround(16.f - 4.f * amount)), 4, 16) : 16;
        steps_ = float(1 << (bits - 1));
    }
    invSteps_ = 1.f / steps_;
}

void TwelvePlay::reset() {
    phase_ = 1.f;   // the next frame is taken
    held_[0] = held_[1] = 0.f;
}

void TwelvePlay::process(float* l, float* r, int n, const PlayClock& clock) {
    const float step = clockHz(clock.rate, clock_) / float(kSampleRate);
    const float steps = steps_, inv = invSteps_;
    float phase = phase_, h0 = held_[0], h1 = held_[1];
    for (int i = 0; i < n; ++i) {
        phase += step;
        if (phase >= 1.f) {
            phase -= 1.f;
            if (phase >= 1.f) phase = 0.f;   // faster than the frames: take every one
            h0 = std::floor(l[i] * kPlayMakeup * steps + 0.5f) * inv;
            h1 = std::floor(r[i] * kPlayMakeup * steps + 0.5f) * inv;
        }
        l[i] = h0;
        r[i] = h1;
    }
    phase_ = phase;
    held_[0] = h0;
    held_[1] = h1;
}

}  // namespace machines
}  // namespace nr
