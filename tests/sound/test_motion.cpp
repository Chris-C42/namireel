// SPDX-License-Identifier: GPL-3.0-or-later
// Wave 11 in the SOUND room, through the real app: recording a stick gesture on a Tiller's page
// (armed by L3, begun by the stick, over after one loop), in time with a playing tape and on a
// still one, stopped early, given up, undone, kept in a patch; and Silt, whose sample is chosen,
// kept by name, and brought back as Drift's is.
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "doctest.h"
#include "engines/inst/sample_library.h"
#include "engines/inst/silt.h"
#include "engines/mod/tiller.h"
#include "engines/registry.h"
#include "engines/tide.h"
#include "harness.h"
#include "model/document.h"
#include "model/edit.h"
#include "model/project_io.h"
#include "ui/rooms/desk.h"
#include "ui/scene.h"
#include "ui/sound/kit_ui.h"
#include "ui/sound/patch.h"

using namespace nr;
using namespace nrtest;

namespace {

Room& room(Driver& d) { return d.core().desk().current(); }
PageModel& model(Driver& d) { return *room(d).model(); }
std::string pageName(Driver& d) { return model(d).pageName(d.studio(), room(d).page); }
std::string cellText(Driver& d, int hue, int row = 0) { return model(d).text(d.studio(), room(d).page, row, hue); }
const Sound& sound(Driver& d, int track = 0) { return d.doc().project().sounds[(size_t)track]; }

void goToPage(Driver& d, const char* name) {
    for (int i = 0; i < 9 && pageName(d) != name; ++i) d.tap(Btn::L1);
    for (int i = 0; i < 12 && pageName(d) != name; ++i) d.tap(Btn::R1);
    REQUIRE(pageName(d) == name);
}

// At 120, so that a bar is two seconds (a new tape is at 100).
void giveTiller(Driver& d, int slot = kSlotMod, int length = 2) {
    d.doc().commit("tempo", setTempo(d.doc().arrangement(), 120.0));
    ModuleState m;
    m.id = Tiller::moduleInfo().id;
    defaultParams(Tiller::moduleInfo(), m.params.data());
    m.params[Tiller::kLength] = float(length) / float(Tiller::kLengths - 1);
    d.doc().setModule(0, slot, m);
    d.frame();
}

std::string hintFor(Driver& d, const char* key) {
    std::vector<kit::Hint> hints;
    d.core().desk().hints(hints);
    for (const kit::Hint& h : hints)
        for (int k = 0; k < h.keyCount; ++k)
            if (h.keys[k].kind == kit::HintKey::Cap && h.keys[k].name == key) return h.caption;
    return "";
}

// The recorded height at a share of the loop, -1..1.
float heightAt(const MotionState& m, double u) {
    const int n = m.points();
    return float(m.y[(size_t)((int)(u * n) % n)]) / float(kMotionFull);
}

}  // namespace

