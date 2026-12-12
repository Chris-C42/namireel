// SPDX-License-Identifier: GPL-3.0-or-later
// Tape craft through the buttons: the selection and its grid, the piece under the playhead,
// split, copy, lift, drop, join, markers, and the hold that guards whatever takes work away.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "doctest.h"

#include "app/storage.h"
#include "harness.h"
#include "model/compare.h"
#include "ui/rooms/tape_room.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int64_t kBarFrames = kBar * 30;   // at 100 BPM

TapeRoom& toTape(Driver& d) {
    d.chord(Btn::Menu, Btn::Right);
    REQUIRE(d.core().desk().room() == RoomId::Tape);
    return static_cast<TapeRoom&>(d.core().desk().roomAt(RoomId::Tape));
}

// A clip with a note on every beat, so its pieces can be told apart by what they hold.
Clip beatClip(int64_t start, int bars, int basePitch = 60) {
    Clip c;
    c.start = start;
    c.length = int64_t(bars) * kBar;
    for (int i = 0; i < bars * 4; ++i) {
        Note n;
        n.start = i * kPPQ;
        n.length = 480;
        n.pitch = uint8_t(basePitch + i);
        c.notes.push_back(n);
    }
    return c;
}

void addClip(Driver& d, int track, int64_t start, int bars, int basePitch = 60) {
    REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), track, beatClip(start, bars, basePitch), d.doc())));
}

TakeId addRegion(Driver& d, int track, int64_t startFrame, int64_t frames) {
    const TakeId take = d.doc().takes().add(std::vector<int16_t>(size_t(frames) * 2, 1000));
    Region r;
    r.take = take;
    r.start = startFrame;
    r.length = frames;
    REQUIRE(d.doc().commit("region", insertRegion(d.doc().arrangement(), track, r, d.doc())));
    return take;
}

void at(Driver& d, int64_t frame) {
    d.studio().locate(frame);
    d.frames(3);
}

const std::vector<std::shared_ptr<const Clip>>& clips(Driver& d, int track) {
    return d.doc().arrangement().tracks[size_t(track)]->clips;
}
const std::vector<Region>& regions(Driver& d, int track) { return d.doc().arrangement().tracks[size_t(track)]->regions; }

// The caption the hint bar shows for a key right now, or "" when the key is not on it.
std::string hintFor(Driver& d, const char* key) {
    std::vector<kit::Hint> hints;
    d.core().desk().hints(hints);
    for (const kit::Hint& h : hints)
        if (h.keyCount > 0 && h.keys[0].kind == kit::HintKey::Cap && h.keys[0].name == key)
            return h.held.empty() ? h.caption : h.caption + " / hold: " + h.held;
    return "";
}

}  // namespace

// ---- the selection ----

TEST_CASE("tape craft: Select held and the D-pad stretch a selection over bars and tracks; a tap lets it go") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    Studio& s = d.studio();
    at(d, kBarFrames);
    CHECK_FALSE(s.tapeSel.on);
    CHECK(hintFor(d, "SEL") == "select");

    d.down(Btn::Select);
    d.frame();
    CHECK_FALSE(s.tapeSel.on);   // nothing until it is stretched
    d.tap(Btn::Right);
    REQUIRE(s.tapeSel.on);
    CHECK(s.tapeSel.range.tickStart == kBar);
    CHECK(s.tapeSel.range.tickEnd == 2 * kBar);
    d.tap(Btn::Right);
    CHECK(s.tapeSel.range.tickEnd == 3 * kBar);
    CHECK(s.tapeSel.range.frameStart == kBarFrames);
    CHECK(s.tapeSel.range.frameEnd == 3 * kBarFrames);
    CHECK(s.tapeSel.trackFrom == 0);
    CHECK(s.tapeSel.trackTo == 0);
    // Down takes in the next track, and the next; up gives one back.
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    CHECK(s.tapeSel.trackTo == 2);
    CHECK(s.focus() == 2);
    d.tap(Btn::Up);
    CHECK(s.tapeSel.trackFrom == 0);
    CHECK(s.tapeSel.trackTo == 1);
    d.up(Btn::Select);
    d.frame();

    // Let go of, it stays: moving about does not change it.
    CHECK(s.tapeSel.on);
    d.tap(Btn::Right);
    d.tap(Btn::R1);
    d.tap(Btn::Down);
    CHECK(s.tapeSel.range.tickEnd == 3 * kBar);
    CHECK(s.tapeSel.trackTo == 1);
    CHECK(hintFor(d, "SEL") == "let go");
    CHECK(hintFor(d, "A") == "loop it");
    CHECK(d.doc().undoDepth() == 0);   // a selection is not an edit

    d.tap(Btn::Select);
    CHECK_FALSE(s.tapeSel.on);

    // Stretched backwards and upwards, it comes out the same way round.
    at(d, 6 * kBarFrames);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Left);
    d.tap(Btn::Left);
    d.tap(Btn::Up);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(s.tapeSel.on);
    CHECK(s.tapeSel.range.tickStart == 4 * kBar);
    CHECK(s.tapeSel.range.tickEnd == 6 * kBar);
    CHECK(s.tapeSel.trackFrom == 1);
    CHECK(s.tapeSel.trackTo == 2);
    // Back to where it began, there is nothing selected; and that was not a tap.
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    d.tap(Btn::Left);
    d.up(Btn::Select);
    d.frame();
    CHECK_FALSE(s.tapeSel.on);
}

