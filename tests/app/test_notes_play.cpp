// SPDX-License-Identifier: GPL-3.0-or-later
// The NOTES room with the slider at PLAY: step entry on a synth (notes, chords, rests, ties),
// and the drum grid, which is the piano roll with the sixteen pads for rows: in EDIT, and in
// PLAY, where the pads enter hits step by step as the keys enter notes.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "doctest.h"

#include "core/slots.h"
#include "fake_drum.h"
#include "harness.h"
#include "ui/rooms/notes_room.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int64_t kStep = kPPQ / 4;

NotesRoom& roll(Driver& d) { return static_cast<NotesRoom&>(d.core().desk().roomAt(RoomId::Notes)); }

void toNotes(Driver& d) {
    d.chord(Btn::Menu, Btn::Left);
    REQUIRE(d.core().desk().room() == RoomId::Notes);
}

std::string notesOn(Driver& d, int track) {
    // In order of start, then pitch: within one start a clip keeps notes in the order they came.
    std::vector<Note> all;
    for (const auto& c : d.doc().arrangement().tracks[(size_t)track]->clips) {
        for (Note n : c->notes) {
            n.start = int32_t(c->start + n.start);
            all.push_back(n);
        }
    }
    std::sort(all.begin(), all.end(), [](const Note& a, const Note& b) {
        return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
    });
    std::string s;
    for (const Note& n : all) {
        if (!s.empty()) s += " ";
        s += std::to_string(n.start) + "+" + std::to_string(n.length) + "@" + std::to_string(int(n.pitch));
    }
    return s;
}

int velocityAt(Driver& d, int track, int64_t tick, int pitch) {
    NoteRef r;
    r.tick = tick;
    r.pitch = pitch;
    const NoteHit hit = noteAt(d.doc().arrangement(), track, r);
    return hit ? hit.note().velocity : -1;
}

// Gives a track the stand-in drum module, straight into the document.
void makeDrumTrack(Driver& d, int track) {
    const ModuleInfo* info = d.core().registry().find("test.drum");
    REQUIRE(info);
    ModuleState m;
    m.id = info->id;
    defaultParams(*info, m.params.data());
    d.doc().setModule(track, kSlotInstrument, m);
    d.frames(2);
}

std::vector<std::string> captions(Driver& d) {
    std::vector<kit::Hint> hints;
    d.core().desk().hints(hints);
    std::vector<std::string> out;
    for (const kit::Hint& h : hints) out.push_back(h.caption);
    return out;
}

bool has(const std::vector<std::string>& list, const char* what) {
    for (const std::string& s : list)
        if (s == what) return true;
    return false;
}

// One push of the left stick, as a step: out past the threshold and back.
void flickStick(Driver& d, float x, float y) {
    d.stick(false, x, y);
    d.frame();
    d.stick(false, 0.f, 0.f);
    d.frame();
}

}  // namespace

