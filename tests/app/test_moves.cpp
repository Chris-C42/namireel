// SPDX-License-Identifier: GPL-3.0-or-later
// Moves (wave 11) through the real app: recorded with F1 from SOUND's sticks and from PLAY's tone
// offset, replacing and overdubbing, placed in time, undone, and played back; and the editor in
// NOTES: points put, dragged, bent, drawn, selected, copied, and cleared, on clips and patterns.
#include <cmath>
#include <vector>

#include "doctest.h"

#include "core/slots.h"
#include "harness.h"
#include "model/automation.h"
#include "model/pattern.h"
#include "ui/rooms/moves.h"
#include "ui/rooms/notes_room.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int32_t kStep = kPPQ / 4;
constexpr int kGreen = 1;   // the page's green cell: paramIndex(0, 0, 1)

// Track 1 (Tide) on the clean machine, in SOUND, with a clip of a bar at the start and the loop on it.
void setUp(Driver& d, bool clip = true, int steps = 0, int bars = 1) {
    d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean"));
    if (clip) {
        Clip c;
        c.length = bars * kBar;
        if (steps > 0) {
            c.loopLength = steps * kStep;
            c.steps = uint8_t(steps);
        }
        Note n;
        n.length = kStep;
        c.notes = {n};
        d.doc().commit("clip", insertClip(d.doc().arrangement(), 0, c, d.doc()));
    }
    d.doc().commit("loop", setLoop(d.doc().arrangement(), true, 0, kBar));
    d.studio().prefs.recordClick = false;
    d.chord(Btn::Menu, Btn::Up);
    REQUIRE(d.core().desk().room() == RoomId::Sound);
    REQUIRE(d.studio().focus() == 0);
    d.studio().locate(0);
    d.frames(3);
}

const Clip& clipOn(Driver& d, size_t i = 0) {
    const TrackLane& lane = *d.doc().arrangement().tracks[0];
    REQUIRE(lane.clips.size() > i);
    return *lane.clips[i];
}

const AutoLane* curveOn(Driver& d, int index, int slot = 0, size_t clip = 0) {
    return findCurve(clipOn(d, clip), slot, index, slotModule(d.doc().project().sounds[0], slot));
}

float ownValue(Driver& d, int index, int slot = 0) { return moduleSlot(d.doc().project().sounds[0], slot).params[size_t(index)]; }

int64_t tickNow(Driver& d) { return d.studio().playheadTick(); }

// Runs until the loop has come round once more.
void nextPass(Driver& d) {
    int64_t was = tickNow(d);
    for (int i = 0; i < 2000; ++i) {
        d.frame();
        const int64_t now = tickNow(d);
        if (now < was) break;
        was = now;
    }
    d.frames(3);
}

void runTo(Driver& d, int64_t tick) {
    for (int i = 0; i < 2000 && tickNow(d) < tick; ++i) d.frame();
}

NotesRoom& notes(Driver& d) { return static_cast<NotesRoom&>(d.core().desk().roomAt(RoomId::Notes)); }

// Into NOTES with the moves showing, the tape stopped, the cursor at the start.
void openMoves(Driver& d) {
    d.chord(Btn::Menu, Btn::Left);
    REQUIRE(d.core().desk().room() == RoomId::Notes);
    d.tap(Btn::R3);
    REQUIRE(notes(d).curveMode());
}

// The white stick until the strip shows this parameter.
void pick(Driver& d, int slot, int index) {
    for (int dir : {1, -1})
        for (int i = 0; i < 200; ++i) {
            const MoveTarget* t = notes(d).curveTarget();
            REQUIRE(t);
            if (t->slot == slot && t->index == index) return;
            d.stick(true, float(dir), 0.f);
            d.frame();
            d.stick(true, 0.f, 0.f);
            d.frame();
        }
    FAIL("no such parameter");
}

}  // namespace