TEST_CASE("tape craft: the grid follows the zoom, the selection's edges fall on it, and snap can be set free") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    Studio& s = d.studio();
    PageModel* m = d.core().desk().current().model();
    REQUIRE(m);

    // A bar from eight bars across, a beat at four, an eighth at two, a sixteenth at one.
    const int zooms[6] = {64, 8, 4, 2, 1, 16};
    const int64_t steps[6] = {kBar, kBar, kPPQ, kPPQ / 2, kPPQ / 4, kBar};
    const char* const names[6] = {"bar", "bar", "beat", "1/8", "1/16", "bar"};
    for (int i = 0; i < 6; ++i) {
        CAPTURE(zooms[i]);
        s.zoomBars = zooms[i];
        at(d, 2 * kBarFrames);
        CHECK(TapeRoom::gridTicks(s) == steps[i]);
        CHECK(std::string(m->cell(s, 0, 1, 3).name) == "snap");
        CHECK(m->text(s, 0, 1, 3) == names[i]);
        d.tap(Btn::Right);
        d.frames(2);
        CHECK(s.live.tapeFrame == 2 * kBarFrames + steps[i] * 30);
        d.tap(Btn::Left);
        d.tap(Btn::Left);
        d.frames(2);
        CHECK(s.live.tapeFrame == 2 * kBarFrames - steps[i] * 30);
        CHECK(hintFor(d, "SEL") == "select");
    }

    // The playhead between two lines: the selection starts from the nearest one.
    s.zoomBars = 4;   // beats
    at(d, 2 * kBarFrames + 30 * 400);   // 400 ticks into the bar: nearer its first beat than its second
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);   // on to the next beat
    d.up(Btn::Select);
    d.frame();
    REQUIRE(s.tapeSel.on);
    CHECK(s.tapeSel.range.tickStart == 2 * kBar);
    CHECK(s.tapeSel.range.tickEnd == 2 * kBar + kPPQ);
    d.tap(Btn::Select);

    // Free: R2 + orange. The edges are where the playhead is, to the frame.
    d.down(Btn::R2);
    d.frame();
    d.stick(true, 0.f, 0.8f);
    d.frame();
    d.stick(true, 0.f, 0.f);
    d.up(Btn::R2);
    d.frame();
    CHECK(s.prefs.tapeSnapFree);
    CHECK(m->text(s, 0, 1, 3) == "free");
    CHECK(d.doc().undoDepth() == 0);   // the player's, not the tape's
    at(d, 2 * kBarFrames + 12345);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(s.tapeSel.on);
    CHECK(s.tapeSel.range.frameStart == 2 * kBarFrames + 12345);
    CHECK(s.tapeSel.range.frameEnd == 2 * kBarFrames + kPPQ * 30);
    d.tap(Btn::Select);

    // It is kept with the player's other settings.
    PlayerState state;
    state.prefs.tapeSnapFree = true;
    CHECK(stateFromJson(stateToJson(state)).prefs.tapeSnapFree);
    CHECK_FALSE(stateFromJson("{}").prefs.tapeSnapFree);
}

TEST_CASE("tape craft: the stick stretches a held selection as it pulls the tape") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    Studio& s = d.studio();
    at(d, 4 * kBarFrames);
    d.down(Btn::Select);
    d.frame();
    d.stick(false, 1.f, 0.f);   // blue: four bars a second at this zoom
    d.frames(45);
    d.stick(false, 0.f, 0.f);
    d.frames(30);               // the tape coasts to rest
    d.up(Btn::Select);
    d.frame();
    REQUIRE(s.tapeSel.on);
    CHECK(s.tapeSel.range.tickStart == 4 * kBar);
    CHECK(s.tapeSel.range.tickEnd >= 6 * kBar);
    CHECK(s.tapeSel.range.tickEnd % kBar == 0);   // on the grid, wherever the tape stopped
}

TEST_CASE("tape craft: stretched over tracks only, the selection takes the span of the piece under the playhead") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    Studio& s = d.studio();
    addClip(d, 0, 2 * kBar, 3);
    at(d, 3 * kBarFrames);   // inside the clip
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Down);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(s.tapeSel.on);
    CHECK(s.tapeSel.range.tickStart == 2 * kBar);
    CHECK(s.tapeSel.range.tickEnd == 5 * kBar);
    CHECK(s.tapeSel.trackFrom == 0);
    CHECK(s.tapeSel.trackTo == 1);
    d.tap(Btn::Select);

    // On empty tape: one step of the grid.
    d.tap(Btn::Down);
    at(d, 8 * kBarFrames);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Down);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(s.tapeSel.on);
    CHECK(s.tapeSel.range.tickStart == 8 * kBar);
    CHECK(s.tapeSel.range.tickEnd == 9 * kBar);
    CHECK(s.tapeSel.trackFrom == 2);
    CHECK(s.tapeSel.trackTo == 3);
}

// ---- the piece under the playhead ----

