// SPDX-License-Identifier: GPL-3.0-or-later
// Rolling a page (ui/sound/randomise.h): what a roll may move, that a rolled sound is still one to
// play, and Select + R1 / L1 in the SOUND room.
#include <cmath>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "doctest.h"
#include "engines/registry.h"
#include "engines/inst/sample_library.h"
#include "harness.h"
#include "model/compare.h"
#include "model/document.h"
#include "model/fs.h"
#include "ui/rooms/desk.h"
#include "ui/sound/randomise.h"

using namespace nr;
using namespace nrtest;

namespace {

const ModuleRegistry& registry() {
    static ModuleRegistry r;
    if (r.count(ModuleKind::Synth) == 0) registerBuiltinModules(r);
    return r;
}

const ModuleKind kKinds[4] = {ModuleKind::Synth, ModuleKind::Drum, ModuleKind::Effect, ModuleKind::Mod};

struct Heard {
    double peak = 0.0, loud = 0.0;
};

// A chord (or three drums) held for a second and a half through one instrument and one effect.
Heard hear(const ModuleInfo& inst, const float* ip, const ModuleInfo* fx, const float* fp) {
    std::unique_ptr<Instrument> in(registry().makeInstrument(inst.id));
    in->prepare(kSampleRate);
    in->reset();
    for (int i = 0; i < kParamsPerModule; ++i) in->setParam(i, ip[i]);
    std::unique_ptr<Effect> e;
    if (fx) {
        e.reset(registry().makeEffect(fx->id));
        e->prepare(kSampleRate);
        e->reset();
        for (int i = 0; i < kParamsPerModule; ++i) e->setParam(i, fp[i]);
    }
    const int base = inst.kind == ModuleKind::Drum ? 36 : 48;
    const int notes[3] = {base, base + (inst.kind == ModuleKind::Drum ? 1 : 7), base + (inst.kind == ModuleKind::Drum ? 2 : 12)};
    for (int n : notes) in->noteOn(n, 0.8f);
    HostClock clock;
    Heard h;
    const int blocks = kSampleRate * 3 / 2 / kBlock;
    for (int b = 0; b < blocks; ++b) {
        float l[kBlock], r[kBlock];
        in->render(l, r, kBlock, clock);
        if (e) e->process(l, r, kBlock, clock);
        for (int i = 0; i < kBlock; ++i) {
            REQUIRE(std::isfinite(l[i]));
            h.peak = std::max(h.peak, (double)std::max(std::fabs(l[i]), std::fabs(r[i])));
            h.loud += 0.5 * ((double)l[i] * l[i] + (double)r[i] * r[i]);
        }
    }
    h.loud = std::sqrt(h.loud / double(blocks * kBlock));
    return h;
}

const Sound& sound(Driver& d) { return d.doc().project().sounds[(size_t)d.doc().project().focusTrack]; }
Room& room(Driver& d) { return d.core().desk().current(); }
std::string pageName(Driver& d) { return room(d).model()->pageName(d.studio(), room(d).page); }
void goToPage(Driver& d, const char* name) {
    for (int i = 0; i < 12 && pageName(d) != name; ++i) d.tap(Btn::R1);
    REQUIRE(pageName(d) == name);
}

}  // namespace

TEST_CASE("roll: every page of every module; what sets level, tuning, and the sample stays") {
    const std::set<std::string> kept = {"volume", "velocity", "sample", "tune", "hold", "glide", "mode", "polarity"};
    for (ModuleKind kind : kKinds) {
        for (int m = 0; m < registry().count(kind); ++m) {
            const ModuleInfo& info = *registry().at(kind, m);
            for (int page = 0; page < info.pageCount; ++page) {
                CAPTURE(std::string(info.id));
                CAPTURE(std::string(info.pages[page].name));
                float def[kParamsPerModule];
                defaultParams(info, def);
                int movable = 0, changed = 0;
                std::set<int> moved;
                for (uint32_t seed = 1; seed <= 300; ++seed) {
                    float p[kParamsPerModule], again[kParamsPerModule];
                    std::memcpy(p, def, sizeof p);
                    std::memcpy(again, def, sizeof p);
                    movable = rollPage(info, page, seed, p);
                    rollPage(info, page, seed, again);
                    CHECK(std::memcmp(p, again, sizeof p) == 0);
                    for (int i = 0; i < kParamsPerModule; ++i) {
                        if (p[i] == def[i]) continue;
                        ++changed;
                        moved.insert(i);
                        const ParamInfo* pi = paramAt(info, i);
                        REQUIRE(pi);
                        REQUIRE(i / kParamsPerPage == page);      // no other page's
                        REQUIRE_FALSE(hostCell(info, i));
                        REQUIRE(p[i] >= 0.f);
                        REQUIRE(p[i] <= 1.f);
                        // "tune" on the drum synth is a whole kit's pitch, which may move a little.
                        if (kept.count(pi->id) && kind != ModuleKind::Mod && !(kind == ModuleKind::Drum && !std::strcmp(pi->id, "tune"))) {
                            CAPTURE(std::string(pi->id));
                            CHECK(p[i] == def[i]);
                        }
                    }
                }
                CHECK((movable > 0) == (changed > 0));
                CHECK((int)moved.size() <= movable);
                if (movable > 0) CHECK((int)moved.size() >= (movable + 1) / 2);
            }
        }
    }
}