TEST_CASE("step entry: with the tape stopped and the slider at PLAY, each key is written at the cursor") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::R1);   // track 2: no effects
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    CHECK_FALSE(r.stepEntry(s));   // EDIT
    d.slider(true);
    d.frame();
    REQUIRE(r.stepEntry(s));
    CHECK(has(captions(d), "tie"));
    CHECK(has(captions(d), "rest"));
    CHECK(has(captions(d), "octave"));

    // A key sounds, is written at the cursor one step long, and the cursor moves on.
    const int64_t t0 = d.heardFrames();
    d.tap(Btn::Down, 6);           // C4
    CHECK(notesOn(d, 1) == "0+240@60");
    CHECK(velocityAt(d, 1, 0, 60) == 100);
    CHECK(r.cursorTick() == kStep);
    CHECK(r.cursorPitch() == 60);
    CHECK(std::string(doc.undoLabel()) == "step entry");
    CHECK(doc.undoDepth() == 1);
    CHECK(rms(d.audio(), t0, t0 + 4800) > 0.01);
    d.tap(Btn::Up);                // E4
    CHECK(notesOn(d, 1) == "0+240@60 240+240@64");
    CHECK(r.cursorTick() == 2 * kStep);

    // Keys held together are a chord on one step, and one undo step.
    d.down(Btn::Down);
    d.frame();
    d.down(Btn::Up);
    d.frame();
    d.down(Btn::B);                // G4
    d.frames(3);
    CHECK(r.cursorTick() == 2 * kStep);   // not until the last key is let go
    d.up(Btn::Down);
    d.frame();
    d.up(Btn::Up);
    d.frame();
    CHECK(r.cursorTick() == 2 * kStep);
    d.up(Btn::B);
    d.frame();
    CHECK(r.cursorTick() == 3 * kStep);
    CHECK(notesOn(d, 1) == "0+240@60 240+240@64 480+240@60 480+240@64 480+240@67");
    CHECK(doc.undoDepth() == 3);
    d.tap(Btn::F2);
    CHECK(notesOn(d, 1) == "0+240@60 240+240@64");
    d.chord(Btn::Select, Btn::F2);
    CHECK(notesOn(d, 1) == "0+240@60 240+240@64 480+240@60 480+240@64 480+240@67");

    // A rest is a step with nothing in it: the left stick, right. Left goes back.
    flickStick(d, 1.f, 0.f);
    CHECK(r.cursorTick() == 4 * kStep);
    flickStick(d, 1.f, 0.f);
    CHECK(r.cursorTick() == 5 * kStep);
    flickStick(d, -1.f, 0.f);
    CHECK(r.cursorTick() == 4 * kStep);
    CHECK(doc.undoDepth() == 3);
    d.stick(false, 1.f, 0.f);      // held, it repeats every quarter second
    d.frames(32);
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(r.cursorTick() == 7 * kStep);
    CHECK(s.playheadTick() == 7 * kStep);   // the stopped tape follows

    // L2 ties: the last step's note is held through the cursor's step, and the cursor moves on.
    d.tap(Btn::Y, 4);              // A4 at step 7
    CHECK(notesOn(d, 1).find("1680+240@69") != std::string::npos);
    CHECK(r.cursorTick() == 8 * kStep);
    d.tap(Btn::L2);
    CHECK(notesOn(d, 1).find("1680+480@69") != std::string::npos);
    CHECK(r.cursorTick() == 9 * kStep);
    CHECK(std::string(doc.undoLabel()) == "tie");
    d.tap(Btn::L2);
    CHECK(notesOn(d, 1).find("1680+720@69") != std::string::npos);
    CHECK(r.cursorTick() == 10 * kStep);
    CHECK_FALSE(d.core().desk().keys().sustain());   // L2 did not sustain
    d.tap(Btn::F2);
    CHECK(notesOn(d, 1).find("1680+480@69") != std::string::npos);

    // The shoulders are the octave as usual.
    d.tap(Btn::R1);
    CHECK(doc.project().sounds[1].octave == 1);
    d.tap(Btn::Down);              // C5
    CHECK(notesOn(d, 1).find("2400+240@72") != std::string::npos);
    CHECK(r.cursorPitch() == 72);
    d.tap(Btn::L1);

    // The current length and velocity are used: set them in EDIT (R2 borrows it), then step on.
    d.down(Btn::R2);
    d.frame();
    REQUIRE_FALSE(s.play);
    d.stick(true, 1.f, 0.f);
    d.frames(10);                  // white: one step longer
    d.stick(true, 0.f, -1.f);
    d.frames(15);                  // orange: twenty softer
    d.stick(true, 0.f, 0.f);
    d.up(Btn::R2);
    d.frame();
    REQUIRE(r.stepEntry(s));
    CHECK(r.pendingLength(s) == 2 * kStep);
    CHECK(r.pendingVelocity() == 80);
    const int64_t at = r.cursorTick();
    d.tap(Btn::Left);              // D4
    NoteRef ref;
    ref.tick = at;
    ref.pitch = 62;
    REQUIRE(noteAt(doc.arrangement(), 1, ref));
    CHECK(noteAt(doc.arrangement(), 1, ref).note().length == 2 * kStep);
    CHECK(noteAt(doc.arrangement(), 1, ref).note().velocity == 80);
    CHECK(r.cursorTick() == at + kStep);   // still one step on

    // With the tape running the keys play and write nothing: recording is the recorder's.
    const std::string before = notesOn(d, 1);
    const int depth = doc.undoDepth();
    d.tap(Btn::Start);
    d.frames(10);
    REQUIRE_FALSE(r.stepEntry(s));
    CHECK_FALSE(has(captions(d), "tie"));
    const int64_t cursor = r.cursorTick();
    const int64_t t1 = d.heardFrames();
    d.tap(Btn::X, 8);
    CHECK(rms(d.audio(), t1, d.heardFrames()) > 0.01);
    CHECK(notesOn(d, 1) == before);
    CHECK(doc.undoDepth() == depth);
    CHECK(r.cursorTick() == cursor);
    d.down(Btn::L2);               // and L2 sustains again
    d.frame();
    CHECK(d.core().desk().keys().sustain());
    d.up(Btn::L2);
    d.tap(Btn::Start);
    d.frames(3);

    // Borrowed PLAY (L2 held in EDIT) only plays; it takes the slider to step notes in.
    d.slider(false);
    d.frame();
    d.down(Btn::L2);
    d.frame();
    REQUIRE(s.play);
    CHECK_FALSE(r.stepEntry(s));
    d.tap(Btn::Down);
    d.up(Btn::L2);
    d.frame();
    CHECK(notesOn(d, 1) == before);
}

