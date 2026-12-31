// SPDX-License-Identifier: GPL-3.0-or-later
// The two modulation slots in the SOUND room, through the real app: the MOD A and MOD B pages,
// their pick lists, pictures, and lists of what each source moves; setting depths with L3
// (source A) and R3 (source B), latched by a tap or held for a moment (sticks, D-pad, zero);
// B's depths on A's own parameters; the marks in the parameter band; what is an undo step; and
// patches that carry both sources.
#include <cmath>
#include <cstdio>
#include <memory>
#include <map>
#include <string>
#include <vector>

#include "doctest.h"
#include "engines/mod/buoy.h"
#include "engines/mod/gull.h"
#include "engines/registry.h"
#include "engines/tide.h"
#include "harness.h"
#include "model/document.h"
#include "model/fs.h"
#include "ui/rooms/desk.h"
#include "ui/scene.h"
#include "ui/sound/mod_view.h"
#include "ui/sound/patch.h"

using namespace nr;
using namespace nrtest;

namespace {

class TextCanvas : public NullCanvas {
public:
    void text(float x, float y, const char* s, Font f, float size, Color c, int align, float spacing) override {
        NullCanvas::text(x, y, s, f, size, c, align, spacing);
        seen.push_back(s ? s : "");
    }
    bool has(const std::string& s) const {
        for (const std::string& t : seen)
            if (t == s) return true;
        return false;
    }
    std::vector<std::string> seen;
};

bool frameShows(Driver& d, TextCanvas& tc, const char* text) {
    tc.seen.clear();
    d.frame();
    return tc.has(text);
}

Room& room(Driver& d) { return d.core().desk().current(); }
PageModel& model(Driver& d) { return *room(d).model(); }
std::string pageName(Driver& d) { return model(d).pageName(d.studio(), room(d).page); }
std::string cellText(Driver& d, int hue, int row = 0) { return model(d).text(d.studio(), room(d).page, row, hue); }
const char* cellName(Driver& d, int hue, int row = 0) { return model(d).cell(d.studio(), room(d).page, row, hue).name; }
const Sound& sound(Driver& d, int track = 0) { return d.doc().project().sounds[(size_t)track]; }

void goToPage(Driver& d, const char* name) {
    for (int i = 0; i < 8 && pageName(d) != name; ++i) d.tap(Btn::L1);
    for (int i = 0; i < 12 && pageName(d) != name; ++i) d.tap(Btn::R1);
    REQUIRE(pageName(d) == name);
}

// A source set straight in the document, at its defaults, in slot kSlotMod (A) or kSlotModB.
void giveSource(Driver& d, const char* id, int slot = kSlotMod, int track = 0) {
    ModuleState m;
    m.id = id;
    const ModuleInfo* info = d.core().registry().find(id);
    REQUIRE(info);
    defaultParams(*info, m.params.data());
    d.doc().setModule(track, slot, m);
    d.frame();
}

// The cells of the page as they are drawn, after the room has dressed them.
void cellsNow(Driver& d, int row, kit::CellView cells[4]) {
    d.core().desk().params().cells(d.studio(), model(d), room(d).page, row, cells);
    room(d).dressCells(d.studio(), row, cells);
}

float depthOf(Driver& d, int slot, int index, int source = kModA) {
    const ModuleState& m = moduleSlot(sound(d), slot);
    return (source == kModB ? m.depthB : m.depth)[(size_t)index];
}

// What the hint bar says for a key, or "" when it is not there.
std::string hintFor(Driver& d, const char* key) {
    std::vector<kit::Hint> hints;
    d.core().desk().hints(hints);
    for (const kit::Hint& h : hints)
        for (int k = 0; k < h.keyCount; ++k)
            if (h.keys[k].kind == kit::HintKey::Cap && h.keys[k].name == key) return h.caption;
    return "";
}

void push(Driver& d, bool right, float x, float y, int frames) {
    d.stick(right, x, y);
    d.frames(frames);
    d.stick(right, 0.f, 0.f);
    d.frame();
}

}  // namespace

// ---- the MOD pages ----

TEST_CASE("mod pages: MOD A and MOD B after FX 2 and before PATCH, each empty until a source is picked") {
    TempDir dir;
    Driver d(dir.path);
    TextCanvas tc;
    d.target = &tc;
    d.frames(2);
    goToPage(d, "mod a");
    CHECK(room(d).page == 4);
    CHECK(model(d).pageName(d.studio(), 3) == "fx 2");
    CHECK(model(d).pageName(d.studio(), 5) == "mod b");
    CHECK(model(d).pageName(d.studio(), 6) == "patch");
    for (int h = 0; h < 4; ++h) CHECK(cellName(d, h) == nullptr);
    CHECK(frameShows(d, tc, "MOD A IS EMPTY"));
    CHECK(tc.has("HOLD SELECT: PICK A SOURCE"));
    CHECK(tc.has("SOURCE A MOVES"));   // the list's place is there already

    // The pick list: empty, then the three sources; no effects.
    d.down(Btn::Select);
    d.frames(30);
    CHECK(frameShows(d, tc, "Buoy"));
    CHECK(tc.has("Gull"));
    CHECK(tc.has("Wake"));
    CHECK(tc.has("empty"));
    CHECK_FALSE(tc.has("Cove"));
    CHECK(tc.has("Nothing here. Every setting stays where it is put."));
    CHECK(tc.has("SOURCE"));   // the hint for Select + up / down

    // Select + up: Buoy, one undo step named "mod a"; on to Gull; back down to empty.
    const int depth = d.doc().undoDepth();
    d.tap(Btn::Up);
    CHECK(sound(d).mod.id == "nami.buoy");
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK(std::string(d.doc().undoLabel()) == "mod a");
    CHECK(pageName(d) == "mod a");
    d.tap(Btn::Up);
    CHECK(sound(d).mod.id == "nami.gull");
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    CHECK(sound(d).mod.id.empty());
    d.up(Btn::Select);
    d.frame();
    CHECK(d.doc().undoDepth() == depth + 4);
    d.tap(Btn::F2);
    CHECK(sound(d).mod.id == "nami.buoy");

    // MOD B the same way, on its own slot.
    d.tap(Btn::R1);
    REQUIRE(pageName(d) == "mod b");
    CHECK(frameShows(d, tc, "MOD B IS EMPTY"));
    CHECK(tc.has("SOURCE B MOVES"));
    d.chord(Btn::Select, Btn::Up);
    d.chord(Btn::Select, Btn::Up);
    CHECK(sound(d).modB.id == "nami.gull");
    CHECK(sound(d).mod.id == "nami.buoy");
    CHECK(std::string(d.doc().undoLabel()) == "mod b");
    CHECK(pageName(d) == "mod b");
    CHECK(frameShows(d, tc, "SOURCE B MOVES"));
    CHECK(tc.has("NOTHING YET"));
}

