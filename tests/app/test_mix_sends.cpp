// SPDX-License-Identifier: GPL-3.0-or-later
// The MIX room's sends, buses, and master chain through the real app: every page's controls,
// the pick list, undo, what the sends do to the sound, and what each page costs to draw.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "doctest.h"

#include "audio/master_chain.h"
#include "harness.h"
#include "model/compare.h"
#include "ui/rooms/desk.h"
#include "ui/rooms/mix_pages.h"

using namespace nr;
using namespace nrtest;

namespace {

// A new tape's pages: the buses hold one-page effects and the master effect is empty.
enum : int { kLevels14 = 0, kLevels58 = 1, kSends14 = 2, kSends58 = 3, kSendA = 4, kSendB = 5, kMasterFx = 6,
             kEq = 7, kComp = 8, kOut = 9, kPages = 10 };

void toMix(Driver& d) {
    d.chord(Btn::Menu, Btn::Down);
    REQUIRE(d.core().desk().room() == RoomId::Mix);
}

int page(Driver& d) { return d.core().desk().current().page; }
const Master& master(Driver& d) { return d.doc().project().master; }
const Strip& strip(Driver& d, int t) { return d.doc().project().strips[(size_t)t]; }

// Moves a stick fully for `frames` frames, then lets go.
void push(Driver& d, bool right, float x, float y, int frames) {
    d.stick(right, x, y);
    d.frames(frames);
    d.stick(right, 0.f, 0.f);
    d.frame();
}

// Select + a colour held past a tap: a reset in MIX.
void reset(Driver& d, Btn colour) {
    d.down(Btn::Select);
    d.frame();
    d.tap(colour, 30);
    d.up(Btn::Select);
    d.frame();
}

void selectDpad(Driver& d, Btn b) {
    d.down(Btn::Select);
    d.frame();
    d.tap(b);
    d.up(Btn::Select);
    d.frame();
}

// A short note on the focused track (L2 borrows PLAY); returns the RMS of what follows its
// release, from 0.2 s to 1.2 s after.
double tailAfterNote(Driver& d) {
    d.down(Btn::L2);
    d.frame();
    d.down(Btn::Down);
    d.frames(20);
    d.up(Btn::Down);
    d.up(Btn::L2);
    const int64_t released = d.heardFrames();
    d.frames(80);
    return rms(d.audio(), released + 9600, released + 57600);
}

}  // namespace

TEST_CASE("mix sends: the pages, in signal order, and D-pad up and down by section") {
    TempDir dir;
    Driver d(dir.path);
    toMix(d);
    Studio& s = d.studio();
    PageModel* m = d.core().desk().current().model();
    REQUIRE(m);
    REQUIRE(m->pageCount(s) == kPages);
    const char* const names[kPages] = {"1-4", "5-8", "sends 1-4", "sends 5-8", "send a", "send b", "master fx",
                                       "eq", "comp", "out"};
    for (int i = 0; i < kPages; ++i) CHECK(m->pageName(s, i) == names[i]);

    // A new tape: a reverb on A and an echo on B, fully wet, every send at zero.
    CHECK(master(d).sendFx[0].id == "nami.grotto");
    CHECK(master(d).sendFx[1].id == "nami.cove");
    CHECK(master(d).sendFx[0].params[3] == 1.f);
    CHECK(master(d).sendFx[1].params[3] == 1.f);
    CHECK(master(d).fx.id.empty());
    for (int t = 0; t < kTracks; ++t) CHECK((strip(d, t).send[0] == 0.f && strip(d, t).send[1] == 0.f));

    CHECK(page(d) == kLevels14);
    const int sections[] = {kSends14, kSendA, kSendB, kMasterFx, kEq, kEq};
    for (int want : sections) {
        d.tap(Btn::Down);
        CHECK(page(d) == want);
    }
    d.tap(Btn::R1);
    d.tap(Btn::R1);
    CHECK(page(d) == kOut);
    d.tap(Btn::R1);
    CHECK(page(d) == kOut);   // the last page
    d.tap(Btn::Up);
    CHECK(page(d) == kMasterFx);
    // Into the strips the page follows the focus: track 6 is among 5-8.
    d.chord(Btn::Menu, Btn::R1);
    for (int i = 0; i < 4; ++i) d.chord(Btn::Menu, Btn::R1);
    REQUIRE(d.doc().project().focusTrack == 5);
    d.tap(Btn::Up);
    d.tap(Btn::Up);
    d.tap(Btn::Up);
    CHECK(page(d) == kSends58);
    d.tap(Btn::Up);
    CHECK(page(d) == kLevels58);
    d.tap(Btn::Up);
    CHECK(page(d) == kLevels58);   // the first section
    d.tap(Btn::Left);
    d.tap(Btn::Left);
    CHECK(page(d) == kLevels14);   // and left and right move it too
}

