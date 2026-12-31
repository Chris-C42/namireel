// SPDX-License-Identifier: GPL-3.0-or-later
// The sequencer toys in the rooms (model/toy_clip.h): choosing one from the shelf in NOTES, its
// view, its pages under the sticks and the D-pad, re-roll, vary, turning it into notes, its edits in
// TAPE, recording over it, printing it, and what its pictures cost.
#include <algorithm>
#include <cstdio>
#include <ostream>   // doctest prints the shared pointers the checks compare
#include <string>
#include <vector>

#include "doctest.h"

#include "audio/toy_play.h"
#include "core/slots.h"
#include "harness.h"
#include "model/automation.h"
#include "model/chord_play.h"
#include "model/toy_clip.h"
#include "ui/rooms/notes_room.h"
#include "ui/rooms/tape_room.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;

NotesRoom& roll(Driver& d) { return static_cast<NotesRoom&>(d.core().desk().roomAt(RoomId::Notes)); }

void toRoom(Driver& d, Btn way, RoomId room) {
    d.chord(Btn::Menu, way);
    REQUIRE(d.core().desk().room() == room);
}

std::shared_ptr<const Clip> clipOn(Driver& d, int track, size_t index = 0) {
    const auto& clips = d.doc().arrangement().tracks[size_t(track)]->clips;
    return index < clips.size() ? clips[index] : nullptr;
}

std::vector<Note> heardOn(Driver& d, int track, size_t index = 0) {
    const std::shared_ptr<const Clip> c = clipOn(d, track, index);
    REQUIRE(c);
    const ToyPlayPtr play = toyPlay(c, d.doc().arrangement(), playsPads(d.doc().project().sounds[size_t(track)]));
    return play ? play->clip.notes : c->notes;
}

bool same(const std::vector<Note>& a, const std::vector<Note>& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const Note& x, const Note& y) {
               return x.start == y.start && x.length == y.length && x.pitch == y.pitch && x.velocity == y.velocity;
           });
}

std::vector<std::string> captions(Driver& d) {
    std::vector<kit::Hint> hints;
    d.core().desk().hints(hints);
    std::vector<std::string> out;
    for (const kit::Hint& h : hints) out.push_back(h.caption + (h.held.empty() ? "" : "/" + h.held));
    return out;
}

bool has(const std::vector<std::string>& list, const char* what) {
    for (const std::string& s : list)
        if (s.find(what) != std::string::npos) return true;
    return false;
}

void push(Driver& d, bool right, float x, float y, int frames) {
    d.stick(right, x, y);
    d.frames(frames);
    d.stick(right, 0.f, 0.f);
    d.frame();
}

// Select + X, then `right` steps along the shelf, then A.
void layToy(Driver& d, int right) {
    d.chord(Btn::Select, Btn::X);
    REQUIRE(roll(d).toyShelf() >= 0);
    while (roll(d).toyShelf() != 0) d.tap(Btn::Left);
    for (int i = 0; i < right; ++i) d.tap(Btn::Right);
    d.tap(Btn::A);
    REQUIRE(roll(d).toyShelf() < 0);
}

}  // namespace