TEST_CASE("mod pages: each source's own parameters move like any other, and come back after a swap") {
    TempDir dir;
    Driver d(dir.path);
    d.frames(2);
    for (const char* page : {"mod a", "mod b"}) {
        CAPTURE(page);
        goToPage(d, page);
        const int slot = std::string(page) == "mod a" ? kSlotMod : kSlotModB;
        d.chord(Btn::Select, Btn::Up);
        REQUIRE(moduleSlot(sound(d), slot).id == "nami.buoy");
        CHECK(std::string(cellName(d, 0)) == "rate");
        CHECK(std::string(cellName(d, 3, 1)) == "smooth");
        CHECK(cellText(d, 0) == "1.00 hz");

        const int depth = d.doc().undoDepth();
        const float rate0 = moduleSlot(sound(d), slot).params[Buoy::kRate];
        push(d, false, 1.f, 0.f, 20);
        const float rate1 = moduleSlot(sound(d), slot).params[Buoy::kRate];
        CHECK(rate1 > rate0 + 0.1f);
        CHECK(d.doc().undoDepth() == depth);   // like a knob

        // Synced, the rate cell says the length it follows, and is not a control colour any more.
        d.doc().setParam(0, slot, Buoy::kSync, 6.f / 12.f);
        d.frame();
        kit::CellView cells[4];
        cellsNow(d, 0, cells);
        CHECK(cells[0].value == "1/4");
        CHECK(cells[0].neutral);

        // Swapped away to Gull and back: Buoy as it was left.
        d.chord(Btn::Select, Btn::Up);
        REQUIRE(moduleSlot(sound(d), slot).id == "nami.gull");
        d.chord(Btn::Select, Btn::Down);
        REQUIRE(moduleSlot(sound(d), slot).id == "nami.buoy");
        CHECK(moduleSlot(sound(d), slot).params[Buoy::kRate] == rate1);
    }
}

TEST_CASE("mod pages: the list of what each source moves, with slots and depths, and the engine runs both") {
    TempDir dir;
    Driver d(dir.path);
    TextCanvas tc;
    d.target = &tc;
    d.frames(2);
    giveSource(d, "nami.buoy", kSlotMod);
    giveSource(d, "nami.gull", kSlotModB);
    // Both run in the engine and reach the UI.
    float lo[2] = {9.f, 9.f}, hi[2] = {-9.f, -9.f};
    for (int i = 0; i < 90; ++i) {
        d.frame();
        lo[0] = std::min(lo[0], d.studio().live.modValue[0]);
        hi[0] = std::max(hi[0], d.studio().live.modValue[0]);
        lo[1] = std::min(lo[1], d.studio().live.modValueB[0]);
        hi[1] = std::max(hi[1], d.studio().live.modValueB[0]);
    }
    CHECK(hi[0] - lo[0] > 1.f);    // a 1 Hz sine, over a second and a half
    CHECK(hi[1] - lo[1] > 0.5f);   // four random steps a second
    CHECK(d.studio().live.modB[0].v[0] >= -1.f);

    goToPage(d, "mod a");
    CHECK(frameShows(d, tc, "SOURCE A MOVES"));
    CHECK(tc.has("NOTHING YET"));
    CHECK(tc.has("TAP L3 AND PUSH A STICK"));
    d.doc().setDepth(0, kSlotInstrument, Tide::kCutoff, 0.4f, kModA);
    d.doc().setDepth(0, kSlotFx1, 0, -0.25f, kModA);
    d.doc().setDepth(0, kSlotInstrument, Tide::kSweep, 0.6f, kModB);   // B's: not on A's list
    CHECK(frameShows(d, tc, "CUTOFF"));
    CHECK(tc.has("+40 %"));
    CHECK(tc.has("INSTRUMENT  TIDE"));
    CHECK(tc.has("FX 1  COVE"));
    CHECK(tc.has("-25 %"));
    CHECK_FALSE(tc.has("SWEEP"));
    CHECK_FALSE(tc.has("NOTHING YET"));

    // B's list: its own targets, and A's parameters it moves, as "source a".
    d.doc().setDepth(0, kSlotMod, Buoy::kRate, -0.3f, kModB);
    d.tap(Btn::R1);
    REQUIRE(pageName(d) == "mod b");
    CHECK(frameShows(d, tc, "SOURCE B MOVES"));
    CHECK(tc.has("SWEEP"));
    CHECK(tc.has("+60 %"));
    CHECK(tc.has("SOURCE A  BUOY"));
    CHECK(tc.has("RATE"));
    CHECK(tc.has("-30 %"));
    CHECK_FALSE(tc.has("CUTOFF"));

    // Longer than fits: how many more.
    for (int i = 0; i < 12; ++i) d.doc().setDepth(0, kSlotInstrument, i, 0.05f * float(i + 1), kModB);
    CHECK(frameShows(d, tc, "SOURCE B MOVES"));
    CHECK(tc.has("AND 5 MORE"));   // 13 targets, 8 shown
}

// ---- setting depths ----