TEST_CASE("motion: on a still tape the loop begins at the first push, runs once round, and is one undo step") {
    TempDir dir;
    Driver d(dir.path);
    d.frames(2);
    giveTiller(d);   // one bar: two seconds at 120
    d.doc().setParam(0, kSlotMod, Tiller::kStart, 0.3f);
    goToPage(d, "mod a");
    CHECK(hintFor(d, "L3") == "record motion");
    const Sound before = sound(d);
    const int steps = d.doc().undoDepth();
    d.tap(Btn::L3);
    CHECK(hintFor(d, "L3") == "leave it");
    d.frames(60);
    CHECK_FALSE(bool(sound(d).mod.motion));   // nothing until the stick moves
    // Up for half the loop, down for the rest.
    d.stick(false, 0.f, 1.f);
    d.frames(30);
    REQUIRE(bool(sound(d).mod.motion));
    CHECK(sound(d).mod.motion->live);
    CHECK(hintFor(d, "L3") == "stop");
    CHECK(d.studio().live.modValue[0] > 0.95f);   // heard as it is made
    CHECK(sound(d).mod.params[Tiller::kLength] == before.mod.params[Tiller::kLength]);   // the stick moves no cell
    CHECK(sound(d).mod.params[Tiller::kSmooth] == before.mod.params[Tiller::kSmooth]);
    d.frames(30);
    d.stick(false, 0.7f, -0.5f);
    d.frames(100);   // the hand goes on after the loop is over: no cell turns
    CHECK(sound(d).mod.params[Tiller::kLength] == before.mod.params[Tiller::kLength]);
    CHECK(sound(d).mod.params[Tiller::kSmooth] == before.mod.params[Tiller::kSmooth]);
    d.stick(false, 0.f, 0.f);
    d.frame();
    REQUIRE(bool(sound(d).mod.motion));
    const MotionState& m = *sound(d).mod.motion;
    CHECK_FALSE(m.live);
    CHECK(m.points() == 256);
    CHECK(heightAt(m, 0.05) == doctest::Approx(1.0).epsilon(0.01));
    CHECK(heightAt(m, 0.45) == doctest::Approx(1.0).epsilon(0.01));
    CHECK(heightAt(m, 0.56) == doctest::Approx(-0.5).epsilon(0.01));
    CHECK(heightAt(m, 0.95) == doctest::Approx(-0.5).epsilon(0.01));
    CHECK(sound(d).mod.params[Tiller::kStart] == 0.f);
    CHECK(d.doc().undoDepth() == steps + 1);
    CHECK(std::string(d.doc().undoLabel()) == "motion");
    CHECK(hintFor(d, "L3") == "record motion");
    d.tap(Btn::F2);
    CHECK(sameSound(sound(d), before));
    CHECK(sound(d).mod.params[Tiller::kStart] == 0.3f);
}

TEST_CASE("motion: with the tape playing it lies where the tape was, and plays there on every pass") {
    TempDir dir;
    Driver d(dir.path);
    d.frames(2);
    giveTiller(d);
    goToPage(d, "mod a");
    d.doc().setDepth(0, kSlotInstrument, Tide::kCutoff, -0.5f, kModA);
    d.tap(Btn::L3);
    d.tap(Btn::Start);
    d.frames(20);
    // Pushed while the tape is in the second beat only, begun half way through the bar before.
    auto beatNow = [&] {
        const double beat = d.studio().tapePos() / 24000.0;
        return beat - 4.0 * std::floor(beat / 4.0);
    };
    bool begun = false;
    for (int i = 0; i < 60 * 6 && !(begun && sound(d).mod.motion && !sound(d).mod.motion->live); ++i) {
        const double b = beatNow();
        const bool push = b >= 1.0 && b < 2.0;
        d.stick(false, 0.f, push ? 0.9f : 0.f);
        d.frame();
        begun = begun || push;
    }
    d.stick(false, 0.f, 0.f);
    d.frame();
    REQUIRE(bool(sound(d).mod.motion));
    const MotionState& m = *sound(d).mod.motion;
    REQUIRE_FALSE(m.live);
    CHECK(heightAt(m, 0.10) == 0.f);
    CHECK(heightAt(m, 0.375) == doctest::Approx(0.9).epsilon(0.01));
    CHECK(heightAt(m, 0.60) == 0.f);
    CHECK(heightAt(m, 0.95) == 0.f);
    // On later passes the source is up in the second beat and not in the others.
    int up = 0, down = 0;
    for (int i = 0; i < 480; ++i) {
        d.frame();
        const double b = beatNow();
        const float v = d.studio().live.modValue[0];
        if (b > 1.2 && b < 1.8) {
            CHECK(v > 0.8f);
            ++up;
        }
        if (b > 2.3 || b < 0.7) {
            CHECK(std::fabs(v) < 0.05f);
            ++down;
        }
    }
    CHECK(up > 50);
    CHECK(down > 100);
}