TEST_CASE("toys: Select + X on empty tape opens the shelf, and A lays the one chosen at the cursor") {
    TempDir dir;
    Driver d(dir.path);
    toRoom(d, Btn::Left, RoomId::Notes);
    NotesRoom& r = roll(d);
    d.down(Btn::Select);
    d.frame();
    CHECK(has(captions(d), "toys"));
    CHECK(has(captions(d), "new pattern"));
    d.up(Btn::Select);
    d.frame();

    // Looked at and put back: nothing is laid down, and the sticks were the shelf's meanwhile.
    d.chord(Btn::Select, Btn::X);
    CHECK(r.toyShelf() == 0);
    CHECK(has(captions(d), "lay it down"));
    const int64_t was = r.cursorTick();
    push(d, false, 1.f, 0.f, 20);
    CHECK(r.cursorTick() == was);
    d.tap(Btn::B);
    CHECK(r.toyShelf() < 0);
    CHECK_FALSE(clipOn(d, 0));

    for (int kind = 0; kind < kToyKinds; ++kind) {
        d.doc().setFocusTrack(kind);
        d.frames(2);
        r.setCursor(d.studio(), kBar, 60);
        const int depth = d.doc().undoDepth();
        layToy(d, kind);
        const std::shared_ptr<const Clip> c = clipOn(d, kind);
        REQUIRE(c);
        REQUIRE(isToy(*c));
        CHECK(int(c->toy->kind) == kind);
        CHECK(c->start == kBar);
        CHECK(c->length == 4 * kBar);
        CHECK(d.doc().undoDepth() == depth + 1);
        CHECK(std::string(d.doc().undoLabel()) == "new toy");
        d.frame();
        CHECK(r.toyMode());
        CHECK(r.toyShows(d.studio()));
        CHECK_FALSE(r.lockMode());
        CHECK(has(captions(d), "re-roll"));
        // It has something to play at once, all through its first pass.
        const std::vector<Note> notes = heardOn(d, kind);
        for (int64_t bar = 0; bar < 4; ++bar)
            CHECK(std::any_of(notes.begin(), notes.end(), [&](const Note& n) { return n.start / kBar == bar; }));
    }
    // On a clip Select + X still selects its notes, and a pattern is still Select + A.
    d.doc().setFocusTrack(4);
    d.frames(2);
    r.setCursor(d.studio(), 0, 60);
    d.tap(Btn::A);
    d.chord(Btn::Select, Btn::X);
    CHECK(r.toyShelf() < 0);
    CHECK(r.selection().size() == 1);
}

TEST_CASE("toys: a toy is heard, and undo takes it off again") {
    TempDir dir;
    Driver d(dir.path);
    d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean"));
    toRoom(d, Btn::Left, RoomId::Notes);
    layToy(d, 0);
    const int64_t from = d.heardFrames();
    d.tap(Btn::Start);
    d.seconds(2.0);
    d.tap(Btn::Start);
    CHECK(rms(d.audio(), from, d.heardFrames()) > 0.005);
    d.seconds(2.0);
    d.tap(Btn::F2);
    CHECK_FALSE(clipOn(d, 0));
    d.studio().locate(0);
    d.seconds(1.0);
    const int64_t then = d.heardFrames();
    d.tap(Btn::Start);
    d.seconds(1.0);
    CHECK(rms(d.audio(), then, d.heardFrames()) < 0.0005);
    // The room is the roll's again.
    CHECK_FALSE(roll(d).toyMode());
    CHECK(roll(d).page == 0);
}

TEST_CASE("toys: the sticks turn a page's numbers, one undo step a turn, and the D-pad steps the last") {
    TempDir dir;
    Driver d(dir.path);
    toRoom(d, Btn::Left, RoomId::Notes);
    layToy(d, 0);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    d.frame();
    const int page = r.page;
    CHECK(r.model()->text(s, page, 0, 0) == "4 in 16");
    const int depth = d.doc().undoDepth();
    push(d, false, 1.f, 0.f, 30);
    const int turned = clipOn(d, 0)->toy->v[kRingHits];
    CHECK(turned > 5);
    CHECK(turned <= 16);
    CHECK(d.doc().undoDepth() == depth + 1);
    d.tap(Btn::Right);
    CHECK(clipOn(d, 0)->toy->v[kRingHits] == turned + 1);
    d.tap(Btn::Left);
    d.tap(Btn::Left);
    CHECK(clipOn(d, 0)->toy->v[kRingHits] == turned - 1);
    // Never more hits than steps.
    push(d, false, 1.f, 0.f, 200);
    CHECK(clipOn(d, 0)->toy->v[kRingHits] == 16);

    // R2 shows the second row: the steps.
    d.down(Btn::R2);
    d.frame();
    push(d, false, 0.f, -1.f, 20);
    CHECK(clipOn(d, 0)->toy->v[kRingSteps + 1] < 16);
    d.up(Btn::R2);
    d.frame();

    // The pages: L1 and R1, stopping at the ends.
    for (int i = 0; i < 6; ++i) d.tap(Btn::R1);
    CHECK(r.toyPage() == 3);
    CHECK(r.model()->pageName(s, r.page) == "toy");
    CHECK(r.model()->text(s, r.page, 0, 0) == "2 bars");
    push(d, false, 1.f, 0.f, 2);   // blue, a push: the next pass length
    CHECK(toyPassTicks(*clipOn(d, 0)) == 3 * kBar);
    push(d, false, 0.f, 1.f, 2);
    CHECK(r.model()->text(s, r.page, 0, 1) == "1/8");
    // The clip's length, on the second row, a bar a push.
    d.down(Btn::R2);
    d.frame();
    push(d, true, 0.f, 1.f, 2);
    CHECK(clipOn(d, 0)->length == 5 * kBar);
    d.up(Btn::R2);
    d.frame();
    for (int i = 0; i < 6; ++i) d.tap(Btn::L1);
    CHECK(r.toyPage() == 0);
}