TEST_CASE("mix sends: the sends pages move send A and, with R2, send B; taps still mute and solo") {
    TempDir dir;
    Driver d(dir.path);
    toMix(d);
    d.tap(Btn::Down);
    REQUIRE(page(d) == kSends14);
    push(d, false, 1.f, 0.f, 30);    // blue: send A of track 1
    CHECK(strip(d, 0).send[0] == doctest::Approx(0.5f / 1.2f).epsilon(0.03));
    push(d, true, 0.f, 1.f, 80);     // orange: send A of track 4, to the top (1.2 s)
    CHECK(strip(d, 3).send[0] == 1.f);
    d.down(Btn::R2);
    d.frame();
    push(d, false, 0.f, 1.f, 20);    // R2 green: send B of track 2
    d.up(Btn::R2);
    d.frame();
    CHECK(strip(d, 1).send[1] > 0.2f);
    CHECK(strip(d, 1).send[0] == 0.f);
    CHECK(strip(d, 0).level == 0.75f);   // the levels were not touched
    reset(d, Btn::A);                // Select + a long press: send A of track 4 back to zero
    CHECK(strip(d, 3).send[0] == 0.f);
    d.tap(Btn::X);
    CHECK(strip(d, 1).mute);
    selectDpad(d, Btn::Up);          // no effect slot here: Select + up jumps a section like up
    CHECK(page(d) == kLevels14);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::X);
    d.up(Btn::Select);
    d.frame();
    CHECK(strip(d, 1).solo);
    // None of it is an undo step.
    CHECK_FALSE(d.doc().canUndo());
}

TEST_CASE("mix sends: a send turned up is heard as the bus's tail; the return level scales it") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::R1);     // track 2: Tide with no echo of its own
    toMix(d);
    const double dry = tailAfterNote(d);
    d.tap(Btn::Down);
    REQUIRE(page(d) == kSends14);
    push(d, false, 0.f, 1.f, 80);    // green: send A of track 2, to the top (1.2 s)
    REQUIRE(strip(d, 1).send[0] == 1.f);
    d.frames(30);
    const double wet = tailAfterNote(d);
    CHECK(wet > dry * 4.0 + 1e-4);
    // The return at zero takes it away again.
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    d.tap(Btn::R1);
    d.tap(Btn::R1);
    REQUIRE(page(d) == kOut);
    push(d, false, -1.f, 0.f, 70);   // blue: return A down
    CHECK(master(d).sendReturn[0] == 0.f);
    d.frames(30);
    CHECK(tailAfterNote(d) < wet * 0.3);
    LiveView live;
    d.core().engine().readLive(live);
    CHECK(live.busPeak[0][0] < 0.01f);   // the bus's meter, after the return, has fallen away
}

TEST_CASE("mix sends: a bus page moves its effect's parameters, with R2 for the second row") {
    TempDir dir;
    Driver d(dir.path);
    toMix(d);
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    REQUIRE(page(d) == kSendA);
    const float decay = master(d).sendFx[0].params[1];
    push(d, false, 0.f, 1.f, 20);    // green: Grotto's decay
    CHECK(master(d).sendFx[0].params[1] > decay);
    d.down(Btn::R2);
    d.frame();
    push(d, false, 1.f, 0.f, 40);    // R2 blue: Grotto's kind, a stepped cell
    d.up(Btn::R2);
    d.frame();
    CHECK(master(d).sendFx[0].params[4] != 2.f / 3.f);
    reset(d, Btn::A);                // mix: on a send bus the reset is fully wet, not the module's default
    CHECK(master(d).sendFx[0].params[3] == 1.f);
    push(d, true, 0.f, -1.f, 20);
    CHECK(master(d).sendFx[0].params[3] < 1.f);
    reset(d, Btn::A);
    CHECK(master(d).sendFx[0].params[3] == 1.f);
    CHECK_FALSE(d.doc().canUndo());
}

