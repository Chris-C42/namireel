// SPDX-License-Identifier: GPL-3.0-or-later
// The stick clicks in TAPE (wave 5): L3 sends the playhead to the start of the tape, R3 puts
// the tape speed back to 1.00, and with Select held each puts back the other value on its
// stick: Select + L3 the loop length, Select + R3 the click level. Each says what it did, and
// follows the undo rules its value already has: the loop length is a step, the others are not.
#include <string>
#include <vector>

#include "doctest.h"

#include "harness.h"
#include "ui/rooms/desk.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int64_t kBarFrames = kBar * 30;   // at 100 BPM

void toTape(Driver& d) {
    d.chord(Btn::Menu, Btn::Right);
    REQUIRE(d.core().desk().room() == RoomId::Tape);
}

std::string hintFor(Driver& d, const char* key) {
    std::vector<kit::Hint> hints;
    d.core().desk().hints(hints);
    for (const kit::Hint& h : hints)
        for (int k = 0; k < h.keyCount; ++k)
            if (h.keys[k].kind == kit::HintKey::Cap && h.keys[k].name == key) return h.caption;
    return "";
}

}  // namespace

TEST_CASE("tape clicks: L3 sends the playhead to the start of the tape, with no undo step") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    CHECK(hintFor(d, "L3") == "to start");
    d.studio().locate(5 * kBarFrames + 1234);
    d.frames(3);
    REQUIRE(d.studio().live.tapeFrame == 5 * kBarFrames + 1234);
    const int depth = d.doc().undoDepth();
    d.tap(Btn::L3);
    d.frames(2);
    CHECK(d.studio().live.tapeFrame == 0);
    CHECK(d.studio().flash == "the start of the tape");
    CHECK(d.doc().undoDepth() == depth);   // the playhead is not the tape: nothing to undo
    d.tap(Btn::L3);
    CHECK(d.studio().flash == "already at the start");

    // While playing it jumps and plays on from there.
    d.studio().locate(3 * kBarFrames);
    d.frames(2);
    d.tap(Btn::Start);
    d.frames(30);
    REQUIRE(d.studio().live.playing);
    d.tap(Btn::L3);
    d.frames(2);
    CHECK(d.studio().live.playing);
    CHECK(d.studio().live.tapeFrame < kBarFrames / 4);
    d.tap(Btn::Start);
}

TEST_CASE("tape clicks: R3 puts the speed back to 1.00, as the stick does, with no undo step") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    CHECK(hintFor(d, "R3") == "speed 1");
    d.stick(true, -1.f, 0.f);
    d.frames(20);
    d.stick(true, 0.f, 0.f);
    d.frame();
    REQUIRE(d.doc().project().tapeRate < 0.9f);
    const int depth = d.doc().undoDepth();
    d.frames(20);   // the thumb comes off the stick
    d.tap(Btn::R3);
    CHECK(d.doc().project().tapeRate == 1.f);
    CHECK(d.studio().flash == "speed 1.00 x");
    CHECK(d.doc().undoDepth() == depth);
    d.frames(3);
    d.tap(Btn::Start);
    d.frames(30);
    CHECK(d.studio().live.rate == doctest::Approx(1.f).epsilon(0.02));   // the engine has it
    d.tap(Btn::Start);
    d.tap(Btn::R3);
    CHECK(d.studio().flash == "speed is 1.00 x");
    // The stick moves on from 1.00 afterwards, not from where it was before.
    d.stick(true, 0.3f, 0.f);
    d.frames(10);
    d.stick(true, 0.f, 0.f);
    d.frame();
    CHECK(d.doc().project().tapeRate >= 1.f);
}

TEST_CASE("tape clicks: Select + L3 puts the loop length back to 2 bars, as one undo step") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    d.tap(Btn::Right);   // bar 2
    d.frames(2);
    d.tap(Btn::A);       // loop on: 2 bars from bar 2
    d.stick(false, 0.f, 0.7f);   // green up: 4 bars, then 8
    d.frame();
    d.stick(false, 0.f, 0.f);
    d.frame();
    d.stick(false, 0.f, 0.7f);
    d.frame();
    d.stick(false, 0.f, 0.f);
    d.frame();
    REQUIRE(d.doc().arrangement().loopOut - d.doc().arrangement().loopIn == 8 * kBar);
    const int depth = d.doc().undoDepth();
    const int64_t frame = d.studio().live.tapeFrame;

    d.down(Btn::Select);
    d.frame();
    CHECK(hintFor(d, "L3") == "loop 2 bars");
    CHECK(hintFor(d, "R3") == "click off");
    d.tap(Btn::L3);
    d.up(Btn::Select);
    d.frame();
    const Arrangement& a = d.doc().arrangement();
    CHECK(a.loop);
    CHECK(a.loopIn == kBar);
    CHECK(a.loopOut - a.loopIn == 2 * kBar);
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK(std::string(d.doc().undoLabel()) == "loop length");
    CHECK(d.studio().flash == "loop length 2 bars");
    CHECK(d.studio().live.tapeFrame == frame);   // the playhead stays where it was
    CHECK_FALSE(d.studio().tapeSel.on);          // and Select + a click stretches no selection
    d.tap(Btn::F2);
    CHECK(d.doc().arrangement().loopOut - d.doc().arrangement().loopIn == 8 * kBar);
    d.chord(Btn::Select, Btn::F2);
    CHECK(d.doc().arrangement().loopOut - d.doc().arrangement().loopIn == 2 * kBar);
    d.chord(Btn::Select, Btn::L3);
    CHECK(d.studio().flash == "loop length is 2 bars");
    CHECK(d.doc().undoDepth() == depth + 1);
}

TEST_CASE("tape clicks: Select + R3 turns the click off, with no undo step; a selection is kept") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    d.stick(true, 0.f, 1.f);
    d.frames(12);
    d.stick(true, 0.f, 0.f);
    d.frame();
    REQUIRE(d.doc().project().metronome > 0.1f);
    // A selection over two bars, made with Select held, survives Select + R3.
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(d.studio().tapeSel.on);
    const int depth = d.doc().undoDepth();
    d.frames(20);
    d.chord(Btn::Select, Btn::R3);
    CHECK(d.doc().project().metronome == 0.f);
    CHECK(d.studio().flash == "click off");
    CHECK(d.doc().undoDepth() == depth);
    CHECK(d.studio().tapeSel.on);   // a Select that did something is not a tap that lets it go
    CHECK(d.doc().project().tapeRate == 1.f);   // and plain R3's speed is untouched
    d.chord(Btn::Select, Btn::R3);
    CHECK(d.studio().flash == "click is off");
}
