// SPDX-License-Identifier: GPL-3.0-or-later
// Punch in and out: recording started in the TAPE room with a selection keeps only what is
// played inside it, with the tape, the count-in, or the pre-roll leading in.
#include <cmath>
#include <string>
#include <vector>

#include "doctest.h"

#include "harness.h"
#include "model/edit.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kTick = 30;                    // frames per tick at 100 BPM
const int64_t kBar = 4 * kPPQ;               // ticks
const int64_t kBarFrames = kBar * kTick;     // 115200: 144 screen frames

// The clean machine, track 2 (no effects), the TAPE room, the slider at PLAY.
void setUp(Driver& d) {
    d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean"));
    d.chord(Btn::Menu, Btn::R1);
    d.chord(Btn::Menu, Btn::Right);
    REQUIRE(d.core().desk().room() == RoomId::Tape);
    REQUIRE(d.doc().project().focusTrack == 1);
    d.studio().prefs.recordClick = false;
}

// Selects bars `from` to `to` (counted from 0, `to` not included) on the focused track, with
// the buttons, and leaves the playhead at `park`.
void selectBars(Driver& d, int from, int to, int64_t park) {
    d.slider(false);
    d.studio().locate(from * kBarFrames);
    d.frames(3);
    d.down(Btn::Select);
    d.frame();
    for (int i = from; i < to; ++i) d.tap(Btn::Right);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(d.studio().tapeSel.on);
    REQUIRE(d.studio().tapeSel.range.tickStart == from * kBar);
    REQUIRE(d.studio().tapeSel.range.tickEnd == to * kBar);
    d.studio().locate(park);
    d.frames(3);
    d.slider(true);
    d.frame();
}

// Lets the tape run until it has reached a frame.
void runTo(Driver& d, int64_t tapeFrame) {
    for (int i = 0; i < 4000 && d.studio().live.tapeFrame < tapeFrame; ++i) d.frame();
    REQUIRE(d.studio().live.tapeFrame >= tapeFrame);
}

int playKey(Driver& d, Btn key, int frames) {
    const int pitch = d.core().desk().keys().noteFor(d.studio(), KeySurface::keyOf(key));
    d.down(key);
    d.frames(frames);
    d.up(key);
    d.frame();
    return pitch;
}

const Clip* clipOn(Driver& d, int track, size_t i = 0) {
    const TrackLane& lane = *d.doc().arrangement().tracks[(size_t)track];
    return i < lane.clips.size() ? lane.clips[i].get() : nullptr;
}

std::string f1Hint(Driver& d) {
    std::vector<kit::Hint> hints;
    d.core().desk().hints(hints);
    for (const kit::Hint& h : hints)
        if (h.keyCount > 0 && h.keys[0].name == "F1") return h.caption;
    return "";
}

}  // namespace

TEST_CASE("punch: the tape leads in from where it stands, only the selection is recorded, and the tape plays on") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    selectBars(d, 1, 2, 0);   // bar 2, the playhead at the start of the tape
    CHECK(f1Hint(d) == "punch");
    const int depth = d.doc().undoDepth();

    d.tap(Btn::F1);
    REQUIRE(d.core().recorder().on());
    CHECK(s.rec.punch);
    CHECK(d.core().recorder().counting());   // nothing is being recorded yet
    CHECK(s.transport);
    CHECK(s.flash == "punch in ahead");
    CHECK(f1Hint(d) == "stop rec");

    // Bar 1, before the punch: heard, not kept.
    runTo(d, kBarFrames / 4);
    playKey(d, Btn::Down, 10);
    // Bar 2, inside it: kept.
    runTo(d, kBarFrames + kBarFrames / 4);
    CHECK_FALSE(d.core().recorder().counting());
    CHECK(s.rec.punch);
    const int inside = playKey(d, Btn::Up, 20);
    // A key held across the end of the punch ends with it.
    runTo(d, 2 * kBarFrames - kBarFrames / 8);
    const int across = d.core().desk().keys().noteFor(s, KeySurface::keyOf(Btn::Left));
    d.down(Btn::Left);
    runTo(d, 2 * kBarFrames + kBarFrames / 4);
    // Past the end: recording has stopped by itself, and the tape plays on.
    CHECK_FALSE(d.core().recorder().on());
    CHECK(s.live.playing);
    CHECK(s.transport);
    d.up(Btn::Left);
    d.frame();
    // Bar 3: heard, not kept.
    playKey(d, Btn::Right, 10);
    d.tap(Btn::Start);
    CHECK_FALSE(s.live.playing);

    const Clip* clip = clipOn(d, 1);
    REQUIRE(clip);
    CHECK(clipOn(d, 1, 1) == nullptr);
    CHECK(clip->start == kBar);
    CHECK(clip->length == kBar);
    REQUIRE(clip->notes.size() == 2);
    CHECK(int(clip->notes[0].pitch) == inside);
    CHECK(clip->notes[0].start > kBar / 8);
    CHECK(clip->notes[0].start < kBar / 2);
    CHECK(int(clip->notes[1].pitch) == across);
    CHECK(clip->notes[1].start > kBar / 2);
    CHECK(clip->notes[1].start + clip->notes[1].length == kBar);   // cut at the punch's end
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK(std::string(d.doc().undoLabel()) == "record");
    CHECK(s.tapeSel.on);   // still there for another go
}

