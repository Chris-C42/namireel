// SPDX-License-Identifier: GPL-3.0-or-later
// A module swapped while it sounds (a patch or a quick slot switched while playing) eases out over
// a few milliseconds instead of leaving a step in the sound, and a swap that nothing sounds
// through changes nothing.
#include <algorithm>
#include <cmath>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "engines/registry.h"
#include "fakes.h"

using namespace nr;
using namespace nrtest;

namespace {

const ModuleRegistry& builtin() {
    static ModuleRegistry r;
    if (r.count(ModuleKind::Synth) == 0) registerBuiltinModules(r);
    return r;
}

void put(ModuleState& ms, const char* id) {
    ms = ModuleState();
    ms.id = id;
    if (id[0]) defaultParams(*builtin().find(id), ms.params.data());
}

// Seconds of a held low note, the sound changed by `change` at a third of the way.
template <typename F>
std::vector<float> heldThrough(F change, int offset) {
    Project p = emptyProject();
    TakeStore takes;
    put(p.sounds[0].instrument, "nami.tide");
    p.sounds[0].instrument.params[4] = 0.f;   // no detune: a steady level
    AudioEngine e(builtin());
    e.setSnapshot(makeSnapshot(p, takes));
    e.noteOn(0, 45, 0.9f);
    std::vector<float> out((size_t)kSampleRate * 2);
    const int at = kSampleRate / 3 / kBlock * kBlock + offset * kBlock;
    e.render(out.data(), at, nullptr);
    change(p);
    e.setSnapshot(makeSnapshot(p, takes));
    e.render(out.data() + 2 * (size_t)at, kSampleRate - at, nullptr);
    return out;
}

// The biggest step between samples in the 10 ms round the change, over the biggest before it.
double stepRatio(const std::vector<float>& a, int offset) {
    const int at = kSampleRate / 3 / kBlock * kBlock + offset * kBlock;
    auto worst = [&](int from, int to) {
        float w = 0.f;
        for (int i = from; i < to; ++i) w = std::max(w, std::fabs(a[(size_t)(2 * i)] - a[(size_t)(2 * i - 2)]));
        return w;
    };
    return worst(at - 4, at + 480) / worst(at - 4800, at - 4);
}

}  // namespace

TEST_CASE("module swap: an instrument or an effect changed while it sounds leaves no click") {
    double worst = 0.0, cut = 0.0;   // ... and what a plain cut would have left
    for (int offset = 0; offset < 12; ++offset) {   // at different places in the wave
        CAPTURE(offset);
        const std::vector<float> other = heldThrough([](Project& p) { put(p.sounds[0].instrument, "nami.halyard"); }, offset);
        const std::vector<float> none = heldThrough([](Project& p) { put(p.sounds[0].instrument, ""); }, offset);
        const std::vector<float> fx = heldThrough([](Project& p) { put(p.sounds[0].fx[0], "nami.sluice"); }, offset);
        const std::vector<float>* all[3] = {&other, &none, &fx};
        for (int which = 0; which < 3; ++which) {
            CAPTURE(which);
            const double r = stepRatio(*all[which], offset);
            worst = std::max(worst, r);
            // No step much bigger than the wave's own. (The filter put in the way sweeps open as it
            // hears the note: that is its sound, and a little more.)
            CHECK(r < (which == 2 ? 2.0 : 1.5));
        }
        const int at = kSampleRate / 3 / kBlock * kBlock + offset * kBlock;
        float own = 0.f;
        for (int i = at - 4800; i < at; ++i) own = std::max(own, std::fabs(none[(size_t)(2 * i)] - none[(size_t)(2 * i - 2)]));
        cut = std::max(cut, (double)std::fabs(none[(size_t)(2 * at - 2)]) / own);
        // The note left with the old instrument: silence, once it has eased out.
        for (size_t i = other.size() - 2000; i < other.size(); ++i) CHECK(std::fabs(other[i]) < 1e-4f);
    }
    MESSAGE("biggest step at a swap against the wave's own: " << worst << "; a plain cut would leave " << cut);
}

TEST_CASE("module swap: on a silent track it changes nothing") {
    Project p = emptyProject();
    TakeStore takes;
    put(p.sounds[0].instrument, "nami.tide");
    auto notes = [&](bool swapFirst) {
        AudioEngine e(builtin());
        Project q = p;
        if (swapFirst) {
            put(q.sounds[0].instrument, "nami.beacon");
            e.setSnapshot(makeSnapshot(q, takes));
            std::vector<float> quiet(9600);
            e.render(quiet.data(), 4800, nullptr);
            q = p;
        }
        e.setSnapshot(makeSnapshot(q, takes));
        e.noteOn(0, 60, 0.8f);
        std::vector<float> out(19200);
        e.render(out.data(), 9600, nullptr);
        return out;
    };
    CHECK(notes(false) == notes(true));
}
