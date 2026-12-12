// SPDX-License-Identifier: GPL-3.0-or-later
// nami.disc: a magneto-optical disc recorder with the data compression of its day. The three
// stages (DESIGN.md section 5):
//
//   record     the codec, which works on frames of 512 samples (10.7 ms). For each frame it
//              measures how busy the top band (above 5.5 kHz) is: loud, and noise-like rather
//              than tonal (a two-tap linear predictor that cannot follow it). A busy frame has
//              too few bits for its top band, so there it is
//              - smeared: part of it runs through two short allpasses (0.6 and 1 ms);
//              - swirled: its level wanders by up to +-2 dB from one frame to the next;
//              - and given quantising noise at 2 to 8 % of its level, spread evenly over the
//                whole frame. Where a frame holds a sudden attack, that noise sounds before
//                the attack: the pre-echo, at most one frame early.
//              The codec looks one frame ahead, so it hands its audio back 512 frames late;
//              print and bounce take that back out (TapeRecordStage::latency()).
//   transport  none: the disc is read into a buffer, so its speed never reaches the sound.
//   playback   the decoder: the same smear and swirl on busy material, measured as it goes
//              (no lookahead, so no pre-echo, and nothing added). No hiss.
// Below 5.5 kHz, and wherever the top band is quiet or tonal, the sound passes as it was.
//
// The character amount (0..2, 1 as above; audio/machine.h) scales the smear, the swirl, and the
// quantising noise, in the codec and the decoder alike. At none both are left out.
#pragma once

#include "audio/machines/machine_dsp.h"

namespace nr {
namespace machines {

constexpr int kDiscFrame = 512;

// The top band's split and smear, shared by the two stages. The top band is a steep (fourth
// order) high-pass, so next to nothing below 4 kHz is in it, and the rest is x minus it: put
// back together unchanged, the two are x again.
class DiscBand {
public:
    void configure();
    void clear();
    // The rest of x; the top band goes to `high`.
    Pair split(Pair x, Pair& high) {
        high = split2_.run(split1_.run(x));
        return x - high;
    }
    // c * high + s * high through the two allpasses.
    Pair smear(Pair high, float c, float s);
    void settle();   // once a block: states that have died away to exactly zero

private:
    enum { kLine = 64, kMask = 63 };
    Biquad2 split1_, split2_;
    Pair line1_[kLine], line2_[kLine];
    unsigned w_ = 0;
};

// How busy the top band is over a stretch of frames: loud, and not predictable. The sums are
// kept per channel in the pair (a frame of the codec is short enough for floats).
struct DiscMeasure {
    Pair s0 = pair(0.f), s1 = pair(0.f), s2 = pair(0.f);   // sums of h h, h h-1, and h h-2
    Pair h1 = pair(0.f), h2 = pair(0.f);
    int frames = 0;

    void start() {
        s0 = s1 = s2 = pair(0.f);
        frames = 0;
    }
    void add(Pair h) {
        s0 += h * h;
        s1 += h * h1;
        s2 += h * h2;
        h2 = h1;
        h1 = h;
        ++frames;
    }
    float busy() const;            // 0 (quiet or tonal) .. 1 (loud and noisy)
    float rms(int channel) const;  // of the top band
    static float flatness(double r0, double r1, double r2);   // 0 predictable .. 1 not at all
};

class DiscRecord {
public:
    void configure(float amount = 1.f);   // the character amount
    void reset();
    void process(float* left, float* right, int frames);
    static int latency() { return kDiscFrame; }
    float lastBusy() const { return busy_; }

private:
    void encode();

    DiscBand band_;
    DiscMeasure measure_;
    Biquad2 noise1_, noise2_;   // the quantising noise lives in the top band too
    Rng rng_;
    float in_[2][kDiscFrame], out_[2][kDiscFrame];
    Pair lo_[kDiscFrame], hi_[kDiscFrame];
    int pos_ = 0;
    float busy_ = 0.f, theta_ = 0.f, swirl_ = 1.f, sigma_[2] = {0.f, 0.f};
    float smear_ = 0.f, swirlAmt_ = 0.f, noiseMin_ = 0.f, noiseMax_ = 0.f;
};

// The live stage. One engine block per call.
class DiscPlay {
public:
    void configure(float amount = 1.f);
    // Another character amount, keeping every state (for a crossfade from a copy of this).
    void setCharacter(float amount);
    void reset(uint32_t seed);   // the swirl starts over from the seed
    void clear();
    void process(float* left, float* right, int frames, const PlayClock& clock);
    float busy() const { return busy_; }

private:
    DiscBand band_;
    DiscMeasure measure_;
    Rng rng_;
    float busy_ = 0.f, theta_ = 0.f;
    float swirlFrom_ = 1.f, swirlTo_ = 1.f;
    int frameAt_ = 0;   // frames into the current codec frame
    float smear_ = 0.f, swirlAmt_ = 0.f;
};

}  // namespace machines
}  // namespace nr