TEST_CASE("moves, replace: a stick in SOUND while F1 records is a move in the clip, and the sound stays as it was") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    const float own = ownValue(d, kGreen);
    const int undo = d.doc().undoDepth();
    d.tap(Btn::F1);
    runTo(d, 1200);
    const int64_t from = tickNow(d);
    const float dir1 = own > 0.5f ? -1.f : 1.f;
    d.stick(false, 0.f, dir1);
    d.frames(20);   // a full push: 1/1.2 of the range a second
    d.stick(false, 0.f, 0.f);
    d.frame();
    const int64_t to = tickNow(d);
    float held = 0.f;
    REQUIRE(d.core().recorder().heldValue(0, 0, kGreen, &held));
    CHECK(held == doctest::Approx(own + dir1 * 20.f / 72.f).epsilon(0.02));
    CHECK(ownValue(d, kGreen) == own);
    CHECK(d.studio().rec.moves.size() == 1);
    nextPass(d);

    const AutoLane* lane = curveOn(d, kGreen);
    REQUIRE(lane);
    CHECK_FALSE(lane->hold);
    CHECK(lane->module == "nami.tide");
    CHECK(lane->points.size() <= 6);   // a steady push is a straight line
    CHECK(laneValueAt(*lane, 0) == doctest::Approx(own).epsilon(0.001));   // before the touch: the sound's own
    CHECK(laneValueAt(*lane, (from + to) / 2) == doctest::Approx((own + held) / 2).epsilon(0.05));
    CHECK(laneValueAt(*lane, to + 100) == doctest::Approx(held).epsilon(0.01));   // where the hand left it, to the end
    CHECK(laneValueAt(*lane, kBar - 1) == doctest::Approx(held).epsilon(0.01));
    CHECK(clipOn(d).notes.size() == 1);
    CHECK(d.doc().undoDepth() == undo + 1);

    // The next pass plays it, and the hand has let go.
    CHECK_FALSE(d.core().recorder().heldValue(0, 0, kGreen, &held));
    float now = -1.f;
    runTo(d, 600);
    REQUIRE(clipValue(d.studio(), 0, 0, kGreen, &now));
    CHECK(now == doctest::Approx(own).epsilon(0.02));
    d.tap(Btn::F1);
    CHECK(d.doc().undoDepth() == undo + 1);   // nothing touched: nothing more laid down
    d.tap(Btn::Start);
    d.tap(Btn::F2);
    CHECK_FALSE(curveOn(d, kGreen));
}

TEST_CASE("moves: a second pass replaces from where it is touched, and overdub only while it moves") {
    for (bool overdub : {false, true}) {
        CAPTURE(overdub);
        TempDir dir;
        Driver d(dir.path);
        setUp(d);
        AutoLane old = newCurve(0, kGreen, false, "nami.tide");
        old.points = {{0, 0.2f}, {int32_t(kBar), 0.6f}};
        d.doc().commit("move", replaceClip(d.doc().arrangement(), clipOn(d).id, withCurve(clipOn(d), old), d.doc()));
        d.studio().prefs.recordMode = overdub ? RecordMode::Overdub : RecordMode::Replace;
        d.tap(Btn::F1);
        runTo(d, 960);
        d.stick(false, 0.f, 1.f);
        d.frames(12);
        d.stick(false, 0.f, 0.f);
        d.frame();
        const int64_t let = tickNow(d);
        runTo(d, let + 960);   // half a second: well past the rest an overdub waits for
        float held = 0.f;
        CHECK(d.core().recorder().heldValue(0, 0, kGreen, &held) == !overdub);
        nextPass(d);
        const AutoLane* lane = curveOn(d, kGreen);
        REQUIRE(lane);
        CHECK(laneValueAt(*lane, 480) == doctest::Approx(0.25f).epsilon(0.02));   // before the touch: as it was
        const float after = laneValueAt(*lane, kBar - 200);
        if (overdub) {
            CHECK(after == doctest::Approx(0.579f).epsilon(0.02));                // the old move is back
            CHECK(laneValueAt(*lane, let - 50) > 0.4f);
        } else {
            CHECK(after == doctest::Approx(0.3f + 12.f / 72.f).epsilon(0.05));    // where the hand left it
        }
        d.tap(Btn::F1);
        d.tap(Btn::Start);
    }
}