TEST_CASE("tape craft: X splits the piece under the playhead; right at the cut the piece after it is meant") {
    TempDir dir;
    Driver d(dir.path);
    TapeRoom& room = toTape(d);
    Studio& s = d.studio();
    addClip(d, 0, 0, 3);
    addRegion(d, 1, 0, 3 * kBarFrames);
    const int depth = d.doc().undoDepth();

    at(d, kBarFrames);
    d.tap(Btn::X);
    REQUIRE(clips(d, 0).size() == 2);
    CHECK(clips(d, 0)[0]->length == kBar);
    CHECK(clips(d, 0)[1]->start == kBar);
    CHECK(clips(d, 0)[1]->length == 2 * kBar);
    CHECK(clips(d, 0)[0]->notes.size() == 4);
    CHECK(clips(d, 0)[1]->notes.size() == 8);
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK(std::string(d.doc().undoLabel()) == "split");
    CHECK(s.flash == "split");
    CHECK(regions(d, 1).size() == 1);   // only the focused track

    // The playhead is on the cut: the piece meant is the one after it.
    d.tap(Btn::Y);
    CHECK(s.flash == "copy clip");
    REQUIRE(room.clipboard().lanes.size() == 1);
    CHECK(room.clipboard().ticks() == 2 * kBar);
    // ... and cutting there again cuts nothing.
    d.tap(Btn::X);
    CHECK(clips(d, 0).size() == 2);
    CHECK(s.flash == "already cut here");
    CHECK(d.doc().undoDepth() == depth + 1);

    // A region is cut to the frame, wherever the playhead stands.
    d.tap(Btn::Down);
    at(d, kBarFrames + 7777);
    d.tap(Btn::X);
    REQUIRE(regions(d, 1).size() == 2);
    CHECK(regions(d, 1)[0].length == kBarFrames + 7777);
    CHECK(regions(d, 1)[1].start == kBarFrames + 7777);
    CHECK(regions(d, 1)[1].offset == kBarFrames + 7777);
    CHECK(std::string(d.doc().undoLabel()) == "split");

    // Where a clip lies over a region, the clip is the piece; nothing at all says so.
    addClip(d, 1, 0, 1);
    at(d, kBarFrames / 2);
    d.tap(Btn::X);
    CHECK(clips(d, 1).size() == 2);
    CHECK(regions(d, 1).size() == 2);
    d.tap(Btn::Down);
    d.tap(Btn::X);
    CHECK(s.flash == "nothing here to split");

    d.tap(Btn::F2);
    CHECK(clips(d, 1).size() == 1);
}

// ---- the hold ----

TEST_CASE("tape craft: a tap of B copies and takes nothing; held for half a second it lifts, with a ring that fills") {
    TempDir dir;
    Driver d(dir.path);
    TapeRoom& room = toTape(d);
    Studio& s = d.studio();
    addClip(d, 0, 0, 2);
    addRegion(d, 0, 0, 2 * kBarFrames);
    const int depth = d.doc().undoDepth();
    at(d, kBarFrames);
    CHECK(hintFor(d, "B") == "copy / hold: lift");

    // A tap: the clip is copied and stays where it is.
    d.tap(Btn::B);
    CHECK(clips(d, 0).size() == 1);
    CHECK(d.doc().undoDepth() == depth);
    CHECK(s.flash == "copy clip");
    CHECK(room.clipboard().pieces() == 1);

    // Held, but let go before the ring is full: still only a copy.
    d.down(Btn::B);
    d.frames(16);
    CHECK(room.holding() == TapeRoom::kLift);
    CHECK(room.holdProgress(s) == doctest::Approx(0.5f).epsilon(0.02));
    CHECK(hintFor(d, "B") == "keep holding / hold: lift");
    CHECK(clips(d, 0).size() == 1);
    d.frames(13);
    CHECK(room.holdProgress(s) > 0.9f);
    CHECK(clips(d, 0).size() == 1);
    d.up(Btn::B);
    d.frame();
    CHECK(room.holding() == TapeRoom::kNone);
    CHECK(clips(d, 0).size() == 1);
    CHECK(d.doc().undoDepth() == depth);

    // Held through: the clip is lifted, as one undo step, while B is still down.
    d.down(Btn::B);
    d.frames(30);
    CHECK(clips(d, 0).size() == 1);
    d.frame();
    CHECK(clips(d, 0).empty());
    CHECK(regions(d, 0).size() == 1);
    CHECK(std::string(d.doc().undoLabel()) == "lift clip");
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK(s.flash == "lift clip");
    CHECK(room.holding() == TapeRoom::kNone);   // done: the ring is gone
    d.frames(40);                               // still held: nothing more happens
    CHECK(regions(d, 0).size() == 1);
    d.up(Btn::B);
    d.frame();
    CHECK(regions(d, 0).size() == 1);
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK(room.clipboard().pieces() == 1);
    CHECK(room.clipboard().ticks() == 2 * kBar);

    // With the clip gone the region is the piece there.
    d.hold(Btn::B);
    CHECK(regions(d, 0).empty());
    CHECK(std::string(d.doc().undoLabel()) == "lift region");
    CHECK(room.clipboard().frames() == 2 * kBarFrames);
    // Nothing left: no ring, and the tap says so.
    d.down(Btn::B);
    d.frames(10);
    CHECK(room.holding() == TapeRoom::kNone);
    d.frames(30);
    d.up(Btn::B);
    d.frame();
    CHECK(s.flash == "nothing here to copy");
    CHECK(d.doc().undoDepth() == depth + 2);
    CHECK(room.clipboard().frames() == 2 * kBarFrames);   // what was in hand is kept

    d.tap(Btn::F2);
    d.tap(Btn::F2);
    CHECK(clips(d, 0).size() == 1);
    CHECK(regions(d, 0).size() == 1);
}