TEST_CASE("depth: a tap of L3 latches source A, a tap of R3 switches to B, another tap of R3 leaves") {
    TempDir dir;
    Driver d(dir.path);
    TextCanvas tc;
    d.target = &tc;
    d.frames(2);
    giveSource(d, "nami.buoy", kSlotMod);
    giveSource(d, "nami.gull", kSlotModB);
    REQUIRE(pageName(d) == "engine");
    const Sound before = sound(d);
    const int undo = d.doc().undoDepth();
    // The hint bar says what each click is for.
    CHECK(hintFor(d, "L3") == "depth a");
    CHECK(hintFor(d, "R3") == "depth b");

    d.tap(Btn::L3);
    CHECK(cellText(d, 1) == "0 %");
    CHECK(frameShows(d, tc, "DEPTH A"));
    CHECK(tc.has("TAP L3: DONE"));
    CHECK(tc.has("R3: DEPTH B"));
    CHECK(tc.has("BUOY"));
    CHECK(hintFor(d, "L3") == "tap: done");
    CHECK(hintFor(d, "R3") == "depth b");
    // Both sticks set A's depths (the left once the tap's thumb has left it).
    d.frames(20);
    d.stick(false, 0.f, 1.f);   // green: cutoff
    d.stick(true, 1.f, 0.f);    // white: resonance
    d.frames(18);               // a full push crosses -1..1 in 1.2 s: 0.3 s is +50 %
    d.stick(false, 0.f, 0.f);
    d.stick(true, 0.f, 0.f);
    d.frame();
    CHECK(depthOf(d, kSlotInstrument, Tide::kCutoff) == doctest::Approx(0.5f).epsilon(0.06));
    CHECK(depthOf(d, kSlotInstrument, Tide::kResonance) == doctest::Approx(0.5f).epsilon(0.06));
    for (float v : sound(d).instrument.depthB) CHECK(v == 0.f);

    // R3 switches to B: the same cells now show B's depths.
    d.tap(Btn::R3);
    CHECK(cellText(d, 1) == "0 %");
    CHECK(frameShows(d, tc, "DEPTH B"));
    CHECK(tc.has("TAP R3: DONE"));
    CHECK(tc.has("L3: DEPTH A"));
    CHECK(tc.has("GULL"));
    CHECK(hintFor(d, "R3") == "tap: done");
    CHECK(hintFor(d, "L3") == "depth a");
    d.frames(20);
    push(d, false, 0.f, -1.f, 9);
    CHECK(depthOf(d, kSlotInstrument, Tide::kCutoff, kModB) == doctest::Approx(-0.25f).epsilon(0.08));
    CHECK(depthOf(d, kSlotInstrument, Tide::kCutoff) == doctest::Approx(0.5f).epsilon(0.06));   // A's stays
    CHECK(cellText(d, 1).find("-") == 0);

    // R3 again leaves: values, and no banner.
    d.tap(Btn::R3);
    CHECK(cellText(d, 1).find("hz") != std::string::npos);
    CHECK_FALSE(frameShows(d, tc, "TAP R3: DONE"));
    CHECK(hintFor(d, "R3") == "depth b");
    // Only depths changed, and no undo step was added.
    CHECK(sound(d).instrument.params == before.instrument.params);
    CHECK(d.doc().undoDepth() == undo);

    // A latch belongs to its page.
    d.tap(Btn::L3);
    REQUIRE(cellText(d, 1).find(" %") != std::string::npos);
    d.tap(Btn::R1);
    REQUIRE(pageName(d) == "amp");
    CHECK(cellText(d, 0).find("ms") != std::string::npos);
    d.tap(Btn::L1);
    CHECK(cellText(d, 1).find("hz") != std::string::npos);
}

TEST_CASE("depth: holding a click is a moment of depth mode for its source, with the other stick") {
    TempDir dir;
    Driver d(dir.path);
    TextCanvas tc;
    d.target = &tc;
    d.frames(2);
    giveSource(d, "nami.buoy", kSlotMod);
    giveSource(d, "nami.wake", kSlotModB);
    const Sound before = sound(d);

    // L3 held: the right stick sets A's white and orange; the left stick, under the thumb, nothing.
    d.down(Btn::L3);
    d.frame();
    CHECK(cellText(d, 3) == "0 %");
    CHECK(frameShows(d, tc, "DEPTH A"));
    CHECK(tc.has("LET GO: DONE"));
    CHECK(hintFor(d, "L3") == "let go: done");
    d.stick(true, 0.f, 1.f);    // orange: sweep
    d.stick(false, 1.f, 1.f);   // the left stick under L3: nothing
    d.frames(18);
    d.stick(true, 0.f, 0.f);
    d.stick(false, 0.f, 0.f);
    d.frame();
    d.up(Btn::L3);
    d.frame();
    CHECK(depthOf(d, kSlotInstrument, Tide::kSweep) == doctest::Approx(0.5f).epsilon(0.06));
    CHECK(depthOf(d, kSlotInstrument, Tide::kShape) == 0.f);
    CHECK(depthOf(d, kSlotInstrument, Tide::kCutoff) == 0.f);
    CHECK(cellText(d, 1).find("hz") != std::string::npos);   // values again: a hold does not latch
    CHECK(sound(d).instrument.params == before.instrument.params);
    d.frames(20);   // the left stick rests a moment after L3 is let go

    // R3 held: the left stick sets B's blue and green.
    d.down(Btn::R3);
    d.frame();
    CHECK(frameShows(d, tc, "DEPTH B"));
    d.stick(false, -1.f, 0.f);   // blue: shape
    d.stick(true, 1.f, 0.f);     // the right stick under R3: nothing
    d.frames(9);
    d.stick(false, 0.f, 0.f);
    d.stick(true, 0.f, 0.f);
    d.frame();
    d.up(Btn::R3);
    d.frame();
    CHECK(depthOf(d, kSlotInstrument, Tide::kShape, kModB) == doctest::Approx(-0.25f).epsilon(0.08));
    CHECK(depthOf(d, kSlotInstrument, Tide::kResonance, kModB) == 0.f);
    CHECK(depthOf(d, kSlotInstrument, Tide::kShape) == 0.f);
    CHECK(sound(d).instrument.params == before.instrument.params);

    // Just after a click is let go its stick still leaves the values alone, for a moment.
    d.down(Btn::R3);
    d.frame();
    d.stick(true, 1.f, 0.f);
    d.frames(25);
    d.up(Btn::R3);
    d.frames(6);   // 0.1 s
    CHECK(sound(d).instrument.params[Tide::kResonance] == before.instrument.params[Tide::kResonance]);
    d.frames(30);
    CHECK(sound(d).instrument.params[Tide::kResonance] > before.instrument.params[Tide::kResonance]);
    d.stick(true, 0.f, 0.f);
    d.frame();

    // A long hold is not a tap, and neither is a hold that set a depth: nothing is latched.
    d.frames(20);
    d.down(Btn::R3);
    d.frames(30);
    d.up(Btn::R3);
    d.frame();
    CHECK(hintFor(d, "R3") == "depth b");
    d.down(Btn::L3);
    d.frame();
    d.tap(Btn::Left);   // the last-touched (white, resonance) one step down
    d.up(Btn::L3);
    d.frame();
    CHECK(depthOf(d, kSlotInstrument, Tide::kResonance) == doctest::Approx(-0.01f));
    CHECK(hintFor(d, "L3") == "depth a");
}