TEST_CASE("moves: PLAY's tone offset is recorded with the notes, and springs back") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d, false);
    d.slider(true);
    d.frame();
    const float own = ownValue(d, 0), green = ownValue(d, kGreen);
    d.tap(Btn::F1);
    runTo(d, 480);
    d.down(Btn::Down);
    d.stick(true, 0.f, green > 0.5f ? -1.f : 1.f);
    d.frames(20);
    d.stick(true, 0.f, 0.f);
    d.up(Btn::Down);
    d.frame();
    const int64_t back = tickNow(d);
    nextPass(d);
    d.tap(Btn::F1);
    d.tap(Btn::Start);
    const AutoLane* lane = curveOn(d, kGreen);
    REQUIRE(lane);
    CHECK(clipOn(d).notes.size() == 1);
    CHECK(laneValueAt(*lane, back - 200) == doctest::Approx(green + (green > 0.5f ? -0.35f : 0.35f)).epsilon(0.02));
    CHECK(ownValue(d, kGreen) == green);
    CHECK(ownValue(d, 0) == own);
    CHECK_FALSE(curveOn(d, 0));
}

TEST_CASE("moves: with no clip there one is made, and with no loop the take ends the move") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d, false);
    d.doc().commit("loop", setLoop(d.doc().arrangement(), false, 0, kBar));
    d.studio().locate(d.studio().frameAtTick(kBar));
    d.frames(3);
    d.tap(Btn::F1);
    runTo(d, kBar + 1000);
    d.stick(false, 0.f, ownValue(d, kGreen) > 0.5f ? -0.8f : 0.8f);
    d.frames(30);
    d.stick(false, 0.f, 0.f);
    runTo(d, 2 * kBar + 500);
    d.tap(Btn::F1);
    d.tap(Btn::Start);
    REQUIRE(d.doc().arrangement().tracks[0]->clips.size() == 1);
    CHECK(clipOn(d).start == kBar);
    CHECK(clipOn(d).length == 2 * kBar);
    CHECK(clipOn(d).notes.empty());
    CHECK(curveOn(d, kGreen));
    CHECK(std::string(d.doc().undoLabel()) == "record");
}

TEST_CASE("moves: a selector is recorded as the choices made, and the turn during a count-in begins the take") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.studio().prefs.countIn = 1;
    // Tide's first selector.
    std::vector<MoveTarget> all;
    moveTargets(d.studio(), 0, all);
    int page = -1, hue = -1, row = -1;
    for (const MoveTarget& t : all)
        if (t.slot == 0 && t.selector() && page < 0) {
            page = t.index / 8;
            row = (t.index / 4) % 2;
            hue = t.index % 4;
        }
    REQUIRE(page >= 0);
    for (int i = 0; i < page; ++i) d.tap(Btn::R1);
    if (row == 1) d.tap(Btn::R2);
    const int index = paramIndex(page, row, hue);
    d.tap(Btn::F1);
    d.frames(10);
    CHECK(d.core().recorder().counting());
    // A push during the count: the take starts on the new choice.
    const float push = ownValue(d, index) > 0.5f ? -1.f : 1.f;
    auto nudge = [&] {
        d.stick(hue >= 2, hue % 2 == 0 ? push : 0.f, hue % 2 == 1 ? push : 0.f);
        d.frame();
        d.stick(hue >= 2, 0.f, 0.f);
        d.frame();
    };
    nudge();
    for (int i = 0; i < 400 && d.core().recorder().counting(); ++i) d.frame();
    nextPass(d);
    d.tap(Btn::F1);
    d.tap(Btn::Start);
    const AutoLane* lane = curveOn(d, index);
    REQUIRE(lane);
    CHECK(lane->hold);
    CHECK(laneValueAt(*lane, 0) != ownValue(d, index));
    CHECK(lane->points.front().tick == 0);
}