TEST_CASE("tape craft: another button, another room, or the sheet calls a hold off") {
    TempDir dir;
    Driver d(dir.path);
    TapeRoom& room = toTape(d);
    addClip(d, 0, 0, 2);
    const int depth = d.doc().undoDepth();
    at(d, 0);

    d.down(Btn::B);
    d.frames(10);
    REQUIRE(room.holding() == TapeRoom::kLift);
    d.tap(Btn::Right);   // changed their mind and moved on
    CHECK(room.holding() == TapeRoom::kNone);
    d.frames(40);
    d.up(Btn::B);
    d.frame();
    CHECK(clips(d, 0).size() == 1);
    CHECK(room.clipboard().empty());   // not even the tap: the press was called off
    CHECK(d.doc().undoDepth() == depth);

    at(d, 0);
    d.down(Btn::B);
    d.frames(10);
    REQUIRE(room.holding() == TapeRoom::kLift);
    d.chord(Btn::Menu, Btn::Down);   // off to MIX with B still down
    d.frames(40);
    d.up(Btn::B);
    d.frame();
    CHECK(clips(d, 0).size() == 1);
    d.chord(Btn::Menu, Btn::Right);
    CHECK(room.holding() == TapeRoom::kNone);

    d.down(Btn::B);
    d.frames(10);
    d.tap(Btn::Menu);   // the system sheet opens over it
    REQUIRE(d.core().desk().sheetOpen());
    d.frames(40);
    d.up(Btn::B);
    d.tap(Btn::Menu);
    CHECK(clips(d, 0).size() == 1);
    CHECK(d.doc().undoDepth() == depth);
}

TEST_CASE("tape craft: while the tape runs, a hold takes the piece that was under the playhead when it began") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    addClip(d, 0, 0, 1, 60);
    addClip(d, 0, kBar, 1, 72);
    // Near the end of the first clip, with the tape running: half a second on is the second clip.
    at(d, kBarFrames - 30 * 400);
    d.tap(Btn::Start);
    d.frames(2);
    REQUIRE(d.studio().live.tapeFrame < kBarFrames);
    d.down(Btn::B);
    d.frames(34);
    d.up(Btn::B);
    d.frame();
    REQUIRE(d.studio().live.tapeFrame > kBarFrames);
    d.tap(Btn::Start);
    REQUIRE(clips(d, 0).size() == 1);
    CHECK(clips(d, 0)[0]->start == kBar);          // the second clip is still there
    CHECK(clips(d, 0)[0]->notes[0].pitch == 72);
}