TEST_CASE("step entry: stepping past the end of a clip makes it grow, and a tie with nothing entered says so") {
    TempDir dir;
    Driver d(dir.path);
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    d.slider(true);
    d.frame();
    d.tap(Btn::L2);
    CHECK(s.flash == "nothing to tie yet");
    CHECK(r.cursorTick() == 0);

    r.setCursor(s, kBar - kStep, 60);
    d.tap(Btn::Down);
    d.tap(Btn::Up);                // the first step of the next bar: the same clip, a bar longer
    REQUIRE(d.doc().arrangement().tracks[0]->clips.size() == 1);
    CHECK(d.doc().arrangement().tracks[0]->clips[0]->start == 0);
    CHECK(d.doc().arrangement().tracks[0]->clips[0]->length == 2 * kBar);
    CHECK(notesOn(d, 0) == "3600+240@60 3840+240@64");
    CHECK(r.viewStart() == 0);
    for (int i = 0; i < 16; ++i) d.tap(Btn::B);
    CHECK(r.viewStart() == kBar);   // the view went along
    REQUIRE(d.doc().arrangement().tracks[0]->clips.size() == 1);
    CHECK(d.doc().arrangement().tracks[0]->clips[0]->length == 3 * kBar);
}

TEST_CASE("drum grid, EDIT: the piano roll with the pads for rows, named by the module; hits have lengths") {
    TempDir dir;
    Driver d(dir.path);
    addFakes(d);
    makeDrumTrack(d, 1);
    d.chord(Btn::Menu, Btn::R1);
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    REQUIRE(r.drumGrid(s));
    CHECK(r.rowMap(s).kind() == RowMap::Pads);
    CHECK(r.cursorPitch() == 36);
    PageModel* m = r.model();
    CHECK(std::string(m->cell(s, 0, 0, 0).name) == "time");
    CHECK(std::string(m->cell(s, 0, 0, 1).name) == "pad");
    CHECK(std::string(m->cell(s, 0, 0, 2).name) == "length");   // a hit has a length, as a note has
    CHECK(std::string(m->cell(s, 0, 0, 3).name) == "velocity");
    CHECK(m->cell(s, 0, 1, 1).name == nullptr);                 // and the rows are always the pads

    // Rows are named by the drum module: the pad's number and its name, or the number alone.
    CHECK(m->text(s, 0, 0, 1) == "1 boom");
    CHECK(r.rowName(s, 36) == "1 boom");
    CHECK(r.rowName(s, 37) == "2 tss");
    CHECK(r.rowName(s, 44) == "9");
    // The names follow the module's settings, as a kit would.
    doc.setParam(1, kSlotInstrument, 1, 0.8f);
    d.frame();
    CHECK(r.rowName(s, 36) == "1 bap");

    // A puts a hit at the cursor, one step long, and it is heard.
    FakeDrum::clearHits();
    d.tap(Btn::A);
    CHECK(notesOn(d, 1) == "0+240@36");
    CHECK(std::string(doc.undoLabel()) == "add hit");
    d.frames(2);
    REQUIRE(FakeDrum::hits().size() == 1);
    CHECK(FakeDrum::hits()[0] == 36);
    // A on a hit picks it up and plays it, as on a note: it does not take it away.
    FakeDrum::clearHits();
    d.tap(Btn::A);
    CHECK(notesOn(d, 1) == "0+240@36");
    CHECK(doc.undoDepth() == 1);
    d.frames(2);
    CHECK(FakeDrum::hits().size() == 1);
    // Held, it drags: right two steps and up a pad.
    d.down(Btn::A);
    d.frame();
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.tap(Btn::Up);
    d.up(Btn::A);
    d.frame();
    CHECK(notesOn(d, 1) == "480+240@37");
    CHECK(std::string(doc.undoLabel()) == "move hit");
    CHECK(doc.undoDepth() == 2);
    CHECK(m->text(s, 0, 0, 1) == "2 tss");

    // White: the hit under the cursor gets longer; on an empty step, the next hit does.
    d.stick(true, 1.f, 0.f);
    d.frames(10);
    d.stick(true, 0.f, 0.f);
    d.frame();
    CHECK(notesOn(d, 1) == "480+480@37");
    CHECK(std::string(doc.undoLabel()) == "hit length");
    for (int i = 0; i < 4; ++i) d.tap(Btn::Right);
    d.stick(true, 1.f, 0.f);
    d.frames(16);
    d.stick(true, 0.f, 0.f);
    d.frame();
    CHECK(r.pendingLength(s) == 3 * kStep);
    d.tap(Btn::A);
    CHECK(notesOn(d, 1) == "480+480@37 1440+720@37");

    // Orange: the hit's velocity when on one, the next hit's when not.
    d.stick(true, 0.f, -1.f);
    d.frames(15);
    d.stick(true, 0.f, 0.f);
    d.frame();
    CHECK(velocityAt(d, 1, 1440, 37) == 80);
    CHECK(std::string(doc.undoLabel()) == "velocity");

    // Rows are pads: up is the next pad, and the cursor stops at the sixteenth.
    for (int i = 0; i < 20; ++i) d.tap(Btn::Up);
    CHECK(r.cursorPitch() == 51);
    CHECK(m->text(s, 0, 0, 1) == "16");
    d.tap(Btn::A);
    CHECK(notesOn(d, 1) == "480+480@37 1440+720@37 1440+720@51");
    for (int i = 0; i < 20; ++i) d.tap(Btn::Down);
    CHECK(r.cursorPitch() == 36);

    // B deletes the hit under the cursor.
    d.tap(Btn::Up);
    d.tap(Btn::B);
    CHECK(notesOn(d, 1) == "480+480@37 1440+720@51");
    CHECK(std::string(doc.undoLabel()) == "delete hit");
    d.tap(Btn::Left);
    d.tap(Btn::B);
    CHECK(s.flash == "no hit here");
    d.tap(Btn::F2);
    CHECK(notesOn(d, 1) == "480+480@37 1440+720@37 1440+720@51");

    // Selections, copy and paste, and quantize work on hits as on notes.
    d.chord(Btn::Select, Btn::X);
    CHECK(r.selection().size() == 3);
    d.tap(Btn::Y);
    r.setCursor(s, 2 * kBar, 36);
    d.chord(Btn::Select, Btn::Y);
    CHECK(notesOn(d, 1) ==
          "480+480@37 1440+720@37 1440+720@51 8160+480@37 9120+720@37 9120+720@51");
    d.tap(Btn::Select);
    d.tap(Btn::Left);              // the paste left the cursor after it: back into its clip
    d.tap(Btn::X);
    CHECK(s.flash == "already on the grid");
}