TEST_CASE("moves: a choice made in the middle of the loop leaves the first half as it was") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    std::vector<MoveTarget> all;
    moveTargets(d.studio(), 0, all);
    int index = -1;
    for (const MoveTarget& t : all)
        if (t.slot == 0 && t.selector() && index < 0) index = t.index;
    REQUIRE(index >= 0);
    const float own = ownValue(d, index), other = own > 0.5f ? 0.f : 1.f;
    d.tap(Btn::F1);
    runTo(d, 1920);
    d.core().recorder().moveParam(d.studio(), 0, index, other, true, false);
    nextPass(d);
    d.tap(Btn::F1);
    d.tap(Btn::Start);
    const AutoLane* lane = curveOn(d, index);
    REQUIRE(lane);
    CHECK(laneValueAt(*lane, 1500) == own);
    CHECK(laneValueAt(*lane, 2200) == other);
}

TEST_CASE("moves: notes played over them in a later pass replace the old notes and keep the moves") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.tap(Btn::F1);
    runTo(d, 960);
    d.stick(false, 0.f, ownValue(d, kGreen) > 0.5f ? -1.f : 1.f);
    d.frames(20);
    d.stick(false, 0.f, 0.f);
    nextPass(d);
    const AutoLane first = *curveOn(d, kGreen);
    d.slider(true);
    runTo(d, 1920);
    d.down(Btn::Up);
    d.frames(10);
    d.up(Btn::Up);
    nextPass(d);
    d.tap(Btn::F1);
    d.tap(Btn::Start);
    REQUIRE(d.doc().arrangement().tracks[0]->clips.size() == 1);
    REQUIRE(clipOn(d).notes.size() == 1);
    CHECK(clipOn(d).notes[0].start > 1500);   // the new note, the old one gone as replace does
    REQUIRE(curveOn(d, kGreen));
    for (int t = 0; t < kBar; t += 100) CHECK(laneValueAt(*curveOn(d, kGreen), t) == doctest::Approx(laneValueAt(first, t)).epsilon(0.01));
}

TEST_CASE("moves: a stick still pushed when F1 stops leaves the sound alone until it is let go") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    const float own = ownValue(d, kGreen), push = own > 0.5f ? -1.f : 1.f;
    d.tap(Btn::F1);
    runTo(d, 960);
    d.stick(false, 0.f, push);
    d.frames(10);
    d.tap(Btn::F1);
    d.frames(20);
    CHECK(curveOn(d, kGreen));
    CHECK(ownValue(d, kGreen) == own);
    d.stick(false, 0.f, 0.f);
    d.frames(2);
    d.stick(false, 0.f, push);
    d.frames(10);
    CHECK(ownValue(d, kGreen) != own);
}

TEST_CASE("moves: a knob turned without F1 is the sound's, move or no move") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    AutoLane old = newCurve(0, kGreen, false, "nami.tide");
    old.points = {{0, 0.5f}};
    d.doc().commit("move", replaceClip(d.doc().arrangement(), clipOn(d).id, withCurve(clipOn(d), old), d.doc()));
    const float own = ownValue(d, kGreen);
    d.tap(Btn::Start);
    d.frames(10);
    d.stick(false, 0.f, own > 0.5f ? -1.f : 1.f);
    d.frames(10);
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(ownValue(d, kGreen) != own);
    CHECK(curveOn(d, kGreen)->points.size() == 1);
    float now = 0.f;
    REQUIRE(playedValue(d.studio(), 0, 0, kGreen, &now));
    CHECK(now == 0.5f);
}

// ---- the editor ----