TEST_CASE("tape craft: X held prints the clip; the tap of it only cuts") {
    TempDir dir;
    Driver d(dir.path);
    TapeRoom& room = toTape(d);
    REQUIRE(d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean")));
    addClip(d, 0, 0, 2);
    at(d, 0);
    CHECK(hintFor(d, "X") == "split / hold: print");
    d.tap(Btn::X);   // at the clip's start: nothing to cut, and nothing printed
    CHECK(clips(d, 0).size() == 1);
    CHECK(regions(d, 0).empty());
    d.down(Btn::X);
    d.frames(16);
    CHECK(room.holding() == TapeRoom::kPrint);
    CHECK(hintFor(d, "X") == "keep holding / hold: print");
    d.frames(16);
    d.up(Btn::X);
    d.frame();
    CHECK(clips(d, 0).empty());
    REQUIRE(regions(d, 0).size() == 1);
    CHECK(std::string(d.doc().undoLabel()) == "print");
    // On a region there is nothing to print: no ring, and the tap still cuts.
    at(d, kBarFrames);
    d.down(Btn::X);
    d.frames(10);
    CHECK(room.holding() == TapeRoom::kNone);
    d.frames(30);
    d.up(Btn::X);
    d.frame();
    CHECK(regions(d, 0).size() == 2);
}

// ---- drop ----

TEST_CASE("tape craft: Select + Y drops at the playhead and moves on; onto pieces it wants a hold") {
    TempDir dir;
    Driver d(dir.path);
    TapeRoom& room = toTape(d);
    Studio& s = d.studio();
    d.chord(Btn::Select, Btn::Y);
    CHECK(s.flash == "nothing copied yet");

    addClip(d, 0, 0, 1);
    const int depth = d.doc().undoDepth();
    at(d, 0);
    d.tap(Btn::Y);
    REQUIRE(room.clipboard().pieces() == 1);

    // Two drops in a row lie end to end.
    at(d, 2 * kBarFrames);
    d.chord(Btn::Select, Btn::Y);
    REQUIRE(clips(d, 0).size() == 2);
    CHECK(clips(d, 0)[1]->start == 2 * kBar);
    CHECK(clips(d, 0)[1]->notes.size() == 4);
    CHECK(clips(d, 0)[1]->id != clips(d, 0)[0]->id);
    CHECK(std::string(d.doc().undoLabel()) == "drop");
    CHECK(s.flash == "drop");
    d.frames(2);
    CHECK(s.live.tapeFrame == 3 * kBarFrames);
    d.chord(Btn::Select, Btn::Y);
    REQUIRE(clips(d, 0).size() == 3);
    CHECK(clips(d, 0)[2]->start == 3 * kBar);
    CHECK(d.doc().undoDepth() == depth + 2);
    CHECK_FALSE(s.tapeSel.on);   // Select + Y is not a selection, and not a tap of Select

    // Half a bar into a clip: something is in the way, and a tap leaves it alone.
    at(d, 2 * kBarFrames + kBarFrames / 2);
    d.chord(Btn::Select, Btn::Y);
    CHECK(clips(d, 0).size() == 3);
    CHECK(s.flash == "in the way: hold to drop over it");
    CHECK(d.doc().undoDepth() == depth + 2);
    // Held, the ring fills and the drop replaces what it covers.
    d.down(Btn::Select);
    d.frame();
    d.down(Btn::Y);
    d.frames(16);
    CHECK(room.holding() == TapeRoom::kDrop);
    CHECK(hintFor(d, "Y") == "keep holding / hold: drop over");
    d.frames(16);
    d.up(Btn::Y);
    d.up(Btn::Select);
    d.frame();
    CHECK(std::string(d.doc().undoLabel()) == "drop over");
    REQUIRE(clips(d, 0).size() == 4);
    CHECK(clips(d, 0)[1]->length == kBar / 2);                 // the front of the first copy
    CHECK(clips(d, 0)[2]->start == 2 * kBar + kBar / 2);       // the drop
    CHECK(clips(d, 0)[2]->length == kBar);
    CHECK(clips(d, 0)[3]->start == 3 * kBar + kBar / 2);       // the back of the second copy
    CHECK(clips(d, 0)[3]->length == kBar / 2);
    d.tap(Btn::F2);
    CHECK(clips(d, 0).size() == 3);

    // It lands on the focused track; notes do not wipe audio that lies under them.
    addRegion(d, 3, 0, 8 * kBarFrames);
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    at(d, 5 * kBarFrames);
    d.chord(Btn::Select, Btn::Y);   // a tap is enough: no clip is in the way
    REQUIRE(clips(d, 3).size() == 1);
    CHECK(clips(d, 3)[0]->start == 5 * kBar);
    REQUIRE(regions(d, 3).size() == 1);
    CHECK(regions(d, 3)[0].length == 8 * kBarFrames);

    // The two buttons come up in either order.
    at(d, 7 * kBarFrames);
    d.down(Btn::Select);
    d.frame();
    d.down(Btn::Y);
    d.frames(3);
    d.up(Btn::Select);
    d.frame();
    d.up(Btn::Y);
    d.frame();
    CHECK(clips(d, 3).size() == 2);
}

TEST_CASE("tape craft: a selection is lifted from every track it covers and dropped on the focused track and those below") {
    TempDir dir;
    Driver d(dir.path);
    TapeRoom& room = toTape(d);
    Studio& s = d.studio();
    addClip(d, 0, 0, 4, 48);
    addClip(d, 1, kBar, 2, 72);
    addRegion(d, 1, 0, 4 * kBarFrames);
    const int depth = d.doc().undoDepth();

    // Bars 2 and 3 of tracks 1 and 2.
    at(d, kBarFrames);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.tap(Btn::Down);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(s.tapeSel.on);

    // Y copies it and leaves it selected.
    d.tap(Btn::Y);
    CHECK(s.flash == "copy selection");
    CHECK(room.clipboard().lanes.size() == 2);
    CHECK(room.clipboard().pieces() == 3);
    CHECK(s.tapeSel.on);
    CHECK(d.doc().undoDepth() == depth);

    // B held lifts it: cut out of the long clip and the region, one undo step, and let go.
    d.hold(Btn::B);
    CHECK(std::string(d.doc().undoLabel()) == "lift selection");
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK_FALSE(s.tapeSel.on);
    REQUIRE(clips(d, 0).size() == 2);
    CHECK(clips(d, 0)[0]->length == kBar);
    CHECK(clips(d, 0)[1]->start == 3 * kBar);
    CHECK(clips(d, 1).empty());
    REQUIRE(regions(d, 1).size() == 2);
    CHECK(regions(d, 1)[0].length == kBarFrames);
    CHECK(regions(d, 1)[1].start == 3 * kBarFrames);
    CHECK(regions(d, 1)[1].offset == 3 * kBarFrames);
    CHECK(room.clipboard().pieces() == 3);

    // Dropped with track 5 focused: lane one on track 5, lane two on track 6.
    for (int i = 0; i < 3; ++i) d.tap(Btn::Down);
    REQUIRE(s.focus() == 4);
    at(d, 6 * kBarFrames);
    d.chord(Btn::Select, Btn::Y);
    CHECK(std::string(d.doc().undoLabel()) == "drop");
    REQUIRE(clips(d, 4).size() == 1);
    CHECK(clips(d, 4)[0]->start == 6 * kBar);
    CHECK(clips(d, 4)[0]->length == 2 * kBar);
    CHECK(clips(d, 4)[0]->notes[0].pitch == 48 + 4);   // bar 2 of the long clip
    REQUIRE(clips(d, 5).size() == 1);
    CHECK(clips(d, 5)[0]->start == 6 * kBar);
    CHECK(clips(d, 5)[0]->notes[0].pitch == 72);
    REQUIRE(regions(d, 5).size() == 1);
    CHECK(regions(d, 5)[0].start == 6 * kBarFrames);
    CHECK(regions(d, 5)[0].length == 2 * kBarFrames);
    CHECK(regions(d, 5)[0].offset == kBarFrames);
    d.frames(2);
    CHECK(s.live.tapeFrame == 8 * kBarFrames);

    // With track 8 focused only the first lane fits, and it says so.
    for (int i = 0; i < 3; ++i) d.tap(Btn::Down);
    REQUIRE(s.focus() == 7);
    d.chord(Btn::Select, Btn::Y);
    CHECK(clips(d, 7).size() == 1);
    CHECK(s.flash == "drop: 1 of 2 tracks fit");

    // Each was one step.
    d.tap(Btn::F2);
    d.tap(Btn::F2);
    d.tap(Btn::F2);
    CHECK(clips(d, 0).size() == 1);
    CHECK(clips(d, 1).size() == 1);
    CHECK(regions(d, 1).size() == 1);
    CHECK(clips(d, 4).empty());

    // An empty stretch selected: nothing to copy or lift, and no ring would help.
    at(d, 20 * kBarFrames);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    d.up(Btn::Select);
    d.frame();
    d.hold(Btn::B);
    CHECK(s.flash == "nothing in the selection");
    CHECK(room.clipboard().pieces() == 3);
}

TEST_CASE("tape craft: with a selection X cuts at its edges on every track, and Select + X joins what lies inside") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    Studio& s = d.studio();
    addClip(d, 0, 0, 6);
    addClip(d, 1, 0, 6);
    addRegion(d, 1, 0, 6 * kBarFrames);
    const int depth = d.doc().undoDepth();
    const Clip whole = *clips(d, 0)[0];

    at(d, kBarFrames);
    d.down(Btn::Select);
    d.frame();
    for (int i = 0; i < 3; ++i) d.tap(Btn::Right);
    d.tap(Btn::Down);
    d.up(Btn::Select);
    d.frame();
    d.tap(Btn::X);
    CHECK(std::string(d.doc().undoLabel()) == "split");
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK(s.flash == "split at the edges");
    for (int t = 0; t < 2; ++t) {
        REQUIRE(clips(d, t).size() == 3);
        CHECK(clips(d, t)[1]->start == kBar);
        CHECK(clips(d, t)[1]->length == 3 * kBar);
    }
    REQUIRE(regions(d, 1).size() == 3);
    CHECK(regions(d, 1)[1].start == kBarFrames);
    CHECK(s.tapeSel.on);   // still there, now holding whole pieces
    d.tap(Btn::X);
    CHECK(s.flash == "nothing to cut at the edges");
    CHECK(d.doc().undoDepth() == depth + 1);

    // Cut the middle piece again, without a selection, then join inside the selection.
    const TapeSelection sel = s.tapeSel;
    d.tap(Btn::Select);
    d.tap(Btn::Up);
    at(d, 2 * kBarFrames);
    d.tap(Btn::X);
    REQUIRE(clips(d, 0).size() == 4);
    s.tapeSel = sel;
    d.chord(Btn::Select, Btn::X);
    CHECK(std::string(d.doc().undoLabel()) == "join");
    CHECK(s.flash == "join");
    REQUIRE(clips(d, 0).size() == 3);   // the seam inside is closed; the edges stay cut
    CHECK(clips(d, 0)[1]->length == 3 * kBar);
    CHECK(s.tapeSel.on);
    d.chord(Btn::Select, Btn::X);
    CHECK(s.flash == "nothing to join here");
    d.tap(Btn::Select);
    CHECK_FALSE(s.tapeSel.on);

    // Without a selection: on a seam, that seam; and the clip is whole again.
    at(d, kBarFrames);
    d.chord(Btn::Select, Btn::X);
    REQUIRE(clips(d, 0).size() == 2);
    at(d, 5 * kBarFrames);
    d.chord(Btn::Select, Btn::X);
    REQUIRE(clips(d, 0).size() == 1);
    CHECK(equal(*clips(d, 0)[0], whole));
    CHECK(hintFor(d, "X") == "split / hold: print");
    d.down(Btn::Select);
    d.frame();
    CHECK(hintFor(d, "X") == "join / hold: bounce");
    CHECK(hintFor(d, "Y") == "drop / hold: over");
    CHECK(hintFor(d, "A") == "marker / hold: delete");
    d.up(Btn::Select);
    d.frame();

    // Two recordings side by side are not one.
    addRegion(d, 5, 0, kBarFrames);
    addRegion(d, 5, kBarFrames, kBarFrames);
    for (int i = 0; i < 5; ++i) d.tap(Btn::Down);
    at(d, kBarFrames);
    const int before = d.doc().undoDepth();
    d.chord(Btn::Select, Btn::X);
    CHECK(s.flash == "two recordings: bounce to make one");
    CHECK(d.doc().undoDepth() == before);
}