TEST_CASE("motion: L3 gives up an armed one and stops a running one; leaving the page keeps what there is") {
    TempDir dir;
    Driver d(dir.path);
    d.frames(2);
    giveTiller(d, kSlotModB);
    goToPage(d, "mod b");
    const int steps = d.doc().undoDepth();
    d.tap(Btn::L3);
    d.frames(10);
    d.tap(Btn::L3);
    CHECK(hintFor(d, "L3") == "record motion");
    d.stick(false, 0.f, 1.f);
    d.frames(5);
    d.stick(false, 0.f, 0.f);
    CHECK_FALSE(bool(sound(d).modB.motion));
    CHECK(d.doc().undoDepth() == steps);

    auto record = [&](float y, int frames) {
        d.frames(3);
        d.tap(Btn::L3);
        d.frames(10);
        d.stick(false, 0.f, y);
        d.frames(frames);
    };
    record(1.f, 125);
    d.stick(false, 0.f, 0.f);
    d.frame();
    REQUIRE(bool(sound(d).modB.motion));
    CHECK(heightAt(*sound(d).modB.motion, 0.9) == doctest::Approx(1.0).epsilon(0.01));
    // Half of another over it: the rest is the first one's.
    record(-1.f, 60);
    d.tap(Btn::L3);
    d.stick(false, 0.f, 0.f);
    d.frames(3);
    CHECK_FALSE(sound(d).modB.motion->live);
    CHECK(heightAt(*sound(d).modB.motion, 0.25) == doctest::Approx(-1.0).epsilon(0.01));
    CHECK(heightAt(*sound(d).modB.motion, 0.75) == doctest::Approx(1.0).epsilon(0.01));
    CHECK(hintFor(d, "L3") == "record motion");   // the click that stopped it does not arm the next
    CHECK(d.doc().undoDepth() == steps + 2);
    // Another page.
    record(0.5f, 60);
    d.stick(false, 0.f, 0.f);
    d.tap(Btn::R1);
    CHECK(pageName(d) == "patch");
    CHECK_FALSE(sound(d).modB.motion->live);
    CHECK(d.doc().undoDepth() == steps + 3);
    // L3 on another source's page still sets depths' rules, not this.
    CHECK(sound(d).mod.id.empty());
}

TEST_CASE("motion: a gesture comes back after a swap, and goes with a patch") {
    TempDir dir;
    Driver d(dir.path);
    d.frames(2);
    giveTiller(d);
    goToPage(d, "mod a");
    d.tap(Btn::L3);
    d.frames(10);
    d.stick(false, 1.f, 0.4f);
    d.frames(125);
    d.stick(false, 0.f, 0.f);
    d.frame();
    const MotionPtr made = sound(d).mod.motion;
    REQUIRE(bool(made));
    d.chord(Btn::Select, Btn::Down);
    REQUIRE(sound(d).mod.id == "nami.wake");
    CHECK_FALSE(bool(sound(d).mod.motion));
    d.chord(Btn::Select, Btn::Up);
    REQUIRE(sound(d).mod.id == "nami.tiller");
    CHECK(sameMotion(sound(d).mod.motion, made));

    const Patch p = patchFromSound(sound(d), d.core().registry(), "steered");
    Patch back;
    std::string error;
    REQUIRE(patchFromJson(patchToJson(p), &back, &error));
    Sound loaded;
    REQUIRE(applyPatch(back, d.core().registry(), &loaded));
    CHECK(sameMotion(loaded.mod.motion, made));
    CHECK(sameSound(loaded, sound(d)));
    Sound other = loaded;
    other.mod.motion = nullptr;
    CHECK_FALSE(sameSound(loaded, other));
    CHECK(soundSeed(loaded) != soundSeed(other));
    // A tape keeps it too.
    Project q;
    REQUIRE(projectFromJson(projectToJson(d.doc().project()), &q));
    CHECK(sameMotion(q.sounds[0].mod.motion, made));
}