TEST_CASE("mix sends: the pick list chooses a bus's effect, one undo step, and swaps keep settings") {
    TempDir dir;
    Driver d(dir.path);
    toMix(d);
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    REQUIRE(page(d) == kSendA);

    // Select held alone shows the list (the hint bar offers the D-pad for it).
    d.down(Btn::Select);
    d.frames(30);
    std::vector<kit::Hint> hints;
    d.core().desk().hints(hints);
    bool offered = false;
    for (const kit::Hint& h : hints) offered = offered || h.caption == "effect";
    CHECK(offered);
    d.up(Btn::Select);
    d.frame();

    push(d, false, 0.f, 1.f, 20);    // set the reverb's decay first
    const ModuleState grotto = master(d).sendFx[0];
    selectDpad(d, Btn::Up);          // the next effect after Grotto: Sluice
    CHECK(master(d).sendFx[0].id == "nami.sluice");
    CHECK(page(d) == kSendA);
    CHECK(d.doc().undoLabel() == std::string("send a"));
    const ModuleInfo* sluice = d.core().registry().find("nami.sluice");
    REQUIRE(sluice);
    CHECK(equal(master(d).sendFx[0], sendBusModule(*sluice)));   // fresh, and fully wet

    // Undo puts the reverb back as it was; redo the filter; the rest of the master is left alone.
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    REQUIRE(page(d) == kEq);
    push(d, false, 1.f, 0.f, 10);    // the EQ's low band, after the swap
    const float low = master(d).eq[0];
    REQUIRE(low > 0.5f);
    d.tap(Btn::F2);
    CHECK(equal(master(d).sendFx[0], grotto));
    CHECK(master(d).eq[0] == low);
    d.down(Btn::Select);
    d.tap(Btn::F2);
    d.up(Btn::Select);
    d.frame();
    CHECK(master(d).sendFx[0].id == "nami.sluice");
    d.tap(Btn::F2);

    // Away and back: the reverb comes back with the decay it had.
    d.tap(Btn::Up);
    d.tap(Btn::Up);
    d.tap(Btn::Up);
    REQUIRE(page(d) == kSendA);
    selectDpad(d, Btn::Up);
    selectDpad(d, Btn::Up);          // Swell
    CHECK(master(d).sendFx[0].id == "nami.swell");
    selectDpad(d, Btn::Down);
    selectDpad(d, Btn::Down);
    CHECK(equal(master(d).sendFx[0], grotto));

    // Down from the first effect is the empty bus, and the page says so.
    selectDpad(d, Btn::Down);
    selectDpad(d, Btn::Down);
    CHECK(master(d).sendFx[0].id.empty());
    PageModel* m = d.core().desk().current().model();
    for (int h = 0; h < 4; ++h) CHECK_FALSE(m->cell(d.studio(), page(d), 0, h).name);
}

TEST_CASE("mix sends: the master effect slot, at the module's own defaults") {
    TempDir dir;
    Driver d(dir.path);
    toMix(d);
    for (int i = 0; i < 4; ++i) d.tap(Btn::Down);
    REQUIRE(page(d) == kMasterFx);
    selectDpad(d, Btn::Up);
    REQUIRE(master(d).fx.id == "nami.cove");
    const ModuleInfo* cove = d.core().registry().find("nami.cove");
    float defs[kParamsPerModule];
    defaultParams(*cove, defs);
    CHECK(master(d).fx.params[3] == defs[3]);   // not made fully wet: it is in line with the mix
    CHECK(d.doc().undoLabel() == std::string("master fx"));
    d.tap(Btn::F2);
    CHECK(master(d).fx.id.empty());
}