// ---- the loop and the markers ----

TEST_CASE("tape craft: A makes the selection the loop") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    Studio& s = d.studio();
    PageModel* m = d.core().desk().current().model();
    at(d, kBarFrames);
    d.down(Btn::Select);
    d.frame();
    for (int i = 0; i < 3; ++i) d.tap(Btn::Right);
    d.up(Btn::Select);
    d.frame();
    d.tap(Btn::A);
    const Arrangement* a = &d.doc().arrangement();
    CHECK(a->loop);
    CHECK(a->loopIn == kBar);
    CHECK(a->loopOut == 4 * kBar);
    CHECK(std::string(d.doc().undoLabel()) == "loop selection");
    CHECK(s.flash == "loop on: 3 bars");
    CHECK(m->text(s, 0, 0, 1) == "3 bars");   // what the loop really is, not the nearest choice
    d.tap(Btn::A);
    CHECK_FALSE(d.doc().arrangement().loop);
    // Without a selection A is the loop at this bar, as before.
    d.tap(Btn::Select);
    at(d, 6 * kBarFrames + 100);
    d.tap(Btn::A);
    a = &d.doc().arrangement();
    CHECK(a->loop);
    CHECK(a->loopIn == 6 * kBar);
    CHECK(std::string(d.doc().undoLabel()) == "loop on");
}