TEST_CASE("the move editor: points are put, dragged, bent, and deleted, one undo step each") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    openMoves(d);
    pick(d, 0, kGreen);
    NotesRoom& n = notes(d);
    const float own = ownValue(d, kGreen);
    CHECK(n.cursorTick() == 0);
    CHECK(n.cursorHeight() == doctest::Approx(own));

    // A puts a point where the cursor stands; held, it is dragged up and on.
    const int undo = d.doc().undoDepth();
    d.tap(Btn::A);
    REQUIRE(curveOn(d, kGreen));
    CHECK(curveOn(d, kGreen)->points.size() == 1);
    for (int i = 0; i < 4; ++i) d.tap(Btn::Right);
    CHECK(n.cursorTick() == 4 * kStep);
    d.down(Btn::A);
    d.frame();
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    d.tap(Btn::Right);
    d.up(Btn::A);
    d.frame();
    CHECK(d.doc().undoDepth() == undo + 2);
    REQUIRE(curveOn(d, kGreen)->points.size() == 2);
    CHECK(curveOn(d, kGreen)->points[1].tick == 5 * kStep);
    CHECK(curveOn(d, kGreen)->points[1].value == doctest::Approx(own - 0.1f));
    CHECK(n.cursorPoint(d.studio()) == 1);

    // Along the curve the cursor rides it; orange where there is no point bends it with a new one.
    d.tap(Btn::Left);
    d.tap(Btn::Left);
    CHECK(n.cursorHeight() == doctest::Approx(own - 0.06f).epsilon(0.02));
    CHECK(n.cursorPoint(d.studio()) == -1);
    d.stick(true, 0.f, 1.f);
    d.frames(10);
    d.stick(true, 0.f, 0.f);
    d.frame();
    CHECK(d.doc().undoDepth() == undo + 3);
    REQUIRE(curveOn(d, kGreen)->points.size() == 3);
    CHECK(curveOn(d, kGreen)->points[1].tick == 3 * kStep);
    CHECK(curveOn(d, kGreen)->points[1].value > own - 0.03f);

    d.tap(Btn::B);
    CHECK(curveOn(d, kGreen)->points.size() == 2);
    d.tap(Btn::F2);
    CHECK(curveOn(d, kGreen)->points.size() == 3);
    // Held Select + B takes the whole move.
    d.chord(Btn::Select, Btn::B);
    CHECK(curveOn(d, kGreen));
    d.holdChord(Btn::Select, Btn::B);
    CHECK_FALSE(curveOn(d, kGreen));
    CHECK(clipOn(d).notes.size() == 1);
    // R3 goes back to the notes.
    d.tap(Btn::R3);
    CHECK_FALSE(n.curveMode());
    CHECK(d.doc().project().sounds[0].instrument.params[kGreen] == own);
}

TEST_CASE("the move editor: X draws along the cursor's way, and a copied stretch is pasted after itself") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d, true, 0, 2);
    openMoves(d);
    pick(d, 0, kGreen);
    NotesRoom& n = notes(d);
    const int undo = d.doc().undoDepth();
    // Up eight presses while going right eight steps: a ramp.
    d.down(Btn::X);
    d.frame();
    const float from = n.cursorHeight();
    const bool rise = from < 0.5f;
    for (int i = 0; i < 8; ++i) {
        d.tap(Btn::Right);
        d.tap(rise ? Btn::Up : Btn::Down);
    }
    d.up(Btn::X);
    d.frame();
    CHECK(d.doc().undoDepth() == undo + 1);
    const AutoLane* lane = curveOn(d, kGreen);
    REQUIRE(lane);
    const float to = from + (rise ? 0.4f : -0.4f);
    CHECK(laneValueAt(*lane, 0) == doctest::Approx(from));
    CHECK(laneValueAt(*lane, 4 * kStep) == doctest::Approx((from + to) / 2));
    CHECK(laneValueAt(*lane, 8 * kStep) == doctest::Approx(to));
    CHECK(lane->points.size() <= 3);   // straight: the columns between are not kept

    // Steps 1 to 8 selected, copied, and pasted twice.
    for (int i = 0; i < 8; ++i) d.tap(Btn::Left);
    d.down(Btn::Select);
    for (int i = 0; i < 7; ++i) d.tap(Btn::Right);
    d.up(Btn::Select);
    d.frame();
    CHECK(n.curveSelected());
    d.tap(Btn::Y);
    d.tap(Btn::Right);
    CHECK(n.cursorTick() == 8 * kStep);
    d.chord(Btn::Select, Btn::Y);
    CHECK(n.cursorTick() == 16 * kStep);
    d.chord(Btn::Select, Btn::Y);
    lane = curveOn(d, kGreen);
    for (int bar = 0; bar < 3; ++bar) {
        CHECK(laneValueAt(*lane, bar * 8 * kStep) == doctest::Approx(from));
        CHECK(laneValueAt(*lane, bar * 8 * kStep + 4 * kStep) == doctest::Approx((from + to) / 2));
    }
    // The selection turned as one, and kept inside the range.
    d.stick(true, 0.f, rise ? 1.f : -1.f);
    d.frames(120);
    d.stick(true, 0.f, 0.f);
    d.frame();
    for (const AutoPoint& p : curveOn(d, kGreen)->points) CHECK((p.value >= 0.f && p.value <= 1.f));
    CHECK(laneValueAt(*curveOn(d, kGreen), 4 * kStep) == doctest::Approx((from + to) / 2));
}