TEST_CASE("drum grid, PLAY: step entry with the pads, as with keys; L1 / R1 the bank; with the tape running they play") {
    TempDir dir;
    Driver d(dir.path);
    addFakes(d);
    makeDrumTrack(d, 1);
    d.chord(Btn::Menu, Btn::R1);
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    d.slider(true);
    d.frame();
    REQUIRE(s.play);
    REQUIRE(r.stepEntry(s));       // the same step entry as the keys'
    CHECK(has(captions(d), "bank"));
    CHECK(has(captions(d), "tie"));
    CHECK(has(captions(d), "rest"));

    // A pad sounds, is written at the cursor with the current length and velocity, and the
    // cursor moves on.
    FakeDrum::clearHits();
    d.tap(Btn::Down);              // pad 1
    CHECK(notesOn(d, 1) == "0+240@36");
    CHECK(r.cursorTick() == kStep);
    CHECK(std::string(doc.undoLabel()) == "step entry");
    d.frames(2);
    REQUIRE(FakeDrum::hits().size() >= 1);
    CHECK(FakeDrum::hits()[0] == 36);
    // Pads held together land on one step, as one undo step.
    d.down(Btn::Down);
    d.frame();
    d.down(Btn::Up);               // pad 3
    d.frame();
    d.down(Btn::A);                // pad 8
    d.frames(3);
    d.up(Btn::Down);
    d.up(Btn::Up);
    d.frame();
    CHECK(r.cursorTick() == kStep);
    d.up(Btn::A);
    d.frame();
    CHECK(r.cursorTick() == 2 * kStep);
    CHECK(notesOn(d, 1) == "0+240@36 240+240@36 240+240@38 240+240@43");
    CHECK(doc.undoDepth() == 2);

    // A rest, and a tie.
    flickStick(d, 1.f, 0.f);
    CHECK(r.cursorTick() == 3 * kStep);
    d.tap(Btn::Left);              // pad 2 at step 4
    d.tap(Btn::L2);                // held through step 5
    CHECK(notesOn(d, 1) == "0+240@36 240+240@36 240+240@38 240+240@43 720+480@37");
    CHECK(r.cursorTick() == 5 * kStep);

    // R1: the second bank, pads 9 to 16. The shoulders do not move the cursor.
    d.tap(Btn::R1);
    CHECK(d.core().desk().keys().padBank(1) == 1);
    CHECK(r.cursorTick() == 5 * kStep);
    d.tap(Btn::Down);              // pad 9
    CHECK(notesOn(d, 1).find("1200+240@44") != std::string::npos);
    CHECK(r.cursorPitch() == 44);
    d.tap(Btn::L1);
    CHECK(d.core().desk().keys().padBank(1) == 0);

    // The current length and velocity are those set in EDIT (R2 borrows it).
    d.down(Btn::R2);
    d.frame();
    d.stick(true, 1.f, 0.f);
    d.frames(10);
    d.stick(true, 0.f, 0.f);
    d.up(Btn::R2);
    d.frame();
    REQUIRE(r.stepEntry(s));
    d.tap(Btn::B);                 // pad 5
    CHECK(notesOn(d, 1).find("1440+480@40") != std::string::npos);

    // With the tape running the pads play and write nothing: recording is the recorder's.
    const std::string before = notesOn(d, 1);
    const int depth = doc.undoDepth();
    d.tap(Btn::Start);
    d.frames(10);
    REQUIRE_FALSE(r.stepEntry(s));
    FakeDrum::clearHits();
    d.tap(Btn::X, 4);              // pad 7
    d.frames(2);
    bool heard = false;
    for (int note : FakeDrum::hits()) heard = heard || note == 42;
    CHECK(heard);
    CHECK(notesOn(d, 1) == before);
    CHECK(doc.undoDepth() == depth);
    d.tap(Btn::Start);
    d.frames(3);

    // And recording in NOTES takes the pads down.
    s.locate(s.frameAtTick(4 * kBar));
    d.frames(2);
    d.tap(Btn::F1);
    d.frames(30);
    d.tap(Btn::Y, 4);              // pad 6
    d.frames(30);
    d.tap(Btn::F1);
    d.tap(Btn::Start);
    d.frames(3);
    bool recorded = false;
    for (const auto& c : doc.arrangement().tracks[1]->clips)
        for (const Note& n : c->notes) recorded = recorded || (c->start + n.start >= 4 * kBar && n.pitch == 41);
    CHECK(recorded);
}

