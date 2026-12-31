// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/mod/tiller.h"

#include <cmath>
#include <cstring>

namespace nr {

namespace {

constexpr const char* kLengthLabels[Tiller::kLengths] = {"1/4", "1/2", "1 bar", "2 bars", "4 bars", "8 bars"};
constexpr double kLengthBeats[Tiller::kLengths] = {1.0, 2.0, 4.0, 8.0, 16.0, 32.0};
constexpr const char* kStepLabels[Tiller::kStepChoices] = {"off", "2", "3", "4", "6", "8", "12", "16", "32"};
constexpr int kStepCounts[Tiller::kStepChoices] = {0, 2, 3, 4, 6, 8, 12, 16, 32};
constexpr const char* kAxisLabels[Tiller::kAxes] = {"up & down", "left & right", "reach"};
constexpr const char* kTriggerLabels[Tiller::kTriggers] = {"free", "key", "once"};
constexpr const char* kWayLabels[Tiller::kWays] = {"forward", "backward", "there & back"};
constexpr float kHandSeconds = 0.012f;   // the hand arrives once a screen frame

constexpr PageInfo kPages[1] = {
    {"tiller",
     {selector("length", "length", Tiller::kLengths, 3, kLengthLabels),
      param("smooth", "smooth", 0.1f, 0.f, 100.f, "%"),
      param("start", "start", 0.f, 0.f, 100.f, "%"),
      selector("steps", "steps", Tiller::kStepChoices, 0, kStepLabels)},
     {selector("axis", "axis", Tiller::kAxes, 0, kAxisLabels),
      selector("trigger", "trigger", Tiller::kTriggers, 0, kTriggerLabels),
      selector("polarity", "polarity", 2, 0, modsrc::kPolarityLabels),
      selector("way", "way", Tiller::kWays, 0, kWayLabels)}}};

constexpr ModuleInfo kInfo = {"nami.tiller", "Tiller", ModuleKind::Mod, 1, kPages,
                              "Stick motion. It steers as your hand did, for as long as you like."};

inline double wrap01(double x) {
    x -= std::floor(x);
    return x >= 1.0 ? 0.0 : x;
}

}  // namespace

// ---- the gesture ----

TillerData::TillerData() : ModuleData(kInfo.id) {}

void TillerData::set(const float* x, const float* y, int points) {
    count_ = points > 1 ? points : 0;
    for (int c = 0; c < kCurves; ++c) {
        v_[c].assign((size_t)count_ + (count_ ? 1u : 0u), 0.f);
        area_[c].assign(v_[c].size(), 0.0);
    }
    if (!count_) return;
    for (int i = 0; i < count_; ++i) {
        const float px = clamp(x[i], -1.f, 1.f), py = clamp(y[i], -1.f, 1.f);
        const float reach = std::sqrt(px * px + py * py);
        v_[kUpDown][(size_t)i] = py;
        v_[kLeftRight][(size_t)i] = px;
        v_[kReach][(size_t)i] = reach < 1.f ? reach : 1.f;
    }
    for (int c = 0; c < kCurves; ++c) {
        v_[c][(size_t)count_] = v_[c][0];
        for (size_t i = 1; i <= (size_t)count_; ++i)
            area_[c][i] = area_[c][i - 1] + 0.5 * ((double)v_[c][i - 1] + (double)v_[c][i]);
    }
}

void TillerData::setLive(float x, float y) {
    live_ = true;
    const float px = clamp(x, -1.f, 1.f), py = clamp(y, -1.f, 1.f), reach = std::sqrt(px * px + py * py);
    hand_[kUpDown] = py;
    hand_[kLeftRight] = px;
    hand_[kReach] = reach < 1.f ? reach : 1.f;
}

double TillerData::areaTo(int curve, double t) const {
    int i = (int)t;
    if (i >= count_) i = count_ - 1;
    const double f = t - (double)i;
    const double a = v_[curve][(size_t)i], b = v_[curve][(size_t)i + 1];
    return area_[curve][(size_t)i] + f * (a + 0.5 * f * (b - a));
}

float TillerData::at(int curve, double phase, double width) const {
    if (count_ < 2) return 0.f;
    const double n = (double)count_, t = wrap01(phase) * n;
    const double half = 0.5 * clamp(width, 0.0, 1.0) * n;
    if (half < 0.01) {
        int i = (int)t;
        if (i >= count_) i = count_ - 1;
        const float f = (float)(t - (double)i), a = v_[curve][(size_t)i];
        return a + f * (v_[curve][(size_t)i + 1] - a);
    }
    const double all = area_[curve][(size_t)count_];
    double lo = t - half, hi = t + half, area = 0.0;
    if (lo < 0.0) {
        lo += n;
        area += all;
    }
    if (hi > n) {
        hi -= n;
        area += all;
    }
    area += areaTo(curve, hi) - areaTo(curve, lo);
    return (float)(area / (2.0 * half));
}

// ---- the source ----

const ModuleInfo& Tiller::moduleInfo() { return kInfo; }
const ModuleInfo& Tiller::info() const { return kInfo; }

double Tiller::beatsOf(float lengthValue) { return kLengthBeats[stepOf(clamp(lengthValue, 0.f, 1.f), kLengths)]; }

Tiller::Tiller() {
    ctl_.init(kInfo);
    prepare(kSampleRate);
}

void Tiller::prepare(double sampleRate) {
    blockSeconds_ = (float)((double)kBlock / (sampleRate > 1000.0 ? sampleRate : (double)kSampleRate));
    reset();
}

void Tiller::reset() {
    beats_ = 0.0;
    place_ = 0.0;
    hand_ = out_ = 0.f;
    wasLive_ = false;
    for (float& c : curve_) c = 0.f;
    refresh_ = 0;
}

void Tiller::setParam(int index, float value) { ctl_.set(index, value); }

void Tiller::setData(const ModuleData* data) {
    data_ = data && data->module && std::strcmp(data->module, kInfo.id) == 0 ? static_cast<const TillerData*>(data) : nullptr;
}

// `loop` counts loops: 0.25 is a quarter of the way through the first, 1.25 through the second.
double Tiller::placeOf(double loop) const {
    double p;
    switch (ctl_.step(kWay, kWays)) {
    case 1: p = 1.0 - wrap01(loop); break;
    case 2: {
        const double q = 2.0 * wrap01(0.5 * loop);
        p = q < 1.0 ? q : 2.0 - q;
        break;
    }
    default: p = wrap01(loop); break;
    }
    return wrap01(p + (double)ctl_.v[kStart]);
}

double Tiller::held(double place) const {
    const int steps = kStepCounts[ctl_.step(kSteps, kStepChoices)];
    if (!steps) return place;
    int k = (int)(place * (double)steps);
    if (k >= steps) k = steps - 1;
    return ((double)k + 0.5) / (double)steps;
}

float Tiller::valueAt(double place) const {
    if (!data_ || data_->count() < 2) return 0.f;
    const double s = (double)ctl_.v[kSmooth];
    const float v = data_->at(ctl_.step(kAxis, kAxes), held(place), 0.5 * s * s);
    return clamp(ctl_.step(kPolarity, 2) == 1 ? std::fabs(v) : v, -1.f, 1.f);
}

float Tiller::tick(const ModInput& in) {
    const double length = kLengthBeats[ctl_.step(kLength, kLengths)];
    const int trigger = ctl_.step(kTrigger, kTriggers);
    if (trigger == 0) {
        if (in.clock.playing) beats_ = in.clock.beat;
    } else if (in.keys > 0) {
        beats_ = 0.0;
    }
    double loop = beats_ / length;
    if (trigger == 2) {
        // Once: it stays on the gesture's last point (there and back, on its first), rather than
        // on the way from there to the loop's beginning.
        const double point = data_ && data_->count() > 0 ? 1.0 / (double)data_->count() : 0.0;
        const double end = ctl_.step(kWay, kWays) == 2 ? 2.0 : 1.0 - point;
        if (loop > end - 1e-6) loop = end - 1e-6;
    }
    place_ = placeOf(loop);

    if (data_ && data_->live()) {
        const float hand = data_->hand(ctl_.step(kAxis, kAxes));
        const float to = ctl_.step(kPolarity, 2) == 1 ? std::fabs(hand) : hand;
        hand_ = wasLive_ ? hand_ + (to - hand_) * modsrc::blockCoef(kHandSeconds, blockSeconds_) : to;
        wasLive_ = true;
        out_ = hand_;
    } else {
        wasLive_ = false;
        out_ = valueAt(place_);
    }

    for (int k = 0; k < 2; ++k) {
        curve_[refresh_] = valueAt(((double)refresh_ + 0.5) / 128.0);
        refresh_ = (refresh_ + 1) & 127;
    }

    // On to the next block; with the tape playing and no trigger, the tape says where that is.
    const double rate = in.clock.playing ? std::fabs((double)in.clock.tapeRate) : 1.0;
    beats_ += modsrc::safeBpm(in.clock.bpm) / 60.0 * (double)blockSeconds_ * rate;
    // A loop that runs by itself is kept near its beginning, where the sums stay exact.
    if (trigger != 2 && beats_ >= 2.0 * length) beats_ -= 2.0 * length * std::floor(beats_ / (2.0 * length));
    return out_;
}

void Tiller::publish(LiveState& out) const {
    out.v[kLiveOut] = out_;
    out.v[kLivePlace] = (float)place_;
    const bool loaded = data_ && data_->count() >= 2;
    out.v[kLiveLoaded] = loaded ? 1.f : 0.f;
    out.v[kLiveHand] = data_ && data_->live() ? 1.f : 0.f;
    for (int i = 0; i < 128; ++i) out.scope[i] = curve_[i];
    out.v[15] = 1.f;
    out.level = std::fabs(out_) < 1.f ? std::fabs(out_) : 1.f;
    out.voices = 0;
    out.lastNote = 0;
}

}  // namespace nr