TEST_CASE("punch: a playhead inside or past the selection goes to its start, and recording begins at once") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    selectBars(d, 2, 3, 6 * kBarFrames);
    d.tap(Btn::F1);
    REQUIRE(d.core().recorder().on());
    CHECK_FALSE(d.core().recorder().counting());
    d.frames(3);
    CHECK(s.live.tapeFrame >= 2 * kBarFrames);
    CHECK(s.live.tapeFrame < 2 * kBarFrames + kBarFrames / 8);
    const int pitch = playKey(d, Btn::Down, 12);
    runTo(d, 3 * kBarFrames + kBarFrames / 8);
    CHECK_FALSE(d.core().recorder().on());
    CHECK(s.flash == "punch out");
    d.tap(Btn::Start);
    const Clip* clip = clipOn(d, 1);
    REQUIRE(clip);
    CHECK(clip->start == 2 * kBar);
    CHECK(clip->length == kBar);
    REQUIRE(clip->notes.size() == 1);
    CHECK(int(clip->notes[0].pitch) == pitch);
    CHECK(clip->notes[0].start < kBar / 8);
}

TEST_CASE("punch: the count-in and the pre-roll lead in to the selection's start") {
    for (int style = 0; style < 2; ++style) {
        CAPTURE(style);
        TempDir dir;
        Driver d(dir.path);
        setUp(d);
        Studio& s = d.studio();
        s.prefs.countIn = 1;
        s.prefs.countStyle = style == 0 ? CountStyle::Click : CountStyle::PreRoll;
        selectBars(d, 4, 5, kBarFrames / 2);   // the playhead well before it: the count still starts at the punch
        d.tap(Btn::F1);
        REQUIRE(d.core().recorder().on());
        CHECK(d.core().recorder().counting());
        CHECK(d.core().recorder().prerolling() == (style == 1));
        d.frames(4);
        if (style == 0) {
            CHECK(s.live.counting);
            CHECK(s.live.tapeFrame == 4 * kBarFrames);   // waiting at the punch while the bar is clicked
        } else {
            CHECK(s.live.playing);
            CHECK(s.live.tapeFrame >= 3 * kBarFrames);   // a bar before it, and running
            CHECK(s.live.tapeFrame < 3 * kBarFrames + kBarFrames / 8);
        }
        // During the count: heard, not kept.
        d.frames(20);
        playKey(d, Btn::Down, 10);
        d.frames(144 - 4 - 20 - 11 + 30);   // the bar of count, and a little of the punch
        CHECK_FALSE(d.core().recorder().counting());
        CHECK(s.live.tapeFrame > 4 * kBarFrames);
        const int pitch = playKey(d, Btn::Up, 12);
        runTo(d, 5 * kBarFrames + kBarFrames / 8);
        CHECK_FALSE(d.core().recorder().on());
        d.tap(Btn::Start);
        const Clip* clip = clipOn(d, 1);
        REQUIRE(clip);
        CHECK(clip->start == 4 * kBar);
        REQUIRE(clip->notes.size() == 1);
        CHECK(int(clip->notes[0].pitch) == pitch);
        CHECK(clip->notes[0].start > kBar / 8);
        CHECK(clip->notes[0].start < kBar / 2);
    }
}