TEST_CASE("depth: the D-pad steps the last-touched depth and Select + colour zeroes it, for each source") {
    TempDir dir;
    Driver d(dir.path);
    d.frames(2);
    giveSource(d, "nami.buoy", kSlotMod);
    giveSource(d, "nami.gull", kSlotModB);
    const Sound before = sound(d);
    d.tap(Btn::L3);   // A
    d.tap(Btn::Right);   // blue (shape) is the last-touched until something else is
    d.tap(Btn::Right);
    d.tap(Btn::Up);
    CHECK(depthOf(d, kSlotInstrument, Tide::kShape) == doctest::Approx(0.12f));
    CHECK(cellText(d, 0) == "+12 %");
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    d.tap(Btn::Left);
    CHECK(depthOf(d, kSlotInstrument, Tide::kShape) == doctest::Approx(-0.09f));
    CHECK(cellText(d, 0) == "-9 %");
    d.chord(Btn::Select, Btn::Y);
    CHECK(depthOf(d, kSlotInstrument, Tide::kShape) == 0.f);
    CHECK(cellText(d, 0) == "0 %");

    d.tap(Btn::R3);   // B
    d.tap(Btn::Left);
    d.tap(Btn::Down);
    CHECK(depthOf(d, kSlotInstrument, Tide::kShape, kModB) == doctest::Approx(-0.11f));
    CHECK(depthOf(d, kSlotInstrument, Tide::kShape) == 0.f);
    // Holding a colour and pressing the D-pad is fine adjust for that colour's depth.
    d.down(Btn::A);
    d.tap(Btn::Up);
    d.up(Btn::A);
    d.frame();
    CHECK(depthOf(d, kSlotInstrument, Tide::kSweep, kModB) == doctest::Approx(0.1f));
    d.chord(Btn::Select, Btn::A);
    CHECK(depthOf(d, kSlotInstrument, Tide::kSweep, kModB) == 0.f);
    CHECK(depthOf(d, kSlotInstrument, Tide::kShape, kModB) == doctest::Approx(-0.11f));   // only orange's
    d.tap(Btn::R3);
    CHECK(sound(d).instrument.params == before.instrument.params);
}

TEST_CASE("depth: on MOD A, R3 sets how far B moves A; L3 there and both clicks on MOD B set nothing") {
    TempDir dir;
    Driver d(dir.path);
    TextCanvas tc;
    d.target = &tc;
    d.frames(2);
    giveSource(d, "nami.buoy", kSlotMod);
    giveSource(d, "nami.wake", kSlotModB);
    goToPage(d, "mod a");
    CHECK(hintFor(d, "R3") == "depth b");
    CHECK(hintFor(d, "L3") == "");   // A cannot move itself

    d.tap(Btn::L3);
    CHECK(cellText(d, 0) == "1.00 hz");
    CHECK(d.studio().flash.find("cannot move itself") != std::string::npos);

    d.tap(Btn::R3);
    CHECK(cellText(d, 0) == "0 %");
    CHECK(frameShows(d, tc, "DEPTH B"));
    CHECK(tc.has("MOVING A"));
    CHECK(tc.has("WAKE"));
    d.tap(Btn::Right);   // blue: rate
    d.tap(Btn::Up);
    CHECK(sound(d).mod.depthB[Buoy::kRate] == doctest::Approx(0.11f));
    CHECK(sound(d).mod.depth[Buoy::kRate] == 0.f);
    d.tap(Btn::R2);   // the second row: sync and the other selectors have none
    CHECK(cellText(d, 0, 1) == "fixed");
    CHECK(cellText(d, 3, 1) == "0 %");   // smooth
    d.tap(Btn::R2);
    d.tap(Btn::R3);
    CHECK(cellText(d, 0) == "1.00 hz");
    // The rate cell wears B's sweep, as B's alone.
    kit::CellView cells[4];
    cellsNow(d, 0, cells);
    CHECK(cells[0].sweep);
    CHECK(cells[0].sweepB);
    CHECK_FALSE(cells[0].sweepA);

    d.tap(Btn::R1);
    REQUIRE(pageName(d) == "mod b");
    CHECK(hintFor(d, "L3") == "");
    CHECK(hintFor(d, "R3") == "");
    d.tap(Btn::R3);
    CHECK(cellText(d, 0).find("%") == std::string::npos);
    CHECK(d.studio().flash == "nothing moves source b");
    d.tap(Btn::L3);
    CHECK(cellText(d, 0).find("%") == std::string::npos);
    for (float v : sound(d).modB.depth) CHECK(v == 0.f);
    for (float v : sound(d).modB.depthB) CHECK(v == 0.f);

    goToPage(d, "patch");
    d.tap(Btn::R3);
    d.tap(Btn::L3);
    CHECK(sound(d).instrument.depth == sound(d).instrument.depthB);   // both still all 0
}