TEST_CASE("toys: A re-rolls, X switches vary, Select + A held turns it into the notes it played") {
    TempDir dir;
    Driver d(dir.path);
    toRoom(d, Btn::Left, RoomId::Notes);
    layToy(d, 2);
    NotesRoom& r = roll(d);
    const std::vector<Note> first = heardOn(d, 0);
    const int depth = d.doc().undoDepth();
    d.tap(Btn::A);
    const std::vector<Note> second = heardOn(d, 0);
    CHECK_FALSE(same(first, second));
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK(d.studio().flash == "re-roll");
    d.tap(Btn::F2);
    CHECK(same(heardOn(d, 0), first));

    CHECK_FALSE(clipOn(d, 0)->toy->vary);
    d.tap(Btn::X);
    CHECK(clipOn(d, 0)->toy->vary);
    CHECK(has(captions(d), "vary off"));
    const std::vector<Note> varied = heardOn(d, 0);

    // A tap only says how; the hold does it.
    d.chord(Btn::Select, Btn::A);
    CHECK(isToy(*clipOn(d, 0)));
    d.holdChord(Btn::Select, Btn::A);
    REQUIRE(clipOn(d, 0));
    CHECK_FALSE(isToy(*clipOn(d, 0)));
    CHECK(same(clipOn(d, 0)->notes, varied));
    d.frame();
    CHECK(r.page == 0);
    CHECK(has(captions(d), "note"));
    d.tap(Btn::F2);
    d.frame();
    CHECK(isToy(*clipOn(d, 0)));
    CHECK(r.toyMode());
    d.holdChord(Btn::Select, Btn::B);
    CHECK_FALSE(clipOn(d, 0));
}

TEST_CASE("toys: with no scatter a re-roll changes nothing, and says so") {
    TempDir dir;
    Driver d(dir.path);
    toRoom(d, Btn::Left, RoomId::Notes);
    layToy(d, 0);
    const std::shared_ptr<const Clip> c = clipOn(d, 0);
    REQUIRE(d.doc().commit("exact", setToy(d.doc().arrangement(), c->id, withToyValue(*c->toy, kToyStray, 0), d.doc())));
    d.frame();
    const int depth = d.doc().undoDepth();
    d.tap(Btn::A);
    CHECK(d.doc().undoDepth() == depth);
    CHECK(d.studio().flash.find("exact") != std::string::npos);
}