TEST_CASE("punch: started while the tape runs, it waits for the selection; past it, it does not start") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    selectBars(d, 1, 2, 0);
    d.tap(Btn::Start);
    runTo(d, kBarFrames / 4);
    d.tap(Btn::F1);
    REQUIRE(d.core().recorder().on());
    CHECK(d.core().recorder().counting());
    playKey(d, Btn::Down, 10);            // bar 1: not kept
    runTo(d, kBarFrames + kBarFrames / 4);
    const int pitch = playKey(d, Btn::Up, 12);
    runTo(d, 2 * kBarFrames + kBarFrames / 8);
    CHECK_FALSE(d.core().recorder().on());
    REQUIRE(clipOn(d, 1));
    REQUIRE(clipOn(d, 1)->notes.size() == 1);
    CHECK(int(clipOn(d, 1)->notes[0].pitch) == pitch);

    // The tape is past the selection now.
    const int depth = d.doc().undoDepth();
    d.tap(Btn::F1);
    CHECK_FALSE(d.core().recorder().on());
    CHECK(s.flash == "the tape is past the selection");
    CHECK(s.live.playing);
    d.tap(Btn::Start);
    CHECK(d.doc().undoDepth() == depth);
}

TEST_CASE("punch: F1 during the lead-in calls it off, with the tape at the punch") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    selectBars(d, 2, 3, 0);
    d.tap(Btn::F1);
    REQUIRE(d.core().recorder().on());
    runTo(d, kBarFrames / 2);
    playKey(d, Btn::Down, 6);
    d.tap(Btn::F1);
    CHECK_FALSE(d.core().recorder().on());
    CHECK_FALSE(s.transport);
    d.frames(3);
    CHECK(s.live.tapeFrame == 2 * kBarFrames);
    CHECK(clipOn(d, 1) == nullptr);
    CHECK(d.doc().undoDepth() == 1);   // only the machine
}

TEST_CASE("punch: only where the selection can be seen; elsewhere F1 records as ever") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    selectBars(d, 4, 5, 0);
    d.chord(Btn::Menu, Btn::Up);   // SOUND: the selection is out of sight
    REQUIRE(d.core().desk().room() == RoomId::Sound);
    CHECK(f1Hint(d) == "rec");
    d.tap(Btn::F1);
    REQUIRE(d.core().recorder().on());
    CHECK_FALSE(s.rec.punch);
    CHECK_FALSE(d.core().recorder().counting());
    d.frames(10);
    const int pitch = playKey(d, Btn::Down, 12);
    d.tap(Btn::F1);
    d.tap(Btn::Start);
    const Clip* clip = clipOn(d, 1);
    REQUIRE(clip);
    CHECK(clip->start == 0);   // where the playhead was, nowhere near bar 5
    REQUIRE(clip->notes.size() == 1);
    CHECK(int(clip->notes[0].pitch) == pitch);
}

TEST_CASE("punch: with the loop on the tape goes round and only the selection's notes are kept") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    REQUIRE(d.doc().commit("loop", setLoop(d.doc().arrangement(), true, 0, 2 * kBar)));
    d.frame();
    selectBars(d, 1, 2, 0);
    d.tap(Btn::F1);
    REQUIRE(d.core().recorder().on());
    CHECK(s.rec.punch);
    runTo(d, kBarFrames / 4);
    playKey(d, Btn::Down, 10);                 // bar 1 of the loop: not kept
    runTo(d, kBarFrames + kBarFrames / 4);
    const int first = playKey(d, Btn::Up, 10);  // bar 2: kept
    // Round the loop: still recording, and the same again.
    for (int i = 0; i < 400 && s.live.tapeFrame > kBarFrames; ++i) d.frame();
    REQUIRE(s.live.tapeFrame < kBarFrames);
    CHECK(d.core().recorder().on());
    runTo(d, kBarFrames / 2);
    playKey(d, Btn::Left, 10);                 // bar 1 again: not kept
    runTo(d, kBarFrames + kBarFrames / 2);
    const int second = playKey(d, Btn::Right, 10);
    d.tap(Btn::F1);
    d.tap(Btn::Start);
    // The take is a clip over the selection's bar alone, holding both passes.
    const Clip* clip = clipOn(d, 1);
    REQUIRE(clip);
    CHECK(clip->start == kBar);
    CHECK(clip->length == kBar);
    CHECK(clipOn(d, 1, 1) == nullptr);
    REQUIRE(clip->notes.size() == 2);
    CHECK(int(clip->notes[0].pitch) == first);
    CHECK(int(clip->notes[1].pitch) == second);
}