TEST_CASE("depth: selectors have none") {
    TempDir dir;
    Driver d(dir.path);
    d.frames(2);
    giveSource(d, "nami.buoy", kSlotMod);
    goToPage(d, "amp");
    d.tap(Btn::R2);   // the second row: mode (a selector), glide, velocity, volume
    REQUIRE(std::string(cellName(d, 0, 1)) == "mode");
    d.tap(Btn::L3);
    CHECK(cellText(d, 0, 1) == "fixed");
    kit::CellView cells[4];
    cellsNow(d, 1, cells);
    CHECK(cells[0].neutral);
    CHECK_FALSE(cells[1].neutral);
    d.frames(20);
    push(d, false, 1.f, 0.f, 20);
    d.tap(Btn::Right);   // blue is the last-touched: the selector
    d.chord(Btn::Select, Btn::Y);
    d.tap(Btn::L3);
    for (float v : sound(d).instrument.depth) CHECK(v == 0.f);
    CHECK(sound(d).instrument.params[kAmpMode] == 0.f);   // and its value did not move either
}

// ---- the marks ----

TEST_CASE("marks: a parameter both sources move wears both sweeps and what they reach together") {
    TempDir dir;
    Driver d(dir.path);
    d.frames(2);
    d.doc().setDepth(0, kSlotInstrument, Tide::kCutoff, 0.2f, kModA);
    d.doc().setDepth(0, kSlotInstrument, Tide::kCutoff, -0.15f, kModB);
    d.doc().setDepth(0, kSlotInstrument, Tide::kSweep, 0.3f, kModB);
    d.frame();
    kit::CellView cells[4];
    cellsNow(d, 0, cells);
    CHECK_FALSE(cells[1].sweep);   // depths with no source move nothing

    // A alone: the band as it always was, no strips.
    giveSource(d, "nami.buoy", kSlotMod);
    d.frames(10);
    cellsNow(d, 0, cells);
    const float base = sound(d).instrument.params[Tide::kCutoff];
    CHECK(cells[1].sweep);
    CHECK_FALSE(cells[1].sweepA);
    CHECK_FALSE(cells[1].sweepB);
    CHECK(cells[1].sweepLo == doctest::Approx(std::max(0.f, base - 0.2f)));
    CHECK(cells[1].sweepHi == doctest::Approx(std::min(1.f, base + 0.2f)));
    CHECK_FALSE(cells[3].sweep);   // sweep: only B moves it, and B is empty

    // Both: the strips, and the band is the sum of the two.
    giveSource(d, "nami.gull", kSlotModB);
    d.frames(30);
    cellsNow(d, 0, cells);
    CHECK(cells[1].sweep);
    CHECK(cells[1].sweepA);
    CHECK(cells[1].sweepB);
    CHECK(cells[1].aLo == doctest::Approx(std::max(0.f, base - 0.2f)));
    CHECK(cells[1].aHi == doctest::Approx(std::min(1.f, base + 0.2f)));
    CHECK(cells[1].bLo == doctest::Approx(std::max(0.f, base - 0.15f)));
    CHECK(cells[1].bHi == doctest::Approx(std::min(1.f, base + 0.15f)));
    CHECK(cells[1].sweepLo == doctest::Approx(std::max(0.f, base - 0.35f)));
    CHECK(cells[1].sweepHi == doctest::Approx(std::min(1.f, base + 0.35f)));
    const float a = d.studio().live.modValue[0], b = d.studio().live.modValueB[0];
    CHECK(cells[1].sweepNow == doctest::Approx(modulatedValue2(base, 0.2f, a, -0.15f, b)));
    CHECK(cells[3].sweep);
    CHECK_FALSE(cells[3].sweepA);
    CHECK(cells[3].sweepB);
    CHECK(cells[1].sweepFocus == 0);
    // Setting B's depths: B's strip is the one in focus.
    d.tap(Btn::R3);
    cellsNow(d, 0, cells);
    CHECK(cells[1].sweepFocus == 2);
    d.tap(Btn::L3);
    cellsNow(d, 0, cells);
    CHECK(cells[1].sweepFocus == 1);
    d.tap(Btn::L3);

    // B switched off: A's band alone again.
    ModuleState off = sound(d).modB;
    off.on = false;
    d.doc().setModule(0, kSlotModB, off);
    d.frame();
    cellsNow(d, 0, cells);
    CHECK(cells[1].sweep);
    CHECK_FALSE(cells[1].sweepB);
    CHECK_FALSE(cells[3].sweep);
}

TEST_CASE("marks: scenes are given the values after both sources") {
    TempDir dir;
    Driver d(dir.path);
    d.frames(2);
    giveSource(d, "nami.buoy", kSlotMod);
    giveSource(d, "nami.gull", kSlotModB);
    d.doc().setDepth(0, kSlotInstrument, Tide::kCutoff, 0.5f, kModA);
    d.doc().setDepth(0, kSlotInstrument, Tide::kCutoff, 0.25f, kModB);
    d.doc().setDepth(0, kSlotInstrument, Tide::kResonance, -0.4f, kModB);
    d.frames(20);
    const soundui::ModNow a = soundui::modNow(d.studio(), 0, kModA), b = soundui::modNow(d.studio(), 0, kModB);
    REQUIRE(a.active());
    REQUIRE(b.active());
    float out[kParamsPerModule];
    const ModuleState& inst = sound(d).instrument;
    soundui::modulatedParams(inst, &Tide::moduleInfo(), a, b, out);
    CHECK(out[Tide::kCutoff] == modulatedValue2(inst.params[Tide::kCutoff], 0.5f, a.value, 0.25f, b.value));
    CHECK(out[Tide::kResonance] == modulatedValue(inst.params[Tide::kResonance], -0.4f, b.value));
    CHECK(out[Tide::kShape] == inst.params[Tide::kShape]);
    // The amp page's mode, a selector, is never moved even with depths set by hand.
    ModuleState odd = inst;
    odd.depth[kAmpMode] = 1.f;
    odd.depthB[kAmpMode] = 1.f;
    soundui::modulatedParams(odd, &Tide::moduleInfo(), a, b, out);
    CHECK(out[kAmpMode] == odd.params[kAmpMode]);
}