TEST_CASE("mix sends: the EQ, compressor, and out pages") {
    TempDir dir;
    Driver d(dir.path);
    toMix(d);
    for (int i = 0; i < 5; ++i) d.tap(Btn::Down);
    REQUIRE(page(d) == kEq);
    push(d, false, -1.f, 0.f, 20);   // blue: low down
    push(d, false, 0.f, 1.f, 20);    // green: mid up
    push(d, true, 1.f, 0.f, 20);     // white: the bell higher
    push(d, true, 0.f, 1.f, 20);     // orange: high up
    CHECK(master(d).eq[0] < 0.5f);
    CHECK(master(d).eq[1] > 0.5f);
    CHECK(master(d).eq[3] > 0.5f);
    CHECK(master(d).eq[2] > 0.5f);
    // Back to the middle by hand lands on flat exactly, so the band drops out.
    d.down(Btn::Y);
    d.frame();
    for (int i = 0; i < 200 && master(d).eq[0] < 0.495f; ++i) d.tap(Btn::Right, 1);
    d.up(Btn::Y);
    d.frame();
    CHECK(master(d).eq[0] == 0.5f);
    reset(d, Btn::X);
    reset(d, Btn::B);
    reset(d, Btn::A);
    CHECK(equal(master(d), Master()) == false);   // the sends are not a default Master's
    for (int i = 0; i < 4; ++i) CHECK(master(d).eq[i] == Master().eq[i]);

    d.tap(Btn::R1);
    REQUIRE(page(d) == kComp);
    push(d, false, -1.f, 1.f, 30);   // blue: threshold down; green: ratio up
    push(d, true, -1.f, 1.f, 20);    // white: attack shorter; orange: release longer
    CHECK(master(d).comp[0] < 0.75f);
    CHECK(master(d).comp[1] > 0.f);
    CHECK(master(d).comp[2] < 0.5f);
    CHECK(master(d).comp[3] > 0.5f);
    d.down(Btn::R2);
    d.frame();
    push(d, false, 1.f, 0.f, 20);    // R2 blue: make-up
    d.up(Btn::R2);
    d.frame();
    CHECK(master(d).comp[4] > 0.f);
    CHECK(master(d).comp[0] < 0.75f);   // R2 blue is not the threshold
    PageModel* m = d.core().desk().current().model();
    CHECK(m->text(d.studio(), kComp, 0, 1).find(":1") != std::string::npos);
    reset(d, Btn::X);
    CHECK(m->text(d.studio(), kComp, 0, 1) == "off");

    d.tap(Btn::R1);
    REQUIRE(page(d) == kOut);
    push(d, false, 1.f, -1.f, 20);   // blue: return A up; green: return B down
    push(d, true, -1.f, 0.f, 20);    // white: master down
    CHECK(master(d).sendReturn[0] > 0.75f);
    CHECK(master(d).sendReturn[1] < 0.75f);
    CHECK(master(d).level < 0.8f);
    CHECK_FALSE(m->cell(d.studio(), kOut, 0, 3).name);   // orange has nothing here
    reset(d, Btn::Y);
    reset(d, Btn::X);
    reset(d, Btn::B);
    CHECK(master(d).sendReturn[0] == 0.75f);
    CHECK(master(d).sendReturn[1] == 0.75f);
    CHECK(master(d).level == 0.8f);
    // Knob turns are never undo steps.
    CHECK_FALSE(d.doc().canUndo());
}

TEST_CASE("mix sends: what each MIX page costs to draw") {
    TempDir dir;
    Driver d(dir.path);
    toMix(d);
    // Something sounding, so meters and scenes move.
    d.doc().setStrip(0, [&] {
        Strip s = strip(d, 0);
        s.send[0] = 0.8f;
        s.send[1] = 0.5f;
        return s;
    }());
    Master m = master(d);
    m.comp[1] = 0.5f;
    m.comp[0] = 0.3f;
    m.eq[1] = 0.7f;
    d.doc().setMaster(m);
    d.down(Btn::L2);
    d.down(Btn::Down);
    d.frames(10);
    Desk& desk = d.core().desk();
    double worst = 0.0;
    for (int p = 0; p < kPages; ++p) {
        desk.current().page = p;
        d.frames(10);
        StatCanvas stat;
        d.target = &stat;
        long drawAllocs = 0;
        for (int i = 0; i < 20; ++i) {
            d.frame();
            drawAllocs += d.drawAllocs;
        }
        d.target = &d.canvas;
        const double calls = double(stat.total.leanCalls + stat.total.texts) / 20.0;
        PageModel* pm = desk.current().model();
        std::printf("[drawcost] mix %-10s draw calls %4.0f (plain NanoVG %4.0f)  fills %3.0f strokes %3.0f texts %3.0f  allocs %3.1f\n",
                    pm->pageName(d.studio(), p).c_str(), calls, double(stat.total.drawCalls()) / 20.0,
                    double(stat.total.fills) / 20.0, double(stat.total.strokes) / 20.0,
                    double(stat.total.texts) / 20.0, double(drawAllocs) / 20.0);
        CAPTURE(p);
        if (p <= kSends58 || p == kOut) {
            CHECK(calls < 190.0);   // the console: no dearer than the old MIX room
            worst = calls > worst ? calls : worst;
        }
        CHECK(calls < 400.0);
        CHECK(double(drawAllocs) / 20.0 < 12.0);
    }
    std::fflush(stdout);
    d.up(Btn::Down);
    d.up(Btn::L2);
    d.frame();
    CHECK(worst > 50.0);
}
