// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/mod/gull.h"

#include <cmath>

#include "dsp/fastmath.h"

namespace nr {

namespace {

constexpr float kMinRate = 0.05f, kMaxRate = 30.f;
constexpr const char* kLoopLabels[Gull::kLoopChoices] = {"off", "2", "3", "4", "6", "8", "12", "16", "32"};
constexpr int kLoopSteps[Gull::kLoopChoices] = {0, 2, 3, 4, 6, 8, 12, 16, 32};
// How far back valueAt() looks for the last step that took a new value. Past this the
// pattern's first value stands in: with a chance this small the value hardly ever moves.
constexpr int kLookBack = 64;

constexpr PageInfo kPages[1] = {
    {"gull",
     {param("rate", "rate", 0.6850f, kMinRate, kMaxRate, "hz", ParamCurve::Exp),   // 4 a second
      param("glide", "glide", 0.f, 0.f, 100.f, "%"),
      param("chance", "chance", 1.f, 0.f, 100.f, "%"),
      selector("loop", "loop", Gull::kLoopChoices, 0, kLoopLabels)},
     {selector("sync", "sync", modsrc::kSyncSteps, 0, modsrc::kSyncLabels),
      selector("trigger", "trigger", 2, 0, modsrc::kTriggerLabels),
      selector("polarity", "polarity", 2, 0, modsrc::kPolarityLabels),
      selector("seed", "seed", Gull::kSeeds, 0)}}};

constexpr ModuleInfo kInfo = {"nami.gull", "Gull", ModuleKind::Mod, 1, kPages,
                              "Random values. It goes where it likes, and comes back to the same chips."};

int64_t posMod(int64_t a, int64_t m) {
    const int64_t r = a % m;
    return r < 0 ? r + m : r;
}

}  // namespace

const ModuleInfo& Gull::moduleInfo() { return kInfo; }
const ModuleInfo& Gull::info() const { return kInfo; }

Gull::Gull() {
    ctl_.init(kInfo);
    prepare(kSampleRate);
}

void Gull::prepare(double sampleRate) {
    const double sr = sampleRate > 1000.0 ? sampleRate : (double)kSampleRate;
    blockSeconds_ = (float)((double)kBlock / sr);
    reset();
}

void Gull::reset() {
    n_ = 0;
    frac_ = 0.0;
    rateHz_ = 4.0;
    started_ = false;
    from_ = to_ = cur_ = out_ = 0.f;
    chanceFor_ = -1.f;
    seedFor_ = loopFor_ = -1;
    history_.clear();
}

void Gull::setParam(int index, float value) { ctl_.set(index, value); }

int Gull::loopLength() const { return kLoopSteps[ctl_.step(kLoop, kLoopChoices)]; }

float Gull::valueAt(int64_t n) const {
    const uint32_t seed = (uint32_t)ctl_.step(kSeed, kSeeds);
    const int loop = loopLength();
    const float chance = ctl_.v[kChance];
    for (int back = 0; back < kLookBack; ++back) {
        const int64_t k = loop ? posMod(n - back, loop) : n - back;
        // A chance of 1 always passes (hashUnit is below 1), and 0 never does.
        if (modsrc::hashUnit(modsrc::hashStep(k, seed, 1u)) < chance)
            return modsrc::hashBipolar(modsrc::hashStep(k, seed, 0u));
    }
    return modsrc::hashBipolar(modsrc::hashStep(0, seed, 2u));
}

float Gull::tick(const ModInput& in) {
    const int sync = ctl_.step(kSync, modsrc::kSyncSteps);
    const bool key = ctl_.step(kTrigger, 2) == 1;
    const double beats = modsrc::kSyncBeats[sync];
    rateHz_ = sync ? modsrc::safeBpm(in.clock.bpm) / (60.0 * beats) : (double)expMap(kMinRate, kMaxRate, ctl_.v[kRate]);

    bool newStep = !started_;
    if (key) {
        if (in.keys > 0) {
            ++n_;
            frac_ = 0.0;
            newStep = true;
        }
    } else if (sync > 0 && in.clock.playing) {
        const double x = in.clock.beat / beats;
        const int64_t n = modsrc::floorI(x);
        frac_ = x - (double)n;
        if (n != n_) newStep = true;
        n_ = n;
    }
    // The pattern changed under the step (chance, seed, loop): the step takes its new value.
    const int seed = ctl_.step(kSeed, kSeeds), loop = ctl_.step(kLoop, kLoopChoices);
    const bool patternChanged = ctl_.v[kChance] != chanceFor_ || seed != seedFor_ || loop != loopFor_;
    chanceFor_ = ctl_.v[kChance];
    seedFor_ = seed;
    loopFor_ = loop;
    if (newStep) {
        to_ = valueAt(n_);
        from_ = started_ ? cur_ : to_;
        started_ = true;
    } else if (patternChanged) {
        to_ = valueAt(n_);
    }

    // A glide stands where it will be at the end of this block, so the last block of a step has
    // arrived: at any rate and any glide the steps reach their values (wave 4 stopped up to 1.5 %
    // short of them on fast synced steps).
    const float glide = ctl_.v[kGlide];
    const bool tapeSteps = sync > 0 && in.clock.playing && !key;
    const double perBlock = rateHz_ * (double)blockSeconds_ * (tapeSteps ? std::fabs((double)in.clock.tapeRate) : 1.0);
    const float f = (float)(frac_ + perBlock);
    if (glide > 0.f && f < glide) {
        const float t = f / glide;
        cur_ = from_ + (to_ - from_) * (t * t * (3.f - 2.f * t));
    } else {
        cur_ = to_;
    }
    out_ = ctl_.step(kPolarity, 2) == 1 ? 0.5f * (cur_ + 1.f) : cur_;

    // On to the next block: free running, the clock moves on; a key-triggered step only
    // counts its glide; a synced one with the tape playing waits for the tape.
    if (!(sync > 0 && in.clock.playing && !key)) {
        frac_ += rateHz_ * (double)blockSeconds_;
        if (key) {
            if (frac_ > 1.0) frac_ = 1.0;
        } else {
            while (frac_ >= 1.0) {
                frac_ -= 1.0;
                ++n_;
                from_ = cur_;
                to_ = valueAt(n_);
            }
        }
    }
    history_.push(out_);
    return out_;
}

void Gull::publish(LiveState& out) const {
    out.v[kLiveOut] = out_;
    out.v[kLiveStep] = clamp((float)frac_, 0.f, 1.f);
    out.v[kLiveTarget] = ctl_.step(kPolarity, 2) == 1 ? 0.5f * (to_ + 1.f) : to_;
    out.v[kLiveRate] = clamp((float)rateHz_ / 30.f, 0.f, 1.f);
    history_.copyTo(out.scope, out.v[15]);
    out.level = std::fabs(out_) < 1.f ? std::fabs(out_) : 1.f;
    out.voices = 0;
    out.lastNote = 0;
}

}  // namespace nr