TEST_CASE("roll: a rolled sound can be heard and does not run away") {
    sampleLibrary().clear();
    REQUIRE(sampleLibrary().loadFolder(fs::join(NR_ASSET_DIR, "samples")) == 8);
    sampleLibrary().loadKits(fs::join(NR_ASSET_DIR, "samples"), true);
    const ModuleInfo& tide = *registry().find("nami.tide");
    float tideDef[kParamsPerModule];
    defaultParams(tide, tideDef);
    for (ModuleKind kind : {ModuleKind::Synth, ModuleKind::Drum, ModuleKind::Effect}) {
        for (int m = 0; m < registry().count(kind); ++m) {
            const ModuleInfo& info = *registry().at(kind, m);
            for (int page = 0; page < info.pageCount; ++page) {
                double quietest = 10.0, loudest = 0.0, peak = 0.0;
                CAPTURE(info.id);
                CAPTURE(info.pages[page].name);
                for (uint32_t seed = 1; seed <= 25; ++seed) {
                    float p[kParamsPerModule];
                    defaultParams(info, p);
                    if (rollPage(info, page, seed * 7919u, p) == 0) break;
                    const Heard h = kind == ModuleKind::Effect ? hear(tide, tideDef, &info, p) : hear(info, p, nullptr, nullptr);
                    quietest = std::min(quietest, h.loud);
                    loudest = std::max(loudest, h.loud);
                    peak = std::max(peak, h.peak);
                }
                if (loudest == 0.0) continue;
                std::printf("[roll] %-15s %-10s loud %6.1f .. %6.1f dBFS, peak %5.1f\n", info.id, info.pages[page].name,
                            20.0 * std::log10(quietest), 20.0 * std::log10(loudest), 20.0 * std::log10(peak));
                CHECK(quietest > 0.004);   // -48 dBFS: soft, never gone
                CHECK(peak < 2.0);         // 6 dB over full scale, before the mixer
            }
        }
    }
    sampleLibrary().clear();
}

TEST_CASE("roll: Select + R1 rolls the page, Select + L1 goes back roll by roll, F2 takes the run away") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    d.frames(5);
    const Sound start = sound(d);
    const int steps = d.doc().undoDepth();
    std::vector<Sound> rolls;
    for (int i = 0; i < 3; ++i) {
        d.chord(Btn::Select, Btn::R1);
        rolls.push_back(sound(d));
    }
    CHECK(pageName(d) == "engine");   // the page did not turn
    CHECK(d.studio().flash == "roll 3");
    CHECK_FALSE(equal(rolls[0], start));
    CHECK_FALSE(equal(rolls[1], rolls[0]));
    CHECK(d.doc().undoDepth() == steps + 1);   // one step for the run
    // Only this page: the amp and the effect are as they were.
    for (int i = kParamsPerPage; i < kParamsPerModule; ++i)
        CHECK(sound(d).instrument.params[(size_t)i] == start.instrument.params[(size_t)i]);
    CHECK(equal(sound(d).fx[0], start.fx[0]));

    d.chord(Btn::Select, Btn::L1);
    CHECK(equal(sound(d), rolls[1]));
    CHECK(d.studio().flash == "back to roll 2");
    d.chord(Btn::Select, Btn::L1);
    d.chord(Btn::Select, Btn::L1);
    CHECK(equal(sound(d), start));
    CHECK(d.studio().flash == "before the rolls");
    CHECK(d.doc().undoDepth() == steps);       // back at the start, nothing to undo
    d.chord(Btn::Select, Btn::L1);
    CHECK(d.studio().flash == "no roll to go back from");

    // A knob turned between rolls is kept by the way back; undo goes to before the first.
    d.chord(Btn::Select, Btn::R1);
    d.tap(Btn::Up);
    const Sound tweaked = sound(d);
    d.chord(Btn::Select, Btn::R1);
    d.chord(Btn::Select, Btn::L1);
    CHECK(equal(sound(d), tweaked));
    d.tap(Btn::F2);
    CHECK(equal(sound(d), start));
    d.chord(Btn::Select, Btn::L1);
    CHECK(equal(sound(d), start));             // the run went with the undo

    // Another page is another run.
    d.chord(Btn::Select, Btn::R1);
    goToPage(d, "amp");
    const Sound engineRolled = sound(d);
    d.chord(Btn::Select, Btn::R1);
    CHECK(sound(d).instrument.params[15] == start.instrument.params[15]);   // the volume
    d.tap(Btn::F2);
    CHECK(equal(sound(d), engineRolled));
}

TEST_CASE("roll: not in depth mode, on an empty slot, or on PATCH") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    d.frames(5);
    const Sound start = sound(d);
    d.tap(Btn::L3);
    d.chord(Btn::Select, Btn::R1);
    CHECK(equal(sound(d), start));
    d.tap(Btn::L3);
    goToPage(d, "fx 2");
    d.chord(Btn::Select, Btn::R1);
    CHECK(d.studio().flash == "nothing to roll on this page");
    goToPage(d, "patch");
    d.chord(Btn::Select, Btn::R1);
    CHECK(equal(sound(d), start));
    CHECK(pageName(d) == "patch");
}