TEST_CASE("notes: entering with the playhead exactly where one clip ends and the next begins opens on the next") {
    // At 97.3 BPM a bar line falls between two frames, and the playhead stands on the frame before it.
    for (double bpm : {97.3, 100.0, 133.7}) {
        CAPTURE(bpm);
        TempDir dir;
        Driver d(dir.path);
        d.doc().commit("tempo", setTempo(d.doc().arrangement(), bpm));
        for (int i = 0; i < 6; ++i) {
            Clip c;
            c.start = i * kBar;
            c.length = kBar;
            Note n;
            n.length = int32_t(kStep);
            n.pitch = uint8_t(60 + i);
            c.notes = {n};
            d.doc().commit("clip", insertClip(d.doc().arrangement(), 0, c, d.doc()));
        }
        for (int i = 1; i < 6; ++i) {
            d.chord(Btn::Menu, Btn::Right);
            d.studio().locate(d.studio().frameAtTick(i * kBar));   // as a marker jump does
            d.frames(3);
            CHECK(d.studio().playheadTick() == i * kBar);
            toNotes(d);
            CHECK(roll(d).cursorTick() == i * kBar);
        }
    }
}

TEST_CASE("step entry: walking out of the loop's end leaves the playhead at its start, for Start to play it") {
    TempDir dir;
    Driver d(dir.path);
    d.doc().commit("loop", setLoop(d.doc().arrangement(), true, kBar, 2 * kBar));
    toNotes(d);
    roll(d).setCursor(d.studio(), 2 * kBar - 2 * kStep, 60);
    d.slider(true);
    d.frame();
    d.tap(Btn::Down);
    CHECK(d.studio().playheadTick() == 2 * kBar - kStep);   // inside, it follows the cursor
    d.tap(Btn::Left);
    CHECK(roll(d).cursorTick() == 2 * kBar);
    CHECK(d.studio().playheadTick() == kBar);
    d.tap(Btn::Up);                                          // entry goes on past the loop
    CHECK(roll(d).cursorTick() == 2 * kBar + kStep);
    CHECK(d.studio().playheadTick() == kBar);
    d.tap(Btn::Start);
    d.frames(30);
    CHECK(d.studio().playheadTick() > kBar);
    CHECK(d.studio().playheadTick() < 2 * kBar);
    d.tap(Btn::Start);
    // Moved by hand, the cursor has the playhead again, wherever it goes.
    d.slider(false);
    d.frame();
    roll(d).setCursor(d.studio(), 2 * kBar + kStep, 60);
    d.tap(Btn::Right);
    CHECK(d.studio().playheadTick() == 2 * kBar + 2 * kStep);
}