// ---- undo ----

TEST_CASE("undo: choosing a source is one step; its parameters and the depths of either are none") {
    TempDir dir;
    Driver d(dir.path);
    d.frames(2);
    const int start = d.doc().undoDepth();
    d.tap(Btn::L3);
    d.tap(Btn::Right);
    d.tap(Btn::R3);
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.tap(Btn::R3);
    REQUIRE(depthOf(d, kSlotInstrument, Tide::kShape) == doctest::Approx(0.01f));
    REQUIRE(depthOf(d, kSlotInstrument, Tide::kShape, kModB) == doctest::Approx(0.02f));
    CHECK(d.doc().undoDepth() == start);
    goToPage(d, "mod b");
    d.chord(Btn::Select, Btn::Up);
    CHECK(d.doc().undoDepth() == start + 1);
    push(d, false, 1.f, 0.f, 10);
    CHECK(d.doc().undoDepth() == start + 1);
    d.tap(Btn::F2);
    CHECK(sound(d).modB.id.empty());
    CHECK(depthOf(d, kSlotInstrument, Tide::kShape, kModB) == doctest::Approx(0.02f));   // set before the step
    CHECK(pageName(d) == "mod b");
    d.chord(Btn::Select, Btn::F2);
    CHECK(sound(d).modB.id == "nami.buoy");
}

// ---- patches ----

namespace {
const ModuleRegistry& builtins() {
    static ModuleRegistry r;
    static bool done = false;
    if (!done) {
        registerBuiltinModules(r);
        done = true;
    }
    return r;
}
}  // namespace

TEST_CASE("patches: both sources, their settings, and every depth go round a patch by id") {
    const ModuleRegistry& reg = builtins();
    Sound snd;
    snd.instrument.id = "nami.tide";
    defaultParams(Tide::moduleInfo(), snd.instrument.params.data());
    snd.instrument.depth[Tide::kCutoff] = 0.35f;
    snd.instrument.depth[kAmpVolume] = -0.2f;
    snd.instrument.depth[kAmpMode] = 0.9f;    // a selector: not written, not read
    snd.instrument.depthB[Tide::kCutoff] = -0.5f;
    snd.instrument.depthB[kAmpMode] = 0.4f;   // the same for B
    snd.fx[0].id = "nami.swell";
    defaultParams(*reg.find("nami.swell"), snd.fx[0].params.data());
    snd.fx[0].depth[1] = 1.f;
    snd.fx[0].depthB[2] = 0.75f;
    snd.mod.id = "nami.gull";
    defaultParams(Gull::moduleInfo(), snd.mod.params.data());
    snd.mod.params[Gull::kGlide] = 0.3f;
    snd.mod.depthB[Gull::kRate] = 0.6f;       // B moves A's rate
    snd.modB.id = "nami.buoy";
    defaultParams(Buoy::moduleInfo(), snd.modB.params.data());
    snd.modB.params[Buoy::kSmooth] = 0.8f;
    snd.modB.on = false;

    const Patch p = patchFromSound(snd, reg, "two minds");
    CHECK(p.mod.id == "nami.gull");
    CHECK(p.modB.id == "nami.buoy");
    REQUIRE(p.instrument.depthB.size() == 1);
    const std::string text = patchToJson(p);
    CHECK(text.find("\"modB\": ") != std::string::npos);
    CHECK(text.find("\"depthB\": {\"cutoff\": -0.5}") != std::string::npos);
    CHECK(text.find("\"depthB\": {\"rate\": 0.6}") != std::string::npos);
    CHECK(text.find("\"mode\": 0.4") == std::string::npos);
    Patch back;
    REQUIRE(patchFromJson(text, &back));
    Sound into;
    REQUIRE(applyPatch(back, reg, &into));
    Sound want = snd;
    want.instrument.depth[kAmpMode] = 0.f;
    want.instrument.depthB[kAmpMode] = 0.f;
    want.name = "two minds";
    CHECK(sameSound(into, want));
    CHECK(into.modB.params[Buoy::kSmooth] == 0.8f);
    CHECK_FALSE(into.modB.on);
    CHECK(into.mod.depthB[Gull::kRate] == 0.6f);
    CHECK(into.fx[0].depthB[2] == 0.75f);
    CHECK(missingModule(back, reg).empty());
    // A patch whose second source this build lacks is not loaded, as for any module.
    back.modB.id = "nami.future";
    CHECK(missingModule(back, reg) == "nami.future");
    CHECK_FALSE(applyPatch(back, reg, &into));
    // A different second source makes a different sound, and a different name.
    Sound other = want;
    other.modB.id = "nami.wake";
    CHECK_FALSE(sameSound(other, want));
    CHECK(soundSeed(other) != soundSeed(want));
}