TEST_CASE("toys: leaving one, coming back, and the moves over it") {
    TempDir dir;
    Driver d(dir.path);
    toRoom(d, Btn::Left, RoomId::Notes);
    NotesRoom& r = roll(d);
    r.setCursor(d.studio(), kBar, 60);
    layToy(d, 1);
    CHECK(r.toyMode());
    d.chord(Btn::Select, Btn::Right);
    CHECK_FALSE(r.toyMode());
    CHECK(r.page == 0);
    CHECK(r.cursorTick() == 5 * kBar);
    // A note beside it goes into a clip of its own.
    d.tap(Btn::A);
    CHECK(clipOn(d, 0, 1)->notes.size() == 1);
    d.tap(Btn::Left);
    d.frame();
    CHECK(r.toyMode());
    d.chord(Btn::Select, Btn::Left);
    CHECK(r.cursorTick() < kBar);
    d.chord(Btn::Select, Btn::R1);   // the next clip
    d.frame();
    CHECK(r.toyMode());

    // L3 has nothing to lock; R3 shows the moves, and a point put there loops with the pass.
    d.tap(Btn::L3);
    CHECK(d.studio().flash.find("no steps") != std::string::npos);
    CHECK(r.toyMode());
    d.tap(Btn::R3);
    CHECK(r.curveMode());
    push(d, false, 0.f, -1.f, 30);
    d.tap(Btn::A);
    REQUIRE(clipOn(d, 0)->lanes.size() == 1);
    CHECK(isToy(*clipOn(d, 0)));
    d.tap(Btn::R3);
    d.frame();
    CHECK(r.toyMode());

    // PLAY: the keys play and write nothing into it.
    d.slider(true);
    d.frames(2);
    CHECK_FALSE(r.stepEntry(d.studio()));
    const int depth = d.doc().undoDepth();
    d.tap(Btn::Down, 10);
    CHECK(d.doc().undoDepth() == depth);
}

TEST_CASE("toys: a toy follows the chord lane, in the sound and in the picture's names") {
    TempDir dir;
    Driver d(dir.path);
    toRoom(d, Btn::Left, RoomId::Notes);
    layToy(d, 1);
    const std::vector<Note> scale = heardOn(d, 0);
    ChordEvent e;
    e.length = 2 * kBar;
    e.chord.degree = 3;
    REQUIRE(d.doc().commit("chord", insertChordEvent(d.doc().arrangement(), e)));
    d.frames(2);
    const std::vector<Note> chord = heardOn(d, 0);
    CHECK_FALSE(same(scale, chord));
    int notes[kMaxChordNotes];
    const int n = chordNotes(e.chord, 0, 0, notes);
    for (const Note& k : chord) {
        bool in = false;
        for (int i = 0; i < n; ++i) in = in || (int(k.pitch) - notes[i]) % 12 == 0;
        if (k.start < 2 * kBar) CHECK(in);
    }
    d.tap(Btn::R1);
    NotesRoom& r = roll(d);
    CHECK(r.model()->text(d.studio(), r.page, 0, 0) == "1 F4");
}

TEST_CASE("toys in TAPE: R2 with A, X, and Y held act on the toy under the playhead, or those selected") {
    TempDir dir;
    Driver d(dir.path);
    toRoom(d, Btn::Left, RoomId::Notes);
    layToy(d, 2);
    d.doc().setFocusTrack(1);
    d.frames(2);
    roll(d).setCursor(d.studio(), 0, 60);
    layToy(d, 0);
    toRoom(d, Btn::Right, RoomId::Tape);
    d.studio().locate(d.studio().frameAtTick(kBar));
    d.frames(2);
    CHECK_FALSE(has(captions(d), "re-roll"));

    const uint32_t seed0 = clipOn(d, 0)->toy->seed, seed1 = clipOn(d, 1)->toy->seed;
    d.down(Btn::R2);
    d.frame();
    CHECK(has(captions(d), "re-roll"));
    d.tap(Btn::A);
    CHECK_FALSE(d.doc().arrangement().loop);   // not the loop button's work
    CHECK(clipOn(d, 1)->toy->seed != seed1);
    CHECK(clipOn(d, 0)->toy->seed == seed0);
    d.tap(Btn::X);
    CHECK(clipOn(d, 1)->toy->vary);
    CHECK(d.doc().arrangement().tracks[1]->clips.size() == 1);   // nor split

    // A selection over both: each is changed, in one step. One varies and one does not: both do.
    d.studio().tapeSel.on = true;
    d.studio().tapeSel.trackFrom = 0;
    d.studio().tapeSel.trackTo = 1;
    d.studio().tapeSel.range = rangeFromTicks(d.doc().arrangement(), 0, kBar);
    int depth = d.doc().undoDepth();
    d.tap(Btn::A);
    CHECK(clipOn(d, 0)->toy->seed != seed0);
    CHECK(d.doc().undoDepth() == depth + 1);
    d.tap(Btn::X);
    CHECK(clipOn(d, 0)->toy->vary);
    CHECK(clipOn(d, 1)->toy->vary);
    d.tap(Btn::X);
    CHECK_FALSE(clipOn(d, 0)->toy->vary);

    const std::vector<Note> heard0 = heardOn(d, 0), heard1 = heardOn(d, 1);
    depth = d.doc().undoDepth();
    d.tap(Btn::Y);
    CHECK(d.doc().undoDepth() == depth);   // a tap only says how
    d.hold(Btn::Y);
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK_FALSE(isToy(*clipOn(d, 0)));
    CHECK_FALSE(isToy(*clipOn(d, 1)));
    CHECK(same(clipOn(d, 0)->notes, heard0));
    CHECK(same(clipOn(d, 1)->notes, heard1));
    // With no toy there the buttons do what they always did.
    d.tap(Btn::A);
    CHECK(d.doc().arrangement().loop);
    d.up(Btn::R2);
    d.frame();
}

