// SPDX-License-Identifier: GPL-3.0-or-later
// The TAPE room's buttons and parameters, room changes, and focus.
#include <cmath>

#include "doctest.h"

#include "harness.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int64_t kBarFrames = kBar * 30;   // at 100 BPM

void toTape(Driver& d) {
    d.chord(Btn::Menu, Btn::Right);
    REQUIRE(d.core().desk().room() == RoomId::Tape);
}

}  // namespace

TEST_CASE("rooms: Menu + D-pad goes to each room; a Menu tap opens and closes the sheet") {
    TempDir dir;
    Driver d(dir.path);
    Desk& desk = d.core().desk();
    CHECK(desk.room() == RoomId::Sound);
    d.down(Btn::Menu);
    d.frame();
    CHECK(desk.compassOpen());
    d.tap(Btn::Right);
    CHECK(desk.room() == RoomId::Tape);
    d.tap(Btn::Down);
    CHECK(desk.room() == RoomId::Mix);
    d.tap(Btn::Left);
    CHECK(desk.room() == RoomId::Notes);
    d.tap(Btn::Up);
    CHECK(desk.room() == RoomId::Sound);
    d.up(Btn::Menu);
    d.frame();
    CHECK_FALSE(desk.compassOpen());
    CHECK_FALSE(desk.sheetOpen());   // Menu was used: no sheet

    d.tap(Btn::Menu);
    CHECK(desk.sheetOpen());
    d.tap(Btn::Menu);
    CHECK_FALSE(desk.sheetOpen());
    d.tap(Btn::Menu);
    d.tap(Btn::B);
    CHECK_FALSE(desk.sheetOpen());
}

TEST_CASE("focus: Menu + L1 / R1 and the TAPE room's D-pad") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::L1);
    CHECK(d.doc().project().focusTrack == 7);   // wraps round
    d.chord(Btn::Menu, Btn::R1);
    CHECK(d.doc().project().focusTrack == 0);
    toTape(d);
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    CHECK(d.doc().project().focusTrack == 2);
    d.tap(Btn::Up);
    CHECK(d.doc().project().focusTrack == 1);
    d.tap(Btn::Up);
    d.tap(Btn::Up);
    CHECK(d.doc().project().focusTrack == 0);   // stops at the top
}

TEST_CASE("tape: the D-pad moves the playhead by bars") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    d.tap(Btn::Right);
    d.frames(2);
    CHECK(d.studio().live.tapeFrame == kBarFrames);
    d.tap(Btn::Right);
    d.frames(2);
    CHECK(d.studio().live.tapeFrame == 2 * kBarFrames);
    d.tap(Btn::Left);
    d.frames(2);
    CHECK(d.studio().live.tapeFrame == kBarFrames);
    d.studio().locate(kBarFrames + kBarFrames / 2);
    d.frames(4);
    d.tap(Btn::Left);   // from inside a bar: to its start
    d.frames(2);
    CHECK(d.studio().live.tapeFrame == kBarFrames);
    // The shoulders move a bar too, whatever the zoom makes of the D-pad's step.
    d.tap(Btn::R1);
    d.frames(2);
    CHECK(d.studio().live.tapeFrame == 2 * kBarFrames);
    d.tap(Btn::L1);
    d.tap(Btn::L1);
    d.frames(2);
    CHECK(d.studio().live.tapeFrame == 0);
}

TEST_CASE("tape: A sets the loop at the current bar; green sizes it, R2 green moves it") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    d.tap(Btn::Right);   // bar 2
    d.frames(2);
    d.tap(Btn::A);
    const Arrangement* a = &d.doc().arrangement();
    CHECK(a->loop);
    CHECK(a->loopIn == kBar);
    CHECK(a->loopOut == 3 * kBar);
    CHECK(std::string(d.doc().undoLabel()) == "loop on");

    // Green up, past half: one step to four bars.
    d.stick(false, 0.f, 0.7f);
    d.frame();
    d.stick(false, 0.f, 0.f);
    d.frame();
    a = &d.doc().arrangement();
    CHECK(a->loopOut - a->loopIn == 4 * kBar);
    CHECK(std::string(d.doc().undoLabel()) == "loop length");

    // R2 row, green: the loop moves by whole bars.
    d.down(Btn::R2);
    d.frame();
    d.stick(false, 0.f, 0.9f);
    d.frame();
    d.stick(false, 0.f, 0.f);
    d.up(Btn::R2);
    d.frame();
    a = &d.doc().arrangement();
    CHECK(a->loopIn == 2 * kBar);
    CHECK(a->loopOut == 6 * kBar);

    d.tap(Btn::A);
    a = &d.doc().arrangement();
    CHECK_FALSE(a->loop);
    CHECK(a->loopIn == 2 * kBar);   // kept for next time
    d.tap(Btn::F2);
    CHECK(d.doc().arrangement().loop);
}

TEST_CASE("tape: tempo on the R2 row is one undo step, committed when the stick comes back") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    const int depth = d.doc().undoDepth();
    d.down(Btn::R2);
    d.frame();
    d.stick(false, 1.f, 0.f);
    d.frames(30);   // half a second: +25 BPM
    CHECK(d.doc().arrangement().bpm == 100.0);
    CHECK(d.doc().undoDepth() == depth);
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(d.doc().arrangement().bpm == doctest::Approx(125.0).epsilon(0.03));
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK(std::string(d.doc().undoLabel()) == "tempo");
    d.up(Btn::R2);
    d.frame();
    d.tap(Btn::F2);
    CHECK(d.doc().arrangement().bpm == 100.0);
}

TEST_CASE("tape: speed snaps to 1, the click turns on, and both reach the engine") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    d.stick(true, -1.f, 0.f);
    d.frames(30);
    d.stick(true, 0.f, 0.f);
    d.frame();
    const float slow = d.doc().project().tapeRate;
    CHECK(slow < 0.f);
    d.studio().locate(4 * kBarFrames);   // room to run backwards
    d.frame();
    d.tap(Btn::Start);
    d.frames(20);
    CHECK(d.studio().live.rate < 0.f);
    d.tap(Btn::Start);
    // Brought back up gently, it catches on 1 and holds there when the stick is let go.
    d.stick(true, 0.5f, 0.f);
    for (int i = 0; i < 400 && d.doc().project().tapeRate != 1.f; ++i) d.frame();
    d.stick(true, 0.f, 0.f);
    d.frame();
    CHECK(d.doc().project().tapeRate == 1.f);
    d.stick(true, 0.f, 1.f);
    d.frames(12);
    d.stick(true, 0.f, 0.f);
    d.frame();
    CHECK(d.doc().project().metronome > 0.1f);
    d.tap(Btn::Start);
    d.frames(60);
    const int64_t end = d.heardFrames();
    CHECK(peakAbs(d.audio(), end - kSampleRate, end) > 0.01);   // the click
}

TEST_CASE("tape: blue scrubs the playhead at up to four bars a second") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    d.stick(false, 1.f, 0.f);
    d.frames(60);
    d.stick(false, 0.f, 0.f);
    d.frames(3);
    CHECK(double(d.studio().live.tapeFrame) == doctest::Approx(4.0 * double(kBarFrames)).epsilon(0.03));
    // Fine: Y + right is one beat on.
    d.down(Btn::Y);
    d.frame();
    d.tap(Btn::Right);
    d.up(Btn::Y);
    d.frames(3);
    CHECK(d.studio().live.tapeFrame % (kBarFrames / 4) == 0);
}
