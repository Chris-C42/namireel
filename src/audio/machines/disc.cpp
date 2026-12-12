// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/machines/disc.h"

#include <cstring>

#include "dsp/fastmath.h"

namespace nr {
namespace machines {

namespace {

const double kSplitHz = 5500.0;
const unsigned kDelay1 = 29, kDelay2 = 47;     // 0.6 and 1 ms
const float kAllpass = 0.5f;
const float kSmear = 0.6f;                     // radians of the turn from the band to its smear, when busiest
const float kSwirl = 0.25f;                    // the top band's level wanders by this much, when busiest
const float kNoiseMin = 0.02f, kNoiseMax = 0.06f;   // quantising noise against the band's level
const float kQuietDb = -50.f, kLoudDb = -26.f; // the top band's RMS over which "loud" goes from 0 to 1
const float kFlatFrom = 0.15f, kFlatSpan = 0.45f;   // how unpredictable counts as noise-like
const int kRamp = 64;                          // frames over which one codec frame's settings meet the next's
const float kBusyGlide = 0.15f;                // per block, in the decoder
const float kUnitNoise = 1.97f;                // -1..1 white noise through the top band's filter has an RMS
                                               // of about 0.51; this brings it to 1

inline float smooth01(float t) {
    t = clamp(t, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

}  // namespace

// ---- the band ----

void DiscBand::configure() {
    // Fourth-order Butterworth: two sections with the Qs of its pole pairs.
    split1_.highpass(kSplitHz, 0.5412);
    split2_.highpass(kSplitHz, 1.3066);
    clear();
}

void DiscBand::clear() {
    split1_.clear();
    split2_.clear();
    for (int i = 0; i < kLine; ++i) line1_[i] = line2_[i] = pair(0.f);
    w_ = 0;
}

Pair DiscBand::smear(Pair h, float c, float s) {
    const Pair g = pair(kAllpass);
    const Pair d1 = line1_[(w_ - kDelay1) & kMask];
    const Pair v1 = h + g * d1;
    const Pair y1 = d1 - g * v1;
    line1_[w_ & kMask] = v1;
    const Pair d2 = line2_[(w_ - kDelay2) & kMask];
    const Pair v2 = y1 + g * d2;
    const Pair y2 = d2 - g * v2;
    line2_[w_ & kMask] = v2;
    ++w_;
    return pair(c) * h + pair(s) * y2;
}

void DiscBand::settle() {
    split1_.settle();
    split2_.settle();
    for (int i = 0; i < kLine; ++i) {
        line1_[i] = settled(line1_[i]);
        line2_[i] = settled(line2_[i]);
    }
}

// ---- the measure ----

float DiscMeasure::flatness(double r0, double r1, double r2) {
    if (!(r0 > 1e-12)) return 0.f;
    const double det = r0 * r0 - r1 * r1;
    if (!(det > r0 * r0 * 1e-9)) return 0.f;   // follows itself exactly: a pure tone at most
    // The best two-tap predictor from the normal equations, and what it leaves unexplained.
    const double a1 = r1 * (r0 - r2) / det, a2 = (r0 * r2 - r1 * r1) / det;
    const double err = r0 - a1 * r1 - a2 * r2;
    return float(clamp(err / r0, 0.0, 1.0));
}

float DiscMeasure::busy() const {
    if (frames <= 0) return 0.f;
    const double r0 = double(s0[0]) + double(s0[1]), r1 = double(s1[0]) + double(s1[1]), r2 = double(s2[0]) + double(s2[1]);
    const double ms = r0 / (2.0 * double(frames));
    if (!(ms > 1e-14)) return 0.f;
    const float db = 3.0103f * fastLog2(float(ms));
    const float loud = smooth01((db - kQuietDb) / (kLoudDb - kQuietDb));
    const float noisy = smooth01((flatness(r0, r1, r2) - kFlatFrom) / kFlatSpan);
    return loud * noisy;
}

float DiscMeasure::rms(int channel) const {
    if (frames <= 0) return 0.f;
    return std::sqrt(s0[channel & 1] / float(frames));
}

// ---- record: the codec ----

void DiscRecord::configure(float amount) {
    band_.configure();
    noise1_.highpass(kSplitHz, 0.5412);
    noise2_.highpass(kSplitHz, 1.3066);
    // The character amount scales what too few bits do to a busy frame: the smear, the swirl,
    // and the quantising noise.
    smear_ = kSmear * amount;
    swirlAmt_ = kSwirl * amount;
    noiseMin_ = kNoiseMin * amount;
    noiseMax_ = kNoiseMax * amount;
    reset();
}

void DiscRecord::reset() {
    band_.clear();
    measure_ = DiscMeasure();
    noise1_.clear();
    noise2_.clear();
    rng_.seed(1, 0xd15cu);
    std::memset(in_, 0, sizeof in_);
    std::memset(out_, 0, sizeof out_);
    pos_ = 0;
    busy_ = theta_ = 0.f;
    swirl_ = 1.f;
    sigma_[0] = sigma_[1] = 0.f;
}

void DiscRecord::process(float* l, float* r, int n) {
    for (int i = 0; i < n; ++i) {
        const float a = out_[0][pos_], b = out_[1][pos_];
        in_[0][pos_] = l[i];
        in_[1][pos_] = r[i];
        l[i] = a;
        r[i] = b;
        if (++pos_ == kDiscFrame) {
            encode();
            pos_ = 0;
        }
    }
}

void DiscRecord::encode() {
    // First the whole frame is split and its top band measured: the codec sees the frame
    // before it decides anything about it.
    measure_.start();
    for (int k = 0; k < kDiscFrame; ++k) {
        lo_[k] = band_.split(pair(in_[0][k], in_[1][k]), hi_[k]);
        measure_.add(hi_[k]);
    }
    band_.settle();
    const float busy = measure_.busy();
    const float theta = smear_ * busy;
    const float swirl = 1.f + swirlAmt_ * busy * rng_.bipolar();
    const float share = noiseMin_ + (noiseMax_ - noiseMin_) * busy;
    const float sigma[2] = {share * measure_.rms(0), share * measure_.rms(1)};

    // Then it is put back together, the settings moving from the last frame's to this one's
    // over the first few frames, so nothing steps at a frame edge.
    const float c0 = fastCos(theta_), s0 = fastSin(theta_), c1 = fastCos(theta), s1 = fastSin(theta);
    for (int k = 0; k < kDiscFrame; ++k) {
        const float t = k < kRamp ? float(k + 1) / float(kRamp) : 1.f;
        const float c = c0 + (c1 - c0) * t, s = s0 + (s1 - s0) * t, g = swirl_ + (swirl - swirl_) * t;
        const float w0 = rng_.bipolar(), w1 = rng_.bipolar();
        const Pair nz = noise2_.run(noise1_.run(pair(w0, w1))) *
                        pair(kUnitNoise * (sigma_[0] + (sigma[0] - sigma_[0]) * t), kUnitNoise * (sigma_[1] + (sigma[1] - sigma_[1]) * t));
        const Pair y = lo_[k] + band_.smear(hi_[k], c, s) * pair(g) + nz;
        out_[0][k] = y[0];
        out_[1][k] = y[1];
    }
    band_.settle();
    noise1_.settle();
    noise2_.settle();
    busy_ = busy;
    theta_ = theta;
    swirl_ = swirl;
    sigma_[0] = sigma[0];
    sigma_[1] = sigma[1];
}

// ---- playback: the decoder ----

void DiscPlay::configure(float amount) {
    band_.configure();
    setCharacter(amount);
    clear();
    reset(1);
}

void DiscPlay::setCharacter(float amount) {
    smear_ = kSmear * amount;
    swirlAmt_ = kSwirl * amount;
}

void DiscPlay::reset(uint32_t seed) {
    rng_.seed(seed, 0xd15du);
    frameAt_ = 0;
}

void DiscPlay::clear() {
    band_.clear();
    measure_ = DiscMeasure();
    busy_ = theta_ = 0.f;
    swirlFrom_ = swirlTo_ = 1.f;
}

void DiscPlay::process(float* l, float* r, int n, const PlayClock&) {
    const float theta = smear_ * busy_;
    const float c0 = fastCos(theta_), s0 = fastSin(theta_), c1 = fastCos(theta), s1 = fastSin(theta);
    const float dn = 1.f / float(n > 0 ? n : 1);
    measure_.start();
    for (int i = 0; i < n; ++i) {
        if (frameAt_ == 0) {
            swirlFrom_ = swirlTo_;
            swirlTo_ = 1.f + swirlAmt_ * busy_ * rng_.bipolar();
        }
        const float g = swirlFrom_ + (swirlTo_ - swirlFrom_) * (float(frameAt_ + 1) / float(kDiscFrame));
        frameAt_ = frameAt_ + 1 == kDiscFrame ? 0 : frameAt_ + 1;
        const float t = float(i + 1) * dn;
        Pair hi;
        const Pair lo = band_.split(pair(l[i], r[i]), hi);
        const Pair y = lo + band_.smear(hi, c0 + (c1 - c0) * t, s0 + (s1 - s0) * t) * pair(g);
        measure_.add(hi);
        l[i] = y[0];
        r[i] = y[1];
    }
    band_.settle();
    theta_ = theta;
    busy_ += (measure_.busy() - busy_) * kBusyGlide;
    if (busy_ < 1e-6f) busy_ = 0.f;
}

}  // namespace machines
}  // namespace nr