TEST_CASE("toys in TAPE: cut, copied, dropped, and printed like any clip") {
    TempDir dir;
    Driver d(dir.path);
    toRoom(d, Btn::Left, RoomId::Notes);
    layToy(d, 0);
    toRoom(d, Btn::Right, RoomId::Tape);
    Studio& s = d.studio();
    s.locate(s.frameAtTick(kBar));
    d.frames(2);
    const std::vector<Note> whole = heardOn(d, 0);
    d.tap(Btn::X);   // split
    REQUIRE(clipOn(d, 0, 1));
    std::vector<Note> halves = heardOn(d, 0, 0);
    for (Note n : heardOn(d, 0, 1)) {
        n.start += int32_t(kBar);
        halves.push_back(n);
    }
    CHECK(halves.size() == whole.size());
    d.chord(Btn::Select, Btn::X);   // join
    CHECK_FALSE(clipOn(d, 0, 1));
    CHECK(same(heardOn(d, 0), whole));

    d.tap(Btn::Y);   // copy
    s.locate(s.frameAtTick(8 * kBar));
    d.frames(2);
    d.chord(Btn::Select, Btn::Y);
    REQUIRE(clipOn(d, 0, 1));
    CHECK(same(heardOn(d, 0, 1), whole));   // no vary: the same wherever it lies

    s.locate(s.frameAtTick(kBar));
    d.frames(2);
    d.hold(Btn::X);   // print
    d.frames(4);
    CHECK(d.doc().arrangement().tracks[0]->regions.size() == 1);
    REQUIRE(d.doc().arrangement().tracks[0]->clips.size() == 1);
    CHECK(clipOn(d, 0)->start == 8 * kBar);
}

TEST_CASE("toys: a print keeps the effects' moves in a clip that is no longer a toy") {
    TempDir dir;
    Driver d(dir.path);
    toRoom(d, Btn::Left, RoomId::Notes);
    layToy(d, 0);
    Clip c = *clipOn(d, 0);
    AutoLane move = newCurve(kSlotFx1, 0, false, "");
    move.points = {{0, 0.1f}, {int32_t(kBar), 0.9f}};
    c.lanes.push_back(move);
    REQUIRE(d.doc().commit("move", replaceClip(d.doc().arrangement(), c.id, c, d.doc())));
    toRoom(d, Btn::Right, RoomId::Tape);
    d.studio().locate(100);
    d.frames(2);
    d.hold(Btn::X);
    d.frames(4);
    REQUIRE(d.doc().arrangement().tracks[0]->regions.size() == 1);
    REQUIRE(clipOn(d, 0));
    CHECK(clipOn(d, 0)->toy == nullptr);
    CHECK(clipOn(d, 0)->notes.empty());
    CHECK(clipOn(d, 0)->lanes.size() == 1);
}