TEST_CASE("patches: a patch with one source loads it as A and empties B; its seed is as it was") {
    const ModuleRegistry& reg = builtins();
    // As wave 4 wrote them: "mod" and "depth" only.
    const std::string old =
        "{\"format\": 1, \"name\": \"single\", \"octave\": 0,\n"
        " \"instrument\": {\"id\": \"nami.tide\", \"params\": {\"cutoff\": 0.4}, \"depth\": {\"cutoff\": 0.3}},\n"
        " \"fx\": [{\"id\": \"\"}, {\"id\": \"\"}],\n"
        " \"mod\": {\"id\": \"nami.buoy\", \"params\": {\"rate\": 0.25}}}\n";
    Patch p;
    REQUIRE(patchFromJson(old, &p));
    CHECK(p.modB.id.empty());
    Sound snd;
    snd.modB.id = "nami.gull";                 // whatever the track had goes, as A's always did
    snd.instrument.depthB[Tide::kSweep] = 0.5f;
    REQUIRE(applyPatch(p, reg, &snd));
    CHECK(snd.mod.id == "nami.buoy");
    CHECK(snd.mod.params[Buoy::kRate] == 0.25f);
    CHECK(snd.instrument.depth[Tide::kCutoff] == 0.3f);
    CHECK(snd.modB.id.empty());
    for (const ModuleState* m : {&snd.instrument, &snd.fx[0], &snd.fx[1], &snd.mod, &snd.modB})
        for (float v : m->depthB) CHECK(v == 0.f);
    // Written again, nothing about B: a wave 4 build reads it exactly.
    const std::string again = patchToJson(patchFromSound(snd, reg, "single"));
    CHECK(again.find("modB") == std::string::npos);
    CHECK(again.find("depthB") == std::string::npos);
}

TEST_CASE("patches: the shipped ones of wave 4 carry no modulation and load as they always did") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    PatchLibrary lib;
    lib.scan(fs::join(NR_ASSET_DIR, "patches"), "", &d.core().registry());
    // Wave 4's 28 are the ones for the first four instruments; wave 8's engines brought their
    // own, which may use modulation (below), and so did wave 9's effects, on any instrument, and
    // wave 11's patches. The list of pinned takes says which were there before those.
    static const std::map<std::string, uint64_t> kPinned = {
#include "starter_patch_hashes.inc"
    };
    auto old = [](const PatchEntry& e) {
        if (kPinned.count(e.patch.name) == 0) return false;
        const std::string& id = e.patch.instrument.id;
        for (const PatchSlot& fx : e.patch.fx)
            if (fx.id == "nami.breaker" || fx.id == "nami.spindrift") return false;
        return id == "nami.tide" || id == "nami.halyard" || id == "nami.drift" || id == "nami.shingle";
    };
    int olds = 0;
    for (int i = 0; i < lib.count(); ++i) olds += old(lib.at(i)) ? 1 : 0;
    REQUIRE(olds == 28);
    for (int i = 0; i < lib.count(); ++i) {
        const PatchEntry& e = lib.at(i);
        if (!old(e)) continue;
        CAPTURE(e.patch.name);
        std::string text;
        REQUIRE(fs::readFile(e.path, &text));
        CHECK(text.find("\"mod\"") == std::string::npos);
        CHECK(text.find("\"modB\"") == std::string::npos);
        CHECK(text.find("\"depth\": {") == std::string::npos);   // (Swell has a parameter called depth)
        CHECK(text.find("\"depthB\"") == std::string::npos);
        // A sound with modulation takes the patch whole: no sources, no depths afterwards.
        Sound snd;
        snd.mod.id = "nami.buoy";
        snd.modB.id = "nami.gull";
        snd.instrument.depth[3] = 0.5f;
        snd.instrument.depthB[3] = 0.5f;
        REQUIRE(applyPatch(e.patch, d.core().registry(), &snd));
        CHECK(snd.mod.id.empty());
        CHECK(snd.modB.id.empty());
        for (const ModuleState* m : {&snd.instrument, &snd.fx[0], &snd.fx[1]}) {
            for (float v : m->depth) CHECK(v == 0.f);
            for (float v : m->depthB) CHECK(v == 0.f);
        }
        // Written again from the sound it makes, it is the same patch as before modulation.
        Patch again = patchFromSound(snd, d.core().registry(), e.patch.name);
        again.tags = e.patch.tags;
        CHECK(patchToJson(again).find("\"depth\": {") == std::string::npos);
        CHECK(patchToJson(again).find("\"mod\"") == std::string::npos);
        CHECK(patchToJson(again).find("modB") == std::string::npos);
    }
}

TEST_CASE("patches: a shipped patch with a source loads it, with its depths") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    PatchLibrary lib;
    lib.scan(fs::join(NR_ASSET_DIR, "patches"), "", &d.core().registry());
    int withSource = 0;
    for (int i = 0; i < lib.count(); ++i) {
        const Patch& p = lib.at(i).patch;
        if (p.mod.id.empty()) continue;
        CAPTURE(p.name);
        ++withSource;
        Sound snd;
        REQUIRE(applyPatch(p, d.core().registry(), &snd));
        CHECK(snd.mod.id == p.mod.id);
        CHECK(snd.modB.id == p.modB.id);
        const ModuleInfo* info = d.core().registry().find(p.instrument.id.c_str());
        REQUIRE(info);
        int moved = 0;
        for (const PatchValue& v : p.instrument.depth) {
            for (int k = 0; k < kParamsPerModule; ++k) {
                const ParamInfo* pi = paramAt(*info, k);
                if (pi && v.id == pi->id) {
                    CHECK(snd.instrument.depth[(size_t)k] == doctest::Approx(v.value));
                    ++moved;
                }
            }
        }
        CHECK(moved == (int)p.instrument.depth.size());
        CHECK(moved > 0);   // a source that moves nothing would be a mistake
    }
    CHECK(withSource >= 1);
}

