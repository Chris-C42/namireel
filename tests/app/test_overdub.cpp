// SPDX-License-Identifier: GPL-3.0-or-later
// The record mode (wave 7): replace or overdub in the system sheet, kept with the player's
// preferences; overdub adds what is played into the clip already there; Select + F1 records one
// take the other way; the record light wears a plus in overdub; and a Select + F1 never lets go
// of a selection it was pressed over.
#include <string>
#include <vector>

#include "doctest.h"

#include "harness.h"
#include "ui/kit/chrome.h"
#include "ui/rooms/notes_room.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;

// A fresh tape on the clean machine, focused on track 2, in the TAPE room, with a two-bar clip
// from the start holding a note in each bar.
void setUp(Driver& d) {
    d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean"));
    d.chord(Btn::Menu, Btn::R1);
    d.chord(Btn::Menu, Btn::Right);
    REQUIRE(d.core().desk().room() == RoomId::Tape);
    Clip c;
    c.start = 0;
    c.length = 2 * kBar;
    Note n;
    n.start = 0;
    n.length = 240;
    n.pitch = 48;
    c.notes.push_back(n);
    n.start = int32_t(kBar);
    c.notes.push_back(n);
    REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), 1, c, d.doc())));
    d.frame();
}

const Clip* clipOn(Driver& d, int track, size_t i = 0) {
    const TrackLane& lane = *d.doc().arrangement().tracks[(size_t)track];
    return i < lane.clips.size() ? lane.clips[i].get() : nullptr;
}

// Records from the start of the tape: F1 (or Select + F1), a key in the first bar, F1 to stop.
void recordOneNote(Driver& d, bool otherMode) {
    d.studio().locate(0);
    d.frames(2);
    d.slider(true);
    d.frame();
    if (otherMode) d.chord(Btn::Select, Btn::F1);
    else d.tap(Btn::F1);
    REQUIRE(d.core().recorder().on());
    d.frames(40);
    d.tap(Btn::Up, 10);
    d.frames(10);
    d.tap(Btn::F1);
    REQUIRE_FALSE(d.core().recorder().on());
    d.tap(Btn::Start);
    d.slider(false);
    d.frames(2);
}

std::vector<std::string> captions(Driver& d) {
    std::vector<kit::Hint> hints;
    d.core().desk().hints(hints);
    std::vector<std::string> out;
    for (const kit::Hint& h : hints) out.push_back(h.keys[0].name + " " + h.caption);
    return out;
}

bool has(const std::vector<std::string>& list, const std::string& what) {
    for (const std::string& s : list)
        if (s == what) return true;
    return false;
}

}  // namespace

TEST_CASE("record mode: the system sheet's record row is replace or overdub, the player's, and kept") {
    TempDir dir;
    {
        Driver d(dir.path);
        Desk& desk = d.core().desk();
        CHECK(d.studio().prefs.recordMode == RecordMode::Replace);
        CHECK_FALSE(desk.statusInfo().overdub);
        const int depth = d.doc().undoDepth();
        d.tap(Btn::Menu);
        REQUIRE(desk.sheetOpen());
        REQUIRE(d.app().selectSheetRow("record"));
        REQUIRE(desk.sheet().selected() == SystemSheet::kRecMode);
        // It sits with the recording options, right after rec click.
        CHECK(SystemSheet::kRecMode == SystemSheet::kRecClick + 1);
        d.tap(Btn::Right);
        CHECK(d.studio().prefs.recordMode == RecordMode::Overdub);
        CHECK(desk.statusInfo().overdub);   // the record light's plus
        d.tap(Btn::Left);
        CHECK(d.studio().prefs.recordMode == RecordMode::Replace);
        d.tap(Btn::Right);
        d.tap(Btn::Menu);
        CHECK(d.doc().undoDepth() == depth);   // not a step of the tape
        CHECK_FALSE(d.core().dirty());
        d.destroy();
    }
    // The next session starts in overdub.
    Driver again(dir.path);
    CHECK(again.studio().prefs.recordMode == RecordMode::Overdub);
    CHECK(again.core().desk().statusInfo().overdub);
}

TEST_CASE("record mode: the plus by the record light, drawn, and in the record colour while recording") {
    kit::StatusInfo st;
    st.tape = "reef wave";
    StatCanvas plain, plus, recording;
    kit::drawStatus(plain, st);
    st.overdub = true;
    kit::drawStatus(plus, st);
    st.transport = 2;
    kit::drawStatus(recording, st);
    CHECK(plus.total.strokes == plain.total.strokes + 1);
    CHECK(recording.total.strokes == plus.total.strokes);
    CHECK(plus.total.leanCalls == plain.total.leanCalls + 1);   // one draw call
}

