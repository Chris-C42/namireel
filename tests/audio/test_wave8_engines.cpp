// SPDX-License-Identifier: GPL-3.0-or-later
// Wave 8's engines (nami.beacon, nami.arcade) in the renderer, as a tape plays them: a pattern's
// locks reach them (a selector's too), a modulation source moves them, and what they play is the
// same at any callback size and thread count, live or offline, with nothing allocated.
#include <cmath>
#include <cstring>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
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

// The first continuous parameter and the first selector on the engine's first page.
int firstContinuous(const ModuleInfo& info) {
    for (int i = 0; i < 8; ++i) {
        const ParamInfo* p = paramAt(info, i);
        if (p && p->curve != ParamCurve::Stepped && std::strcmp(p->id, "volume") != 0) return i;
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

// Track 0: the engine, a 16-step pattern two bars long with notes on every other step, and
// (when asked) locks on step 5: the continuous parameter at `lockValue`, the selector a step
// along. Track 1: the engine again, holding a chord in a plain clip.
Project project(const char* id, bool locks, float depth) {
    const ModuleInfo& info = *real().find(id);
    Project p = emptyProject();
    for (int t = 0; t < 2; ++t) {
        ModuleState& m = p.sounds[(size_t)t].instrument;
        m.id = id;
        defaultParams(info, m.params.data());
    }
    Clip& c = addClip(p, 0, 0, 2 * kBar);
    c.loopLength = int32_t(kBar);
    c.steps = 16;
    for (int s = 0; s < 16; s += 2) c.notes.push_back(note(s * kStep, kStep - 40, 55 + (s * 5) % 12, 90));
    if (locks) {
        const int cont = firstContinuous(info), sel = firstSelector(info);
        REQUIRE(cont >= 0);
        REQUIRE(sel >= 0);
        const ParamInfo* sp = paramAt(info, sel);
        const float own = p.sounds[0].instrument.params[(size_t)sel];
        const float next = own + 1.f / float(sp->steps - 1) <= 1.f ? own + 1.f / float(sp->steps - 1) : own - 1.f / float(sp->steps - 1);
        c = withLock(c, 4, kSlotInstrument, cont, 0.95f);
        c = withLock(c, 6, kSlotInstrument, sel, next);
    }
    if (depth != 0.f) {
        ModuleState& m = p.sounds[0].mod;
        m.id = "nami.buoy";
        defaultParams(Buoy::moduleInfo(), m.params.data());
        m.params[Buoy::kRate] = 0.75f;
        p.sounds[0].instrument.depth[(size_t)firstContinuous(info)] = depth;
    }
    Clip& chord = addClip(p, 1, 0, 2 * kBar);
    chord.notes = {note(100, 3000, 48), note(100, 3000, 52), note(100, 3000, 55), note(1900, 1500, 60)};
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

TEST_CASE("wave 8 engines: locks (a selector's too) and modulation reach them; the same output however it is rendered") {
    for (const char* id : {"nami.beacon", "nami.arcade"}) {
        if (!real().find(id)) continue;
        CAPTURE(id);
        TakeStore takes;
        const int64_t frames = 2 * kBar * kFramesPerTick;
        const int64_t step = kStep * kFramesPerTick;
        const std::vector<float> plain = perform(project(id, false, 0.f), takes, frames, 64);
        const std::vector<float> locked = perform(project(id, true, 0.f), takes, frames, 64);
        CHECK(peakOf(plain, 0, frames) > 0.05f);
        // Before the first locked step nothing differs; in it, and in the selector's step, the
        // sound changes.
        CHECK(difference(plain, locked, 0, 4 * step - kBlock) == 0.0);
        CHECK(difference(plain, locked, 4 * step + kBlock, 5 * step) > 1.0);
        CHECK(difference(plain, locked, 6 * step + kBlock, 7 * step) > 1.0);
        // A source with a depth moves the sound; with the depth at 0 it is bit for bit the same.
        const std::vector<float> moved = perform(project(id, false, 0.4f), takes, frames, 64);
        CHECK(difference(plain, moved, 0, frames) > 1.0);

        // However the callback is sliced, on one thread or three, live or offline: the same.
        const Project p = project(id, true, 0.4f);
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