TEST_CASE("patches: X keeps a sound with both sources; loading it puts them back") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    d.frames(2);
    giveSource(d, "nami.buoy", kSlotMod);
    giveSource(d, "nami.wake", kSlotModB);
    d.doc().setParam(0, kSlotMod, Buoy::kShape, 0.5f);
    d.doc().setDepth(0, kSlotInstrument, Tide::kCutoff, 0.4f, kModA);
    d.doc().setDepth(0, kSlotInstrument, Tide::kResonance, -0.2f, kModB);
    d.doc().setDepth(0, kSlotMod, Buoy::kRate, 0.5f, kModB);
    d.frame();
    goToPage(d, "patch");
    d.tap(Btn::X);
    const std::string name = sound(d).name;
    REQUIRE_FALSE(name.empty());
    std::vector<std::string> files;
    fs::listDir(fs::join(dir.path, "patches"), &files);
    REQUIRE(files.size() == 1);
    std::string text;
    REQUIRE(fs::readFile(fs::join(fs::join(dir.path, "patches"), files[0]), &text));
    CHECK(text.find("nami.wake") != std::string::npos);
    CHECK(text.find("\"depth\": {\"cutoff\": 0.4}") != std::string::npos);
    CHECK(text.find("\"depthB\": {\"resonance\": -0.2}") != std::string::npos);
    CHECK(text.find("\"depthB\": {\"rate\": 0.5}") != std::string::npos);

    // Track 2 has none of it; loading the patch there brings it all, as one undo step.
    const Sound kept = sound(d);
    d.chord(Btn::Menu, Btn::R1);
    REQUIRE(d.doc().project().focusTrack == 1);
    REQUIRE(sound(d, 1).modB.id.empty());
    d.frame();
    for (int i = 0; i < 40 && cellText(d, 0) != name; ++i) d.tap(Btn::Down);
    REQUIRE(cellText(d, 0) == name);
    const int depth = d.doc().undoDepth();
    d.tap(Btn::A);
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK(sameSound(sound(d, 1), kept));
    CHECK(sound(d, 1).modB.id == "nami.wake");
    CHECK(sound(d, 1).mod.depthB[Buoy::kRate] == 0.5f);
    d.tap(Btn::F2);
    CHECK(sound(d, 1).mod.id.empty());
    CHECK(sound(d, 1).modB.id.empty());
}

// ---- cost ----

TEST_CASE("mod scenes: each source's picture is under 150 draw calls a frame on either row, at either width, with no heap") {
    registerBuiltinScenes();
    const ModuleRegistry& reg = builtins();
    for (const char* id : {"nami.buoy", "nami.gull", "nami.wake", "nami.tiller"}) {
        CAPTURE(id);
        REQUIRE(findScene(id, 0) != nullptr);
        std::unique_ptr<Modulator> m(reg.makeModulator(id));
        REQUIRE(m);
        m->prepare(kSampleRate);
        const ModuleInfo& info = m->info();
        // Busy settings: the main row half way, the second row full, so every element shows
        // (synced, key trigger, unipolar, the most smooth, seed, hold, gate).
        float params[kParamsPerModule];
        defaultParams(info, params);
        for (int i = 0; i < 4; ++i) params[i] = 0.5f;
        for (int i = 4; i < 8; ++i) params[i] = 1.f;
        for (int i = 0; i < kParamsPerModule; ++i)
            if (paramAt(info, i)) m->setParam(i, params[i]);
        ModInput in;
        in.clock.bpm = 120.0;
        in.clock.playing = true;
        for (int k = 0; k < 3000; ++k) {
            in.clock.beat += 120.0 / 60.0 * double(kBlock) / double(kSampleRate);
            in.keys = k % 90 == 0 ? 1 : 0;
            in.levelPre = in.levelPost = (k / 40) % 3 ? 0.4f : 0.f;
            m->tick(in);
        }
        LiveState live;
        m->publish(live);
        for (int alt = 0; alt < 2; ++alt) {
            for (const Rect& area : {soundui::kModSceneArea, layout::kScene}) {
                SceneInput si;
                si.area = area;
                si.info = &info;
                si.params = params;
                si.live = &live;
                si.altRow = alt == 1;
                si.touched = 1;
                si.playing = true;
                StatCanvas stat;
                drawScene(stat, id, si);   // once to settle the canvas's own stack
                stat.reset();
                AllocCount heap;
                drawScene(stat, id, si);
                const long allocs = heap.count();
                const long calls = stat.total.leanCalls + stat.total.texts;
                std::printf("[drawcost] scene %-10s %s row, %4.0f wide: draw calls %ld (texts %ld)\n", id,
                            alt ? "second" : "main", area.w, calls, stat.total.texts);
                CHECK(calls < 150);
                CHECK(stat.total.texts == 0);   // scenes carry no words
                CHECK(allocs == 0);
            }
        }
    }
}

TEST_CASE("mod pages: drawing them costs a handful of calls and no heap") {
    TempDir dir;
    Driver d(dir.path);
    StatCanvas stat;
    d.frames(2);
    giveSource(d, "nami.gull", kSlotMod);
    giveSource(d, "nami.buoy", kSlotModB);
    for (int i = 0; i < 6; ++i) d.doc().setDepth(0, kSlotInstrument, i, 0.1f * float(i + 1), kModA);
    for (int i = 0; i < 6; ++i) d.doc().setDepth(0, kSlotInstrument, i + 2, -0.1f * float(i + 1), kModB);
    d.doc().setDepth(0, kSlotMod, Gull::kRate, 0.3f, kModB);
    auto measure = [&](const char* what) {
        d.target = &stat;
        long calls = 0, allocs = 0;
        for (int i = 0; i < 10; ++i) {
            stat.reset();
            d.frame();
            calls += stat.total.leanCalls + stat.total.texts;
            allocs += d.drawAllocs;
        }
        d.target = &d.canvas;
        std::printf("[drawcost] %-28s draw calls %5.0f  allocs %4.1f\n", what, double(calls) / 10.0, double(allocs) / 10.0);
        CHECK(calls / 10 < 400);
        CHECK(allocs / 10 < 12);
    };
    measure("sound engine, two sources");
    d.tap(Btn::R3);
    measure("sound engine, depths b");
    d.tap(Btn::R3);
    goToPage(d, "mod a");
    d.frames(60);
    measure("sound mod a page (gull)");
    d.tap(Btn::R1);
    d.frames(60);
    measure("sound mod b page (buoy)");
    giveSource(d, "nami.wake", kSlotModB);
    d.frames(60);
    measure("sound mod b page (wake)");
}