TEST_CASE("toys: recording cuts one like any clip; overdub turns it into notes and adds to them") {
    for (bool overdub : {false, true}) {
        CAPTURE(overdub);
        TempDir dir;
        Driver d(dir.path);
        toRoom(d, Btn::Left, RoomId::Notes);
        layToy(d, 0);
        const std::vector<Note> heard = heardOn(d, 0);
        const uint32_t id = clipOn(d, 0)->id;
        d.studio().prefs.recordMode = overdub ? RecordMode::Overdub : RecordMode::Replace;
        d.studio().locate(0);
        d.slider(true);
        d.frames(2);
        const int depth = d.doc().undoDepth();
        d.tap(Btn::F1);
        REQUIRE(d.core().recorder().on());
        d.frames(40);
        d.tap(Btn::Up, 10);
        d.frames(10);
        d.tap(Btn::F1);
        d.tap(Btn::Start);
        d.frames(4);
        CHECK(d.doc().undoDepth() == depth + 1);
        if (overdub) {
            REQUIRE(d.doc().arrangement().tracks[0]->clips.size() == 1);
            CHECK(clipOn(d, 0)->id == id);
            CHECK_FALSE(isToy(*clipOn(d, 0)));
            CHECK(clipOn(d, 0)->notes.size() == heard.size() + 1);
        } else {
            REQUIRE(clipOn(d, 0, 1));
            CHECK(clipOn(d, 0, 0)->notes.size() == 1);
            CHECK(isToy(*clipOn(d, 0, 1)));
            CHECK(clipOn(d, 0, 1)->start == kBar);
        }
    }
}

TEST_CASE("toys: a saved tape opens with its toys, and they play the same") {
    TempDir dir;
    std::vector<Note> heard;
    {
        Driver d(dir.path);
        toRoom(d, Btn::Left, RoomId::Notes);
        layToy(d, 2);
        d.tap(Btn::X);
        heard = heardOn(d, 0);
        d.studio().host.saveSoon();
        d.seconds(1.0);
    }
    Driver d(dir.path);
    d.frames(4);
    REQUIRE(clipOn(d, 0));
    REQUIRE(isToy(*clipOn(d, 0)));
    CHECK(same(heardOn(d, 0), heard));
}

TEST_CASE("toys: what their pictures cost a frame") {
    TempDir dir;
    Driver d(dir.path);
    toRoom(d, Btn::Left, RoomId::Notes);
    for (int kind = 0; kind < kToyKinds; ++kind) {
        d.doc().setFocusTrack(kind);
        d.frames(2);
        roll(d).setCursor(d.studio(), 0, 60);
        layToy(d, kind);
        const std::shared_ptr<const Clip> c = clipOn(d, kind);
        Toy t = *c->toy;
        if (kind == 1) t = withToyValue(t, kBuoyCount, kToyThings);
        if (kind == 2) t = withToyValue(withToyValue(t, kPoolPebbles, kMaxPebbles), kPoolWalls, kToyThings);
        t.vary = true;
        d.doc().commit("busy", setToy(d.doc().arrangement(), c->id, t, d.doc()));
        d.frames(2);
    }
    d.tap(Btn::Start);
    auto measure = [&d](const char* what) {
        StatCanvas stat;
        d.target = &stat;
        long allocs = 0;
        const int kFrames = 60;
        for (int i = 0; i < kFrames; ++i) {
            d.frame();
            allocs += d.drawAllocs;
        }
        d.target = &d.canvas;
        const double calls = double(stat.total.leanCalls + stat.total.texts) / kFrames;
        MESSAGE(std::string(what) << ": " << calls << " draw calls, " << double(allocs) / kFrames << " allocations a frame");
        CHECK(calls < 400.0);
        CHECK(double(allocs) / kFrames < 12.0);
    };
    for (int kind = 0; kind < kToyKinds; ++kind) {
        d.doc().setFocusTrack(kind);
        d.studio().locate(0);
        d.frames(3);
        REQUIRE(roll(d).toyMode());
        measure(toyKindName(ToyKind(kind)));
    }
    toRoom(d, Btn::Right, RoomId::Tape);
    measure("tape with three toys");
}
