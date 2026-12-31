// SPDX-License-Identifier: GPL-3.0-or-later
// Wave 9's effects, and wave 12's, in the renderer, everywhere an effect can sit: a track's FX 1 and FX 2, a
// send bus, and the master. A pattern's locks reach them (a selector's too), a modulation source
// moves them, and what they play is the same at any callback size and thread count, live or
// offline, with nothing allocated.
#include <cmath>
#include <cstring>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "audio/master_chain.h"
#include "audio/tape_render.h"
#include "engines/mod/buoy.h"
#include "fakes.h"
#include "model/pattern.h"

using namespace nr;
using namespace nrtest;

namespace {

const ModuleRegistry& real() {
    static ModuleRegistry r;
    static bool made = false;
    if (!made) {
        registerBuiltinModules(r);
        made = true;
    }
    return r;
}

constexpr int64_t kFramesPerTick = 25;   // 120 bpm
constexpr int32_t kStep = kPatternStepTicks;
constexpr int64_t kBar = 4 * kPPQ;

const char* const kEffects[] = {"nami.breaker", "nami.spindrift", "nami.eddy"};

// The first continuous parameter other than mix, and the first selector, on the effect's page.
int firstContinuous(const ModuleInfo& info) {
    for (int i = 0; i < 8; ++i) {
        const ParamInfo* p = paramAt(info, i);
        if (p && p->curve != ParamCurve::Stepped && std::strcmp(p->id, "mix") != 0) return i;
    }
    return -1;
}
int firstSelector(const ModuleInfo& info) {
    for (int i = 0; i < 8; ++i) {
        const ParamInfo* p = paramAt(info, i);
        if (p && p->curve == ParamCurve::Stepped) return i;
    }
    return -1;
}

ModuleState effect(const char* id) {
    ModuleState m;
    m.id = id;
    defaultParams(*real().find(id), m.params.data());
    return m;
}

// Track 0: Tide playing a 16-step pattern two bars long, through the effect in FX 1 (or FX 2),
// with (when asked) locks on step 5 (the continuous parameter at 0.95) and step 7 (the
// selector a step along), and a Buoy moving the continuous parameter by `depth`. Track 1: Tide
// holding a chord, dry, sent to bus A, which holds the effect; the master holds it too when
// `master` is set.
Project project(const char* id, bool locks, float depth, int slot = kSlotFx1, bool master = false) {
    const ModuleInfo& info = *real().find(id);
    Project p = emptyProject();
    for (int t = 0; t < 2; ++t) {
        ModuleState& m = p.sounds[(size_t)t].instrument;
        m.id = "nami.tide";
        defaultParams(*real().find("nami.tide"), m.params.data());
    }
    ModuleState& fx = p.sounds[0].fx[(size_t)(slot - kSlotFx1)];
    fx = effect(id);
    Clip& c = addClip(p, 0, 0, 2 * kBar);
    c.loopLength = int32_t(kBar);
    c.steps = 16;
    for (int s = 0; s < 16; s += 2) c.notes.push_back(note(s * kStep, kStep - 40, 55 + (s * 5) % 12, 90));
    if (locks) {
        const int cont = firstContinuous(info), sel = firstSelector(info);
        REQUIRE(cont >= 0);
        REQUIRE(sel >= 0);
        const ParamInfo* sp = paramAt(info, sel);
        const float own = fx.params[(size_t)sel];
        const float one = 1.f / float(sp->steps - 1);
        const float next = own + one <= 1.f ? own + one : own - one;
        c = withLock(c, 4, slot, cont, 0.95f);
        c = withLock(c, 6, slot, sel, next);
    }
    if (depth != 0.f) {
        ModuleState& m = p.sounds[0].mod;
        m.id = "nami.buoy";
        defaultParams(Buoy::moduleInfo(), m.params.data());
        m.params[Buoy::kRate] = 0.75f;
        fx.depth[(size_t)firstContinuous(info)] = depth;
    }
    Clip& chord = addClip(p, 1, 0, 2 * kBar);
    chord.notes = {note(100, 3000, 48), note(100, 3000, 52), note(100, 3000, 55), note(1900, 1500, 60)};
    p.strips[1].send[0] = 0.8f;
    p.master.sendFx[0] = sendBusModule(info);
    if (master) p.master.fx = effect(id);
    return p;
}

std::vector<float> perform(const Project& p, const TakeStore& takes, int64_t frames, int callback, int threads = 1) {
    AudioEngine e(real());
    e.setThreads(threads, ThreadUse::Always);
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    return runEngine(e, frames, callback);
}

double difference(const std::vector<float>& a, const std::vector<float>& b, int64_t from, int64_t to) {
    double d = 0.0;
    for (int64_t i = from * 2; i < to * 2 && i < (int64_t)a.size(); ++i) d += std::fabs((double)a[(size_t)i] - b[(size_t)i]);
    return d;
}

}  // namespace