TEST_CASE("the move editor: on a pattern it is the loop's, beside the locks; on empty tape it makes a clip") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d, true, 16, 4);
    openMoves(d);
    pick(d, 0, kGreen);
    NotesRoom& n = notes(d);
    d.tap(Btn::A);
    for (int i = 0; i < 15; ++i) d.tap(Btn::Right);
    d.down(Btn::A);
    d.frame();
    for (int i = 0; i < 4; ++i) d.tap(Btn::Down);
    d.up(Btn::A);
    d.frame();
    CHECK(clipOn(d).steps == 16);
    CHECK(curveOn(d, kGreen)->points.size() == 2);
    // L3 changes over to the locks, R3 back.
    d.tap(Btn::L3);
    CHECK(n.lockMode());
    CHECK_FALSE(n.curveMode());
    d.tap(Btn::R3);
    CHECK(n.curveMode());
    CHECK(n.curveTarget()->index == kGreen);   // the same parameter as before

    // Past the clip there is nothing: A makes a bar there, as a note would.
    n.setCursor(d.studio(), 6 * kBar, 60);
    d.frame();
    d.tap(Btn::A);
    REQUIRE(d.doc().arrangement().tracks[0]->clips.size() == 2);
    CHECK(clipOn(d, 1).start == 6 * kBar);
    CHECK(clipOn(d, 1).length == kBar);
    CHECK(clipOn(d, 1).notes.empty());
    CHECK(curveCount(clipOn(d, 1)) == 1);
    d.tap(Btn::F2);
    CHECK(d.doc().arrangement().tracks[0]->clips.size() == 1);
}

TEST_CASE("the move editor: recording from its value stick, and the picture allocates nothing") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    openMoves(d);
    pick(d, 0, kGreen);
    d.tap(Btn::F1);
    d.frames(20);
    d.stick(true, 0.f, ownValue(d, kGreen) > 0.5f ? -1.f : 1.f);
    d.frames(15);
    d.stick(true, 0.f, 0.f);
    nextPass(d);
    d.tap(Btn::F1);
    d.tap(Btn::Start);
    CHECK(curveOn(d, kGreen));
    d.frames(200);   // messages gone, vectors grown
    CHECK(d.drawAllocs == 0);
    d.chord(Btn::Menu, Btn::Up);
    d.frames(200);
    CHECK(d.drawAllocs == 0);
}

TEST_CASE("moves: a print keeps the effects' moves over the audio, and takes the instrument's into it") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Sound snd = d.doc().project().sounds[0];
    REQUIRE(!snd.fx[0].id.empty());
    AutoLane inst = newCurve(0, kGreen, false, "nami.tide"), fx = newCurve(1, 0, false, snd.fx[0].id);
    inst.points = {{0, 0.3f}, {int32_t(kBar), 0.8f}};
    fx.points = {{0, 0.1f}, {int32_t(kBar), 0.9f}};
    d.doc().commit("move", replaceClip(d.doc().arrangement(), clipOn(d).id, withCurve(withCurve(clipOn(d), inst), fx), d.doc()));
    d.core().printClip(clipOn(d).id);
    d.frames(5);
    REQUIRE(d.doc().arrangement().tracks[0]->regions.size() == 1);
    CHECK(clipOn(d).notes.empty());
    CHECK(curveCount(clipOn(d)) == 1);
    CHECK(curveOn(d, 0, 1));
    d.tap(Btn::F2);
    CHECK(d.doc().arrangement().tracks[0]->regions.empty());
    CHECK(curveCount(clipOn(d)) == 2);
}