TEST_CASE("record mode: overdub adds the take into the clip there; replace cuts its bar") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    const uint32_t id = clipOn(d, 1)->id;

    d.studio().prefs.recordMode = RecordMode::Overdub;
    recordOneNote(d, false);
    const Clip* c = clipOn(d, 1);
    REQUIRE(c);
    CHECK(c->id == id);
    CHECK(c->start == 0);
    CHECK(c->length == 2 * kBar);
    CHECK(c->notes.size() == 3u);   // both old notes kept, the new one added
    CHECK(clipOn(d, 1, 1) == nullptr);
    CHECK(std::string(d.doc().undoLabel()) == "record");

    // Replace, as wave 6 has it: the take is a clip of its own over bar 1, cutting the old one.
    d.tap(Btn::F2);
    REQUIRE(clipOn(d, 1)->notes.size() == 2u);
    d.studio().prefs.recordMode = RecordMode::Replace;
    recordOneNote(d, false);
    REQUIRE(clipOn(d, 1, 1));
    CHECK(clipOn(d, 1)->length == kBar);
    CHECK(clipOn(d, 1)->notes.size() == 1u);    // the take: only what was played
    CHECK(clipOn(d, 1, 1)->notes.size() == 1u); // the old clip's second bar
}

TEST_CASE("record mode: Select + F1 records one take the other way, and the next F1 is as set") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Desk& desk = d.core().desk();
    REQUIRE(d.studio().prefs.recordMode == RecordMode::Replace);

    // While Select is held the hint bar says what F1 would do.
    d.down(Btn::Select);
    d.frame();
    CHECK(has(captions(d), "F1 overdub"));
    d.up(Btn::Select);
    d.frame();
    CHECK(has(captions(d), "F1 rec"));

    // Select + F1: an overdub, though the setting is replace; the light wears its plus meanwhile.
    d.studio().locate(0);
    d.frames(2);
    d.slider(true);
    d.frame();
    d.chord(Btn::Select, Btn::F1);
    REQUIRE(d.core().recorder().on());
    CHECK(d.core().recorder().mode(d.studio()) == RecordMode::Overdub);
    CHECK(d.studio().rec.overdub);
    CHECK(desk.statusInfo().overdub);
    CHECK(desk.statusInfo().transport == 2);
    d.frames(40);
    d.tap(Btn::Up, 10);
    d.frames(10);
    d.chord(Btn::Select, Btn::F1);   // Select + F1 while recording just stops
    CHECK_FALSE(d.core().recorder().on());
    d.tap(Btn::Start);
    d.slider(false);
    d.frames(2);
    CHECK(clipOn(d, 1)->notes.size() == 3u);
    CHECK(clipOn(d, 1, 1) == nullptr);
    CHECK(d.studio().prefs.recordMode == RecordMode::Replace);   // the setting is as it was
    CHECK_FALSE(desk.statusInfo().overdub);

    // The next take, plain F1: replace.
    recordOneNote(d, false);
    CHECK(clipOn(d, 1, 1) != nullptr);

    // And the other way round: with the setting at overdub, Select + F1 replaces.
    d.tap(Btn::F2);
    d.studio().prefs.recordMode = RecordMode::Overdub;
    d.down(Btn::Select);
    d.frame();
    CHECK(has(captions(d), "F1 replace"));
    d.up(Btn::Select);
    d.frame();
    recordOneNote(d, true);
    CHECK(clipOn(d, 1, 1) != nullptr);   // cut: a take of its own
}

TEST_CASE("record mode: Select + F1 in TAPE punches into the selection the other way, and keeps it") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    s.locate(s.frameAtTick(kBar));
    d.frames(2);
    // A selection over bar 2 (the D-pad steps a bar at the room's zoom).
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(s.tapeSel.on);
    // Select + F1, quick, with nothing moved: not a tap of Select, so the selection stays.
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::F1);
    d.up(Btn::Select);
    d.frame();
    CHECK(s.tapeSel.on);
    REQUIRE(d.core().recorder().on());
    CHECK(s.rec.punch);
    CHECK(s.rec.overdub);
    d.tap(Btn::F1);
    d.tap(Btn::Start);
    d.frames(2);
    CHECK(s.tapeSel.on);
    // And Select + F2 (redo) is not a tap either.
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::F2);
    d.up(Btn::Select);
    d.frame();
    CHECK(s.tapeSel.on);
}

TEST_CASE("record mode: Select + F1 in NOTES leaves the notes selected") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.chord(Btn::Menu, Btn::Left);
    REQUIRE(d.core().desk().room() == RoomId::Notes);
    NotesRoom& r = static_cast<NotesRoom&>(d.core().desk().roomAt(RoomId::Notes));
    r.setCursor(d.studio(), 0, 48);
    d.chord(Btn::Select, Btn::X);   // every note of the clip
    REQUIRE(r.selection().size() == 2u);
    d.chord(Btn::Select, Btn::F1);
    REQUIRE(d.core().recorder().on());
    d.frames(5);
    d.tap(Btn::F1);
    d.tap(Btn::Start);
    d.frames(2);
    CHECK(r.selection().size() == 2u);
}