TEST_CASE("tape craft: markers are dropped with Select + A, jumped to with Select + L1 / R1, and deleted with a hold") {
    TempDir dir;
    Driver d(dir.path);
    TapeRoom& room = toTape(d);
    Studio& s = d.studio();
    const int depth = d.doc().undoDepth();

    d.chord(Btn::Select, Btn::R1);
    CHECK(s.flash == "no markers yet");
    at(d, 4 * kBarFrames);
    d.chord(Btn::Select, Btn::A);
    CHECK(d.doc().arrangement().markers == std::vector<int64_t>{4 * kBar});
    CHECK(std::string(d.doc().undoLabel()) == "marker");
    CHECK(s.flash == "marker 1");
    at(d, 2 * kBarFrames);
    d.chord(Btn::Select, Btn::A);
    CHECK(s.flash == "marker 1");   // numbered in tape order
    at(d, 7 * kBarFrames + 1234);   // anywhere, not only on the grid
    d.chord(Btn::Select, Btn::A);
    CHECK(s.flash == "marker 3");
    CHECK(d.doc().arrangement().markers.size() == 3);
    CHECK(d.doc().undoDepth() == depth + 3);
    CHECK_FALSE(s.tapeSel.on);

    // One is enough for a place.
    d.chord(Btn::Select, Btn::A);
    CHECK(s.flash == "a marker is here: hold to delete");
    CHECK(d.doc().arrangement().markers.size() == 3);

    // Jumps: on from the start, and back; before the first marker lies the start of the tape.
    at(d, 0);
    const int64_t stops[3] = {2 * kBarFrames, 4 * kBarFrames, 7 * kBarFrames + 1234};
    for (int i = 0; i < 3; ++i) {
        d.chord(Btn::Select, Btn::R1);
        d.frames(2);
        CHECK(std::llabs(s.live.tapeFrame - stops[i]) <= 15);   // to the tick
    }
    d.chord(Btn::Select, Btn::R1);
    CHECK(s.flash == "no marker after this");
    for (int i = 1; i >= 0; --i) {
        d.chord(Btn::Select, Btn::L1);
        d.frames(2);
        CHECK(s.live.tapeFrame == stops[i]);
    }
    d.chord(Btn::Select, Btn::L1);
    d.frames(2);
    CHECK(s.live.tapeFrame == 0);
    d.chord(Btn::Select, Btn::L1);
    CHECK(s.flash == "the start of the tape");
    CHECK_FALSE(s.tapeSel.on);   // jumps do not stretch a selection

    // Delete wants a hold, on the marker.
    d.chord(Btn::Select, Btn::R1);
    d.frames(2);
    d.down(Btn::Select);
    d.frame();
    d.down(Btn::A);
    d.frames(16);
    CHECK(room.holding() == TapeRoom::kMarker);
    CHECK(hintFor(d, "A") == "keep holding / hold: delete marker");
    CHECK(d.doc().arrangement().markers.size() == 3);
    d.frames(16);
    d.up(Btn::A);
    d.up(Btn::Select);
    d.frame();
    CHECK(d.doc().arrangement().markers == std::vector<int64_t>{4 * kBar, 7 * kBar + 41});
    CHECK(std::string(d.doc().undoLabel()) == "delete marker");
    d.tap(Btn::F2);
    CHECK(d.doc().arrangement().markers.size() == 3);
    // Away from any marker there is no ring, and the tap drops one.
    at(d, 10 * kBarFrames);
    d.down(Btn::Select);
    d.frame();
    d.down(Btn::A);
    d.frames(10);
    CHECK(room.holding() == TapeRoom::kNone);
    d.frames(30);
    d.up(Btn::A);
    d.up(Btn::Select);
    d.frame();
    CHECK(d.doc().arrangement().markers.size() == 4);
}

// ---- the rest ----