TEST_CASE("silt: its sample is chosen from the list, kept by name, and comes back after a swap") {
    TempDir dir;
    Driver d(dir.path, true, std::string(NR_TEST_DATA_DIR) + "/../../assets");
    d.frames(2);
    goToPage(d, "engine");
    for (int i = 0; i < 12 && sound(d).instrument.id != "nami.silt"; ++i) d.chord(Btn::Select, Btn::Up);
    REQUIRE(sound(d).instrument.id == "nami.silt");
    CHECK(cellText(d, 0) == "tine");
    // Two along, and A takes it.
    d.stick(false, 1.f, 0.f);
    d.frames(2);
    d.stick(false, 0.f, 0.f);
    d.frames(3);
    d.tap(Btn::Right);
    CHECK(cellText(d, 0) == "vowel");
    CHECK(sound(d).instrument.sample != "03-vowel");
    d.frames(30);   // heard through the sound while it rests
    d.tap(Btn::A);
    CHECK(sound(d).instrument.sample == "03-vowel");
    CHECK(kitui::driftSample(sound(d).instrument) == sampleLibrary().find("03-vowel"));
    CHECK(kitui::uses(sound(d).instrument, sampleLibrary().find("03-vowel")));
    d.chord(Btn::Select, Btn::Down);
    REQUIRE(sound(d).instrument.id == "nami.arcade");
    d.chord(Btn::Select, Btn::Up);
    CHECK(sound(d).instrument.sample == "03-vowel");
    // In a patch by name, as Drift's.
    const Patch p = patchFromSound(sound(d), d.core().registry(), "x");
    REQUIRE(p.instrument.samples.size() == 1);
    CHECK(p.instrument.samples[0].name == "03-vowel");
    // And it sounds.
    d.slider(true);
    d.frames(3);
    const int64_t from = d.heardFrames();
    d.down(Btn::B);
    d.frames(40);
    CHECK(rms(d.audio(), from, d.heardFrames()) > 0.005);
    d.up(Btn::B);
    d.frames(2);
}

TEST_CASE("silt: its pictures are cheap to draw, carry no words, and use no heap") {
    registerBuiltinScenes();
    ModuleRegistry reg;
    registerBuiltinModules(reg);
    std::unique_ptr<Instrument> x(reg.makeInstrument("nami.silt"));
    REQUIRE(x);
    float params[kParamsPerModule];
    defaultParams(x->info(), params);
    params[Silt::kDensity] = params[Silt::kInterval] = params[Silt::kClock] = params[Silt::kShare] = 1.f;
    params[Silt::kScan] = 0.8f;
    LiveState live;
    live.voices = 3;
    live.level = 0.4f;
    live.v[Silt::kLiveLoaded] = 1.f;
    for (int i = 0; i < Silt::kLiveGrainCount; ++i) live.v[Silt::kLiveGrains + i] = float(i * 70) + 0.5f + (i & 1 ? 2000.f : 0.f);
    for (int i = 0; i < 128; ++i) live.scope[i] = 0.5f + 0.5f * std::sin(float(i) * 0.2f);
    for (int page : {0, 2}) {
        for (int alt = 0; alt < 2; ++alt) {
            SceneInput si;
            si.area = layout::kScene;
            si.info = &x->info();
            si.params = params;
            si.live = &live;
            si.page = page;
            si.altRow = alt == 1;
            si.touched = 1;
            StatCanvas stat;
            drawScene(stat, "nami.silt", si);
            stat.reset();
            AllocCount heap;
            drawScene(stat, "nami.silt", si);
            const long allocs = heap.count();
            std::printf("[drawcost] scene nami.silt page %d %s row: draw calls %ld\n", page, alt ? "second" : "main",
                        stat.total.leanCalls);
            CHECK(stat.total.leanCalls < 200);
            CHECK(stat.total.texts == 0);
            CHECK(allocs == 0);
        }
    }
}