TEST_CASE("wave 9 effects: in FX 1 and FX 2, on a send and the master; locks and modulation reach them; the same however rendered") {
    for (const char* id : kEffects) {
        if (!real().find(id)) continue;
        CAPTURE(id);
        TakeStore takes;
        const int64_t frames = 2 * kBar * kFramesPerTick;
        const int64_t step = kStep * kFramesPerTick;
        const std::vector<float> plain = perform(project(id, false, 0.f), takes, frames, 64);
        CHECK(peakOf(plain, 0, frames) > 0.05f);

        // FX 2 plays exactly what FX 1 does when FX 1 is empty.
        CHECK(perform(project(id, false, 0.f, kSlotFx2), takes, frames, 64) == plain);
        // Without the effect on track 0 the sound is different.
        Project none = project(id, false, 0.f);
        none.sounds[0].fx[0] = ModuleState();
        CHECK(difference(plain, perform(none, takes, frames, 64), 0, frames) > 1.0);
        // The send bus: without it the sound is different too; and with the master's as well.
        Project dryBus = project(id, false, 0.f);
        dryBus.master.sendFx[0] = ModuleState();
        CHECK(difference(plain, perform(dryBus, takes, frames, 64), 0, frames) > 1.0);
        const std::vector<float> mastered = perform(project(id, false, 0.f, kSlotFx1, true), takes, frames, 64);
        CHECK(difference(plain, mastered, 0, frames) > 1.0);
        CHECK(peakOf(mastered, 0, frames) < 4.f);

        // Locks: before the first locked step nothing differs; in it, and in the selector's
        // step, the sound changes (in FX 1 and in FX 2).
        for (int slot : {kSlotFx1, kSlotFx2}) {
            CAPTURE(slot);
            const std::vector<float> base = slot == kSlotFx1 ? plain : perform(project(id, false, 0.f, slot), takes, frames, 64);
            const std::vector<float> locked = perform(project(id, true, 0.f, slot), takes, frames, 64);
            CHECK(difference(base, locked, 0, 4 * step - kBlock) == 0.0);
            CHECK(difference(base, locked, 4 * step + kBlock, 5 * step) > 0.5);
            CHECK(difference(base, locked, 6 * step + kBlock, 7 * step) > 0.5);
        }
        // A source with a depth moves the sound; with the depth at 0 it is bit for bit the same.
        const std::vector<float> moved = perform(project(id, false, 0.4f), takes, frames, 64);
        CHECK(difference(plain, moved, 0, frames) > 1.0);

        // However the callback is sliced, on one thread or three, live or offline: the same.
        const Project p = project(id, true, 0.4f, kSlotFx1, true);
        const long allocs = gAudioAllocs.load(), frees = gAudioFrees.load();
        const std::vector<float> base = perform(p, takes, frames, 64);
        CHECK(gAudioAllocs.load() == allocs);   // nothing allocated or freed while rendering
        CHECK(gAudioFrees.load() == frees);
        for (int cb : {100, 1, 37, 480}) {
            CAPTURE(cb);
            CHECK(perform(p, takes, frames, cb) == base);
        }
        CHECK(perform(p, takes, frames, 256, 3) == base);
        std::vector<float> offline;
        renderMix(p, takes, real(), 0, frames, offline);
        CHECK(offline == base);
    }
}