TEST_CASE("tape craft: a locked tape refuses every edit and still lets a copy be taken") {
    TempDir dir;
    Driver d(dir.path);
    TapeRoom& room = toTape(d);
    Studio& s = d.studio();
    addClip(d, 0, 0, 2);
    at(d, kBarFrames);
    d.tap(Btn::Y);
    const ArrangementPtr before = d.doc().project().arrangement;
    const int depth = d.doc().undoDepth();
    s.tapeLocked = true;

    d.hold(Btn::B);
    CHECK(s.flash == "printing: one moment");
    s.flash.clear();
    d.tap(Btn::X);
    CHECK(s.flash == "printing: one moment");
    s.flash.clear();
    d.chord(Btn::Select, Btn::X);
    CHECK(s.flash == "printing: one moment");
    s.flash.clear();
    d.chord(Btn::Select, Btn::A);
    CHECK(s.flash == "printing: one moment");
    s.flash.clear();
    at(d, 4 * kBarFrames);
    d.chord(Btn::Select, Btn::Y);
    CHECK(s.flash == "printing: one moment");
    CHECK((d.doc().project().arrangement == before));
    CHECK(d.doc().undoDepth() == depth);
    // Copying changes nothing on the tape.
    at(d, 0);
    d.tap(Btn::Y);
    CHECK(s.flash == "copy clip");
    CHECK(room.clipboard().pieces() == 1);
    s.tapeLocked = false;
}

TEST_CASE("tape craft: another tape lets the selection go, and what was copied keeps its notes only") {
    TempDir dir;
    Driver d(dir.path);
    TapeRoom& room = toTape(d);
    Studio& s = d.studio();
    addClip(d, 0, 0, 2);
    addRegion(d, 1, 0, 2 * kBarFrames);
    at(d, 0);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    d.tap(Btn::Down);
    d.up(Btn::Select);
    d.frame();
    d.tap(Btn::Y);
    REQUIRE(room.clipboard().pieces() == 2);
    REQUIRE(s.tapeSel.on);

    d.core().newTape();
    d.frames(3);
    CHECK_FALSE(s.tapeSel.on);
    CHECK(room.clipboard().pieces() == 1);   // the audio belonged to the other tape's takes
    CHECK(room.clipboard().frames() == 0);
    at(d, kBarFrames);
    d.chord(Btn::Select, Btn::Y);
    d.frame();
    REQUIRE(clips(d, 0).size() == 1);        // a new tape starts with track 1 focused
    CHECK(clips(d, 0)[0]->start == kBar);
    CHECK(regions(d, 1).empty());

    // A rename is the same tape: what is in hand keeps its audio.
    addRegion(d, 1, 0, 2 * kBarFrames);
    d.tap(Btn::Down);
    at(d, 0);
    d.tap(Btn::Y);
    REQUIRE(room.clipboard().frames() == 2 * kBarFrames);
    REQUIRE(d.core().renameTape(d.core().tapeName(), "another name"));
    d.frames(2);
    CHECK(d.core().tapeName() == "another name");
    CHECK(room.clipboard().frames() == 2 * kBarFrames);
}

TEST_CASE("tape craft: a tempo change keeps the selection on its bars") {
    TempDir dir;
    Driver d(dir.path);
    toTape(d);
    Studio& s = d.studio();
    at(d, 2 * kBarFrames);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(s.tapeSel.on);
    REQUIRE(d.doc().commit("tempo", setTempo(d.doc().arrangement(), 120.0)));
    d.frame();
    REQUIRE(s.tapeSel.on);
    CHECK(s.tapeSel.range.tickStart == 2 * kBar);
    CHECK(s.tapeSel.range.tickEnd == 3 * kBar);
    CHECK(s.tapeSel.range.frameStart == 2 * kBar * 25);
    CHECK(s.tapeSel.range.frameEnd == 3 * kBar * 25);
}

TEST_CASE("tape craft: the selection, the markers, and a ring cost a handful of draw calls") {
    TempDir dir;
    Driver d(dir.path);
    TapeRoom& room = toTape(d);
    Studio& s = d.studio();
    for (int t = 0; t < 4; ++t) addClip(d, t, 0, 4, 48 + t * 3);
    addRegion(d, 5, 0, 4 * kBarFrames);
    auto calls = [&d]() {
        d.frames(5);
        StatCanvas stat;
        d.target = &stat;
        d.frame();
        d.target = &d.canvas;
        CHECK(d.drawAllocs < 12);
        return stat.total.leanCalls + stat.total.texts;
    };
    at(d, kBarFrames);
    const long plain = calls();

    ArrangementPtr a = d.doc().project().arrangement;
    for (int i = 0; i < 6; ++i) a = addMarker(*a, i * kBar + kBar / 2);
    REQUIRE(d.doc().commit("markers", a));
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    d.tap(Btn::Down);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(s.tapeSel.on);
    d.tap(Btn::Y);
    d.down(Btn::B);
    d.frames(8);
    REQUIRE(room.holding() == TapeRoom::kLift);
    const long busy = calls();
    d.tap(Btn::Right);   // call the hold off
    d.up(Btn::B);
    d.frame();
    std::printf("[drawcost] tape, plain %ld; with selection, 6 markers, and a ring %ld\n", plain, busy);
    CHECK(busy - plain <= 14);
    CHECK(busy < 330);
}
