// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/master_chain.h"

#include <cmath>
#include <cstring>

namespace nr {

namespace {

const float kPeakDecay = 0.9955f;   // per block, as the track meters

float unit(float v) { return v >= 0.f ? (v <= 1.f ? v : 1.f) : 0.f; }   // NaN becomes 0

}  // namespace

// ---- the buses' effects ----

void makeFullyWet(ModuleState& state, const ModuleInfo& info) {
    for (int i = 0; i < kParamsPerModule; ++i) {
        const ParamInfo* p = paramAt(info, i);
        if (p && std::strcmp(p->id, "mix") == 0) state.params[(size_t)i] = 1.f;
    }
}

ModuleState sendBusModule(const ModuleInfo& info) {
    ModuleState m;
    m.id = info.id;
    defaultParams(info, m.params.data());
    makeFullyWet(m, info);
    return m;
}

void setNewTapeSends(Master& master, const ModuleRegistry& registry) {
    const char* ids[2] = {kDefaultSendA, kDefaultSendB};
    for (int k = 0; k < 2; ++k) {
        const ModuleInfo* info = registry.find(ids[k]);
        master.sendFx[(size_t)k] = info ? sendBusModule(*info) : ModuleState();
    }
}

// ---- scales ----

float eqGainDb(float v) { return (unit(v) - 0.5f) * (2.f * kEqRangeDb); }
float eqMidHz(float v) { return 100.f * std::pow(100.f, unit(v)); }
float compThresholdDb(float v) { return -48.f + 48.f * unit(v); }
float compRatio(float v) { return std::pow(20.f, unit(v)); }
float compAttackMs(float v) { return std::pow(100.f, unit(v)); }
float compReleaseMs(float v) { return 20.f * std::pow(100.f, unit(v)); }
float compMakeupDb(float v) { return 24.f * unit(v); }
float sendReturnToGain(float v) {
    const float l = unit(v) / 0.75f;
    return l * l;
}

// ---- ramps ----

void BlockRamp::jump(float v) {
    cur = target = v;
    step = 0.f;
    left = 0;
}

void BlockRamp::aim(float v) {
    if (v == target) return;
    target = v;
    left = kRampBlocks;
    step = (target - cur) / (float)kRampBlocks;
}

float BlockRamp::advance(float& from) {
    from = cur;
    if (left > 0) {
        --left;
        cur = left == 0 ? target : cur + step;
    }
    return cur;
}

// ---- send bus ----

void SendBus::reset() {
    idle_ = true;
    quiet_ = 0;
}

void SendBus::setReturn(float gain, bool jump) {
    if (jump) gain_.jump(gain);
    else gain_.aim(gain);
}

void SendBus::run(Effect* fx, float* left, float* right, bool fed, const HostClock& clock, float* mixL,
                  float* mixR) {
    float g0;
    const float g1 = gain_.advance(g0);
    peak_[0] *= kPeakDecay;
    peak_[1] *= kPeakDecay;
    if (!fx) {
        idle_ = true;
        quiet_ = 0;
        return;
    }
    bool input = false;
    if (fed) {
        for (int i = 0; i < kBlock && !input; ++i) input = left[i] != 0.f || right[i] != 0.f;
    }
    if (idle_ && !input) return;   // asleep: nothing in, nothing left to come out
    idle_ = false;

    fx->process(left, right, kBlock, clock);

    float out = 0.f;
    for (int i = 0; i < kBlock; ++i) {
        const float a = std::fabs(left[i]), b = std::fabs(right[i]);
        const float m = a > b ? a : b;
        out = m > out ? m : out;
    }
    if (input || !(out < kQuiet)) quiet_ = 0;
    else if (++quiet_ >= kIdleBlocks) idle_ = true;

    if (g0 == 0.f && g1 == 0.f) return;   // returned at nothing
    const float d = (g1 - g0) * (1.f / (float)kBlock);
    float pl = 0.f, pr = 0.f;
    for (int i = 0; i < kBlock; ++i) {
        const float g = g0 + d * (float)i;
        const float l = left[i] * g, r = right[i] * g;
        mixL[i] += l;
        mixR[i] += r;
        const float al = std::fabs(l), ar = std::fabs(r);
        pl = al > pl ? al : pl;
        pr = ar > pr ? ar : pr;
    }
    peak_[0] = pl > peak_[0] ? pl : peak_[0];
    peak_[1] = pr > peak_[1] ? pr : peak_[1];
}

// ---- master chain ----

MasterChain::MasterChain() {
    eq_.prepare((float)kSampleRate);
    comp_.prepare((float)kSampleRate);
}

void MasterChain::reset() {
    // The settings stay; only what the filters and the detector hold goes.
    eq_.reset();
    comp_.reset();
}

void MasterChain::configure(const Master& m, bool jump) {
    eq_.set(eqGainDb(m.eq[0]), eqGainDb(m.eq[1]), eqMidHz(m.eq[3]), eqGainDb(m.eq[2]), jump);
    comp_.set(compThresholdDb(m.comp[0]), compRatio(m.comp[1]), compAttackMs(m.comp[2]), compReleaseMs(m.comp[3]),
              compMakeupDb(m.comp[4]), jump);
}

void MasterChain::process(float* left, float* right) {
    eq_.process(left, right, kBlock);
    comp_.process(left, right, kBlock);
}

}  // namespace nr
