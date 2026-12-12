// SPDX-License-Identifier: GPL-3.0-or-later
// The NOTES room's piano roll in EDIT: the cursor, placing, dragging, deleting, lengths and
// velocities, the rows, selections with copy and paste, quantize, the grid, and where notes
// go when there is no clip under them. Each edit is one undo step.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "doctest.h"

#include "engines/tide.h"
#include "harness.h"
#include "model/compare.h"
#include "model/music.h"
#include "ui/rooms/notes_room.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int64_t kStep = kPPQ / 4;   // the room's grid to start with: sixteenths

NotesRoom& roll(Driver& d) { return static_cast<NotesRoom&>(d.core().desk().roomAt(RoomId::Notes)); }

void toNotes(Driver& d) {
    d.chord(Btn::Menu, Btn::Left);
    REQUIRE(d.core().desk().room() == RoomId::Notes);
}

// "tick+length@pitch ..." for every note on a track, by tape position.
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

// "start-end ..." for the clips of a track.
std::string clipsOn(Driver& d, int track) {
    std::string s;
    for (const auto& c : d.doc().arrangement().tracks[(size_t)track]->clips) {
        if (!s.empty()) s += " ";
        s += std::to_string(c->start) + "-" + std::to_string(c->start + c->length);
    }
    return s;
}

Note note(int32_t start, int32_t length, int pitch, int velocity = 100) {
    Note n;
    n.start = start;
    n.length = length;
    n.pitch = (uint8_t)pitch;
    n.velocity = (uint8_t)velocity;
    return n;
}

// A clip on a track, straight into the document.
void addClip(Driver& d, int track, int64_t start, int64_t length, const std::vector<Note>& notes) {
    Clip c;
    c.start = start;
    c.length = length;
    c.notes = notes;
    REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), track, c, d.doc())));
    d.frame();
}

int velocityAt(Driver& d, int track, int64_t tick, int pitch) {
    NoteRef r;
    r.tick = tick;
    r.pitch = pitch;
    const NoteHit hit = noteAt(d.doc().arrangement(), track, r);
    return hit ? hit.note().velocity : -1;
}

// Pushes a stick for some frames, then lets it go.
void push(Driver& d, bool right, float x, float y, int frames) {
    d.stick(right, x, y);
    d.frames(frames);
    d.stick(right, 0.f, 0.f);
    d.frame();
}

}  // namespace

TEST_CASE("roll: the row map: the scale's notes, all twelve, or the pads") {
    RowMap m;
    m.set(RowMap::Scale, 0, kScaleMajor);
    CHECK(m.rows() == 75);                       // seven to the octave over 0..127
    CHECK(m.pitchOfRow(0) == 0);
    CHECK(m.half(60) % 2 == 0);
    CHECK(m.pitchOfRow(m.half(60) / 2) == 60);
    CHECK(m.onRow(64));
    CHECK_FALSE(m.onRow(61));
    CHECK(m.shows(61));                          // between two rows, but shown
    CHECK(m.half(61) == m.half(60) + 1);
    CHECK(m.step(60, 1) == 62);
    CHECK(m.step(60, 3) == 65);
    CHECK(m.step(60, -1) == 59);
    CHECK(m.step(61, 1) == 62);                  // from between rows, the row next door
    CHECK(m.step(61, -1) == 60);
    CHECK(m.step(61, 0) == 61);
    CHECK(m.step(127, 5) == 127);
    CHECK(m.step(0, -5) == 0);
    CHECK(m.stepFits(60, 2));
    CHECK_FALSE(m.stepFits(127, 1));
    CHECK_FALSE(m.stepFits(1, -2));

    m.set(RowMap::Scale, 2, kScaleMinorPentatonic);   // D minor pentatonic: D F G A C
    CHECK(m.step(62, 1) == 65);
    CHECK(m.step(62, 5) == 74);
    CHECK(m.half(0) == 0);                       // C is in it, so pitch 0 has the first row
    CHECK_FALSE(m.onRow(64));

    m.set(RowMap::AllTwelve, 0, 0);
    CHECK(m.rows() == 128);
    CHECK(m.step(60, 1) == 61);
    CHECK(m.onRow(61));

    m.set(RowMap::Pads, 0, 0);
    CHECK(m.rows() == 16);
    CHECK(m.pitchOfRow(0) == 36);
    CHECK(m.pitchOfRow(15) == 51);
    CHECK(m.shows(40));
    CHECK_FALSE(m.shows(60));
    CHECK(m.step(36, 1) == 37);
    CHECK(m.step(51, 1) == 51);
    CHECK(m.step(36, -1) == 36);
}

TEST_CASE("roll: the D-pad and the sticks move the cursor, and the stopped tape follows it") {
    TempDir dir;
    Driver d(dir.path);
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    CHECK(r.cursorTick() == 0);
    CHECK(r.cursorPitch() == 60);   // the root of the key in the track's octave
    CHECK(r.gridTicks(s) == kStep);

    d.tap(Btn::Right);
    CHECK(r.cursorTick() == kStep);
    d.tap(Btn::Up);
    CHECK(r.cursorPitch() == 62);   // rows are the scale's notes
    d.tap(Btn::Up);
    CHECK(r.cursorPitch() == 64);
    for (int i = 0; i < 3; ++i) d.tap(Btn::Down);
    CHECK(r.cursorPitch() == 59);
    d.tap(Btn::Left);
    d.tap(Btn::Left);
    CHECK(r.cursorTick() == 0);     // the start of the tape

    // With the tape stopped the playhead is wherever the cursor is.
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.frames(3);
    CHECK(s.playheadTick() == 2 * kStep);
    CHECK(s.live.tapeFrame == 2 * kStep * 30);

    // The shoulders move a bar, and the view scrolls to keep the cursor in it.
    CHECK(r.viewStart() == 0);
    d.tap(Btn::R1);
    CHECK(r.cursorTick() == kBar + 2 * kStep);
    CHECK(r.viewStart() == 0);              // two bars across: still showing
    d.tap(Btn::R1);
    CHECK(r.cursorTick() == 2 * kBar + 2 * kStep);
    CHECK(r.viewStart() == kBar);
    d.tap(Btn::L1);
    d.tap(Btn::L1);
    CHECK(r.cursorTick() == 2 * kStep);
    CHECK(r.viewStart() == 0);
    d.tap(Btn::L1);
    CHECK(r.cursorTick() == 0);

    // Sticks are rate controls: a full push of blue is sixteen steps a second, a half push a
    // quarter of that; green is twelve rows a second. The first step comes at once.
    push(d, false, 1.f, 0.f, 30);
    CHECK(r.cursorTick() == 8 * kStep);
    push(d, false, -0.5f, 0.f, 30);
    CHECK(r.cursorTick() == 6 * kStep);
    d.stick(false, 0.3f, 0.f);
    d.frames(6);                            // a light touch: one step, promptly
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(r.cursorTick() == 6 * kStep);
    d.stick(false, 1.f, 0.f);
    d.frames(2);
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(r.cursorTick() == 7 * kStep);
    const RowMap& map = r.rowMap(s);
    const int row0 = map.half(r.cursorPitch()) / 2;
    push(d, false, 0.f, 1.f, 30);
    CHECK(map.half(r.cursorPitch()) / 2 == row0 + 6);
    CHECK(r.lowestRowShown() + 21 >= row0 + 6);   // the rows scrolled to keep it in sight
    push(d, false, 0.f, -1.f, 60);
    CHECK(map.half(r.cursorPitch()) / 2 == row0 + 6 - 12);
    CHECK(r.lowestRowShown() <= row0 - 6);

    // While the tape runs the cursor moves by itself and the tape plays on.
    d.tap(Btn::Start);
    d.frames(20);
    REQUIRE(s.live.playing);
    const int64_t at = s.live.tapeFrame;
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    CHECK(r.cursorTick() == 9 * kStep);
    CHECK(s.live.tapeFrame > at);
    CHECK(s.live.playing);
    d.tap(Btn::Start);
    CHECK(d.doc().undoDepth() == 0);   // moving about is not an edit
}

TEST_CASE("roll: A places a note and it sounds; held, it drags; B deletes; each is one undo step") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::R1);   // track 2: no effects
    toNotes(d);
    NotesRoom& r = roll(d);
    Document& doc = d.doc();
    const int T = 1;

    // A on empty tape: a note at the cursor, with a clip made for it over the bar, and heard.
    const int64_t t0 = d.heardFrames();
    d.tap(Btn::A);
    CHECK(notesOn(d, T) == "0+240@60");
    CHECK(clipsOn(d, T) == "0-3840");
    CHECK(velocityAt(d, T, 0, 60) == 100);
    CHECK(std::string(doc.undoLabel()) == "add note");
    CHECK(doc.undoDepth() == 1);
    d.frames(30);
    CHECK(rms(d.audio(), t0, t0 + 9600) > 0.01);
    CHECK(peakAbs(d.audio(), d.heardFrames() - 2400, d.heardFrames()) < 1e-3);   // and let go again

    // Hold A on empty tape and move: the new note is placed and dragged as one step.
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.down(Btn::A);
    d.frame();
    CHECK(notesOn(d, T) == "0+240@60 480+240@60");
    d.tap(Btn::Right);
    d.tap(Btn::Up);
    CHECK(notesOn(d, T) == "0+240@60 720+240@62");
    CHECK(r.cursorTick() == 720);
    CHECK(r.cursorPitch() == 62);
    d.up(Btn::A);
    d.frame();
    CHECK(doc.undoDepth() == 2);
    CHECK(std::string(doc.undoLabel()) == "add note");
    d.tap(Btn::F2);
    CHECK(notesOn(d, T) == "0+240@60");
    d.chord(Btn::Select, Btn::F2);
    CHECK(notesOn(d, T) == "0+240@60 720+240@62");

    // Hold A on a note and move: that note is dragged, by the D-pad or by the sticks.
    d.down(Btn::A);
    d.frame();
    CHECK(doc.undoDepth() == 2);   // picking it up changes nothing
    d.tap(Btn::Left);
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    CHECK(notesOn(d, T) == "0+240@60 480+240@59");
    push(d, false, 1.f, 0.f, 6);   // 0.5 + 6 * 16 / 60 = 2.1 steps
    CHECK(notesOn(d, T) == "0+240@60 960+240@59");
    d.up(Btn::A);
    d.frame();
    CHECK(doc.undoDepth() == 3);
    CHECK(std::string(doc.undoLabel()) == "move note");
    d.tap(Btn::F2);
    CHECK(notesOn(d, T) == "0+240@60 720+240@62");
    d.chord(Btn::Select, Btn::F2);

    // Dragged away and back before letting go: no step at all.
    const int depth = doc.undoDepth();
    d.down(Btn::A);
    d.frame();
    d.tap(Btn::Right);
    d.tap(Btn::Up);
    d.tap(Btn::Left);
    d.tap(Btn::Down);
    d.up(Btn::A);
    d.frame();
    CHECK(doc.undoDepth() == depth);
    CHECK(notesOn(d, T) == "0+240@60 960+240@59");
    CHECK_FALSE(doc.canRedo());

    // A tap on a note sounds it and changes nothing.
    const int64_t t1 = d.heardFrames();
    d.tap(Btn::A);
    d.frames(8);
    CHECK(doc.undoDepth() == depth);
    CHECK(rms(d.audio(), t1, t1 + 4800) > 0.01);

    // A note cannot be dragged off the start of the tape or past the top row.
    d.down(Btn::A);
    d.frame();
    for (int i = 0; i < 8; ++i) d.tap(Btn::Left);
    CHECK(notesOn(d, T) == "0+240@59 0+240@60");
    CHECK(r.cursorTick() == 0);
    d.up(Btn::A);
    d.frame();
    d.tap(Btn::F2);
    CHECK(notesOn(d, T) == "0+240@60 960+240@59");

    // B deletes the note under the cursor; on empty tape it says so and does nothing.
    r.setCursor(d.studio(), 960, 59);
    d.tap(Btn::B);
    CHECK(notesOn(d, T) == "0+240@60");
    CHECK(std::string(doc.undoLabel()) == "delete note");
    const int after = doc.undoDepth();
    d.tap(Btn::B);
    CHECK(doc.undoDepth() == after);
    CHECK(d.studio().flash == "no note here");
    d.tap(Btn::F2);
    CHECK(notesOn(d, T) == "0+240@60 960+240@59");

    // The cursor picks a note up anywhere along its length, not only at its start.
    addClip(d, 2, 0, kBar, {note(480, 960, 64)});
    d.chord(Btn::Menu, Btn::R1);   // track 3
    r.setCursor(d.studio(), 960, 64);
    d.tap(Btn::B);
    CHECK(notesOn(d, 2) == "");
}

TEST_CASE("roll: white and orange set the next note on empty tape, and change the note under the cursor") {
    TempDir dir;
    Driver d(dir.path);
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();

    // On empty tape: what the next note gets. No undo step.
    CHECK(r.pendingLength(s) == kStep);
    CHECK(r.pendingVelocity() == 100);
    push(d, true, 1.f, 0.f, 20);    // white: 0.5 + 20 * 8 / 60 = 3.2 steps
    CHECK(r.pendingLength(s) == 4 * kStep);
    push(d, true, 0.f, -1.f, 15);   // orange: 0.5 + 15 * 80 / 60 = 20.5
    CHECK(r.pendingVelocity() == 80);
    CHECK(doc.undoDepth() == 0);
    d.tap(Btn::A);
    CHECK(notesOn(d, 0) == "0+960@60");
    CHECK(velocityAt(d, 0, 0, 60) == 80);

    // On the note: its own length, one undo step for the whole turn of the stick.
    const int depth = doc.undoDepth();
    d.stick(true, -1.f, 0.f);
    d.frames(10);                   // 0.5 + 1.3: one step shorter
    CHECK(notesOn(d, 0) == "0+720@60");
    d.frames(8);                    // and another
    CHECK(notesOn(d, 0) == "0+480@60");
    d.stick(true, 0.f, 0.f);
    d.frame();
    CHECK(doc.undoDepth() == depth + 1);
    CHECK(std::string(doc.undoLabel()) == "note length");
    CHECK(r.pendingLength(s) == 4 * kStep);   // what the next note gets is a setting of its own
    d.tap(Btn::F2);
    CHECK(notesOn(d, 0) == "0+960@60");
    d.chord(Btn::Select, Btn::F2);
    CHECK(notesOn(d, 0) == "0+480@60");

    // A note is never shorter than one grid step, and the stick answers at once on the way back.
    push(d, true, -1.f, 0.f, 60);
    CHECK(notesOn(d, 0) == "0+240@60");
    push(d, true, 1.f, 0.f, 10);
    CHECK(notesOn(d, 0) == "0+480@60");

    // Velocity the same way.
    const int depth2 = doc.undoDepth();
    push(d, true, 0.f, 1.f, 15);
    CHECK(velocityAt(d, 0, 0, 60) == 100);
    CHECK(doc.undoDepth() == depth2 + 1);
    CHECK(std::string(doc.undoLabel()) == "velocity");
    CHECK(r.pendingVelocity() == 80);
    push(d, true, 0.f, 1.f, 60);
    CHECK(velocityAt(d, 0, 0, 60) == 127);

    // A note made longer than its clip makes the clip grow to the end of the bar it ends in.
    r.setCursor(s, 0, 60);
    push(d, true, 1.f, 0.f, 135);   // 0.5 + 18 steps: past the bar line
    CHECK(noteAt(doc.arrangement(), 0, NoteRef()).index == -1);
    NoteRef at;
    at.tick = 0;
    at.pitch = 60;
    REQUIRE(noteAt(doc.arrangement(), 0, at));
    CHECK(noteAt(doc.arrangement(), 0, at).note().length == 20 * kStep);
    CHECK(clipsOn(d, 0) == "0-7680");

    // The band shows the cursor's four values, and outlines the two that belong to the note.
    PageModel* m = r.model();
    CHECK(std::string(m->cell(s, 0, 0, 0).name) == "time");
    CHECK(std::string(m->cell(s, 0, 0, 1).name) == "pitch");
    CHECK(m->text(s, 0, 0, 0) == "1.1.1");
    CHECK(m->text(s, 0, 0, 1) == "C4");
    CHECK(m->text(s, 0, 0, 2) == "20 steps");
    CHECK(m->text(s, 0, 0, 3) == "127");
    kit::CellView cells[4];
    for (kit::CellView& c : cells) c.used = true;
    r.dressCells(s, 0, cells);
    CHECK_FALSE(cells[0].marked);
    CHECK_FALSE(cells[1].marked);
    CHECK(cells[2].marked);
    CHECK(cells[3].marked);
    r.setCursor(s, 2 * kBar + 5 * kStep, 62);
    for (kit::CellView& c : cells) c.marked = false;
    r.dressCells(s, 0, cells);
    CHECK_FALSE(cells[2].marked);   // empty tape: nothing is bound to a note
    CHECK(m->text(s, 0, 0, 0) == "3.2.2");
    CHECK(m->text(s, 0, 0, 1) == "D4");
}

TEST_CASE("roll: rows are the scale's notes; a note off the scale is shown and can be reached; all twelve on R2") {
    TempDir dir;
    Driver d(dir.path);
    addClip(d, 0, 0, kBar, {note(0, 240, 61), note(480, 240, 66)});   // C#4 and F#4 in C major
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    const RowMap& map = r.rowMap(s);
    CHECK(map.kind() == RowMap::Scale);
    CHECK(map.shows(61));
    CHECK_FALSE(map.onRow(61));

    // Entering puts the cursor on the first note. From C, up stops at the C# in this column.
    CHECK(r.cursorPitch() == 61);
    d.tap(Btn::Down);
    CHECK(r.cursorPitch() == 60);
    d.tap(Btn::Up);
    CHECK(r.cursorPitch() == 61);
    d.tap(Btn::Up);
    CHECK(r.cursorPitch() == 62);
    d.tap(Btn::Down);
    CHECK(r.cursorPitch() == 61);
    // In a column without it there is no such stop.
    d.tap(Btn::Down);
    d.tap(Btn::Right);
    d.tap(Btn::Up);
    CHECK(r.cursorPitch() == 62);

    // It can be edited where it is: lengthened, deleted.
    r.setCursor(s, 0, 61);
    push(d, true, 1.f, 0.f, 10);
    CHECK(notesOn(d, 0) == "0+480@61 480+240@66");
    // Dragged a row, it joins the scale.
    r.setCursor(s, 480, 66);
    d.down(Btn::A);
    d.frame();
    d.tap(Btn::Up);
    d.up(Btn::A);
    d.frame();
    CHECK(notesOn(d, 0) == "0+480@61 480+240@67");
    r.setCursor(s, 0, 61);
    d.tap(Btn::B);
    CHECK(notesOn(d, 0) == "480+240@67");

    // R2 held shows the view row; green there switches the rows to all twelve and back.
    d.down(Btn::R2);
    d.frame();
    REQUIRE(s.altRow);
    PageModel* m = r.model();
    CHECK(std::string(m->cell(s, 0, 1, 1).name) == "rows");
    CHECK(m->text(s, 0, 1, 1) == "scale");
    d.stick(false, 0.f, 1.f);
    d.frame();
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(s.prefs.rollAllTwelve);
    CHECK(m->text(s, 0, 1, 1) == "12 notes");
    d.up(Btn::R2);
    d.frame();
    CHECK(r.rowMap(s).kind() == RowMap::AllTwelve);
    r.setCursor(s, 0, 60);
    d.tap(Btn::Up);
    CHECK(r.cursorPitch() == 61);
    d.tap(Btn::A);
    CHECK(notesOn(d, 0) == "0+240@61 480+240@67");
    d.down(Btn::R2);
    d.frame();
    d.stick(false, 0.f, -1.f);
    d.frame();
    d.stick(false, 0.f, 0.f);
    d.up(Btn::R2);
    d.frame();
    CHECK_FALSE(s.prefs.rollAllTwelve);
    CHECK(d.doc().undoDepth() == 5);   // the view is not an edit: the clip, three edits, and the note
}

TEST_CASE("roll: Select stretches a selection; it moves, transposes, copies, pastes, and deletes as one") {
    TempDir dir;
    Driver d(dir.path);
    addClip(d, 0, 0, 2 * kBar,
            {note(0, 240, 60), note(240, 240, 62), note(480, 240, 64), note(960, 240, 67), note(1920, 240, 72)});
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    REQUIRE(r.cursorTick() == 0);
    REQUIRE(r.cursorPitch() == 60);

    // Hold Select and move: everything from where the cursor was to where it is.
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    CHECK(r.selection().size() == 1);   // the column of C alone: the D is a row up
    d.tap(Btn::Right);
    d.tap(Btn::Up);
    d.tap(Btn::Up);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(r.selection().size() == 3);
    CHECK(doc.undoDepth() == 1);        // selecting is not an edit

    // Hold A and move: the selection moves together, one undo step.
    d.down(Btn::A);
    d.frame();
    d.tap(Btn::Right);
    CHECK(notesOn(d, 0) == "240+240@60 480+240@62 720+240@64 960+240@67 1920+240@72");
    d.tap(Btn::Up);                     // a row up: transposed within the scale
    CHECK(notesOn(d, 0) == "240+240@62 480+240@64 720+240@65 960+240@67 1920+240@72");
    d.up(Btn::A);
    d.frame();
    CHECK(doc.undoDepth() == 2);
    CHECK(std::string(doc.undoLabel()) == "move notes");
    REQUIRE(r.selection().size() == 3);   // still selected, where they are now
    CHECK(r.selection()[0].tick == 240);
    CHECK(r.selection()[0].pitch == 62);

    // White and orange act on every selected note.
    push(d, true, 0.f, -1.f, 15);
    CHECK(velocityAt(d, 0, 240, 62) == 80);
    CHECK(velocityAt(d, 0, 720, 65) == 80);
    CHECK(velocityAt(d, 0, 960, 67) == 100);
    CHECK(doc.undoDepth() == 3);

    // Y copies; Select + Y pastes at the cursor, selects what it pasted, and moves the cursor
    // on by the stretch that was copied, so pastes follow one another.
    d.tap(Btn::Y);
    CHECK(r.clipboardNotes() == 3);
    CHECK(s.flash == "copy 3 notes");
    r.setCursor(s, kBar, 60);
    d.chord(Btn::Select, Btn::Y);
    CHECK(notesOn(d, 0) ==
          "240+240@62 480+240@64 720+240@65 960+240@67 1920+240@72 3840+240@62 4080+240@64 4320+240@65");
    CHECK(std::string(doc.undoLabel()) == "paste");
    CHECK(doc.undoDepth() == 4);
    CHECK(velocityAt(d, 0, 3840, 62) == 80);
    CHECK(r.cursorTick() == kBar + 3 * kStep);
    REQUIRE(r.selection().size() == 3);
    CHECK(r.selection()[0].tick == kBar);
    d.chord(Btn::Select, Btn::Y);
    CHECK(doc.undoDepth() == 5);
    CHECK(velocityAt(d, 0, kBar + 3 * kStep, 62) == 80);
    CHECK(r.cursorTick() == kBar + 6 * kStep);
    d.tap(Btn::F2);

    // B deletes the selection.
    CHECK(r.selection().empty());       // undo took the second paste's notes away
    d.chord(Btn::Select, Btn::F2);
    r.setCursor(s, kBar + 3 * kStep, 62);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.tap(Btn::Up);
    d.tap(Btn::Up);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(r.selection().size() == 3);
    d.tap(Btn::B);
    CHECK(notesOn(d, 0) ==
          "240+240@62 480+240@64 720+240@65 960+240@67 1920+240@72 3840+240@62 4080+240@64 4320+240@65");
    CHECK(std::string(doc.undoLabel()) == "delete notes");
    CHECK(r.selection().empty());

    // Select + X takes every note of the clip; a Select tap lets the selection go.
    d.chord(Btn::Select, Btn::X);
    CHECK(r.selection().size() == 8);
    d.tap(Btn::Select);
    CHECK(r.selection().empty());

    // Transposing the whole clip: select it all, hold A, move up a row.
    d.chord(Btn::Select, Btn::X);
    d.down(Btn::A);
    d.frame();
    d.tap(Btn::Down);
    d.up(Btn::A);
    d.frame();
    CHECK(notesOn(d, 0) ==
          "240+240@60 480+240@62 720+240@64 960+240@65 1920+240@71 3840+240@60 4080+240@62 4320+240@64");
    CHECK(std::string(doc.undoLabel()) == "move notes");
    // The shape is kept at the edges: the whole selection stops when one note would leave.
    d.down(Btn::A);
    d.frame();
    for (int i = 0; i < 3; ++i) d.tap(Btn::Left);
    d.up(Btn::A);
    d.frame();
    CHECK(notesOn(d, 0).substr(0, 20) == "0+240@60 240+240@62 ");
    d.tap(Btn::Select);

    // Nothing selected: Y says how to select, and Select + Y with nothing copied says so.
    d.tap(Btn::Y);
    CHECK(s.flash == "select notes first: hold select and move");
}

TEST_CASE("roll: X quantizes the clip or the selection to the room's grid, with the player's swing and strength") {
    TempDir dir;
    Driver d(dir.path);
    addClip(d, 0, 0, kBar, {note(10, 200, 60), note(250, 200, 62), note(1000, 200, 64), note(3700, 100, 65)});
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    const int depth = doc.undoDepth();

    d.tap(Btn::X);
    CHECK(notesOn(d, 0) == "0+200@60 240+200@62 960+200@64 3600+100@65");   // starts move, lengths stay
    CHECK(std::string(doc.undoLabel()) == "quantize");
    CHECK(doc.undoDepth() == depth + 1);
    CHECK(s.flash == "quantize to 1/16");
    d.tap(Btn::X);
    CHECK(doc.undoDepth() == depth + 1);
    CHECK(s.flash == "already on the grid");
    d.tap(Btn::F2);
    CHECK(notesOn(d, 0) == "10+200@60 250+200@62 1000+200@64 3700+100@65");

    // Swing 50 %: every second sixteenth of the bar is 120 ticks late.
    s.prefs.recordSwing = 0.5f;
    d.tap(Btn::X);
    CHECK(notesOn(d, 0) == "0+200@60 360+200@62 960+200@64 3720+100@65");
    d.tap(Btn::F2);

    // Strength 50 %: halfway to the line.
    s.prefs.recordSwing = 0.f;
    s.prefs.recordStrength = 0.5f;
    d.tap(Btn::X);
    CHECK(notesOn(d, 0) == "5+200@60 245+200@62 980+200@64 3650+100@65");
    d.tap(Btn::F2);
    s.prefs.recordStrength = 0.f;
    d.tap(Btn::X);
    CHECK(s.flash == "quantize strength is 0 %");
    CHECK(doc.undoDepth() == depth);
    s.prefs.recordStrength = 1.f;

    // With notes selected, only those.
    r.setCursor(s, 0, 60);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    d.tap(Btn::Up);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(r.selection().size() == 2);
    d.tap(Btn::X);
    CHECK(notesOn(d, 0) == "0+200@60 240+200@62 1000+200@64 3700+100@65");
    REQUIRE(r.selection().size() == 2);
    CHECK(r.selection()[1].tick == 240);   // the selection is where the notes went
    d.tap(Btn::Select);
    d.tap(Btn::F2);

    // The grid is the room's own: eighths. A note that would land on the clip's end keeps to
    // the last line inside it.
    s.prefs.rollGrid = kPPQ / 2;
    d.frame();
    d.tap(Btn::X);
    CHECK(notesOn(d, 0) == "0+200@60 480+200@62 960+200@64 3360+100@65");
    CHECK(s.flash == "quantize to 1/8");

    // No clip under the cursor, no selection: nothing to quantize.
    r.setCursor(s, 3 * kBar, 60);
    d.tap(Btn::X);
    CHECK(s.flash == "no clip here");
}

TEST_CASE("roll: the grid step and the bars across are on R2, and are the player's") {
    TempDir dir;
    {
        Driver d(dir.path);
        toNotes(d);
        NotesRoom& r = roll(d);
        Studio& s = d.studio();
        PageModel* m = r.model();
        d.tap(Btn::Right);
        REQUIRE(r.cursorTick() == kStep);

        d.down(Btn::R2);
        d.frame();
        CHECK(std::string(m->cell(s, 0, 1, 0).name) == "position");
        CHECK(std::string(m->cell(s, 0, 1, 2).name) == "grid");
        CHECK(std::string(m->cell(s, 0, 1, 3).name) == "bars");
        CHECK(m->text(s, 0, 1, 2) == "1/16");
        // White steps through the grids, coarse to fine: 1/4, 1/8, 1/8 triplet, 1/16, 1/16 triplet, 1/32.
        const int want[5] = {kPPQ / 6, kPPQ / 8, kPPQ / 8, kPPQ / 6, kPPQ / 4};
        const float dir_[5] = {1.f, 1.f, 1.f, -1.f, -1.f};
        for (int i = 0; i < 5; ++i) {
            d.stick(true, dir_[i], 0.f);
            d.frame();
            d.stick(true, 0.f, 0.f);
            d.frame();
            CHECK(r.gridTicks(s) == want[i]);
        }
        d.stick(true, -1.f, 0.f);
        d.frames(50);   // held: it repeats every quarter second, down to quarter notes
        d.stick(true, 0.f, 0.f);
        d.frame();
        CHECK(r.gridTicks(s) == kPPQ);
        CHECK(m->text(s, 0, 1, 2) == "1/4");
        CHECK(r.cursorTick() == 0);   // the cursor went to the line at or before it
        d.stick(true, 1.f, 0.f);
        d.frame();
        d.stick(true, 0.f, 0.f);
        d.frame();
        d.stick(true, 1.f, 0.f);
        d.frame();
        d.stick(true, 0.f, 0.f);
        d.frame();
        CHECK(r.gridTicks(s) == kPPQ / 3);
        CHECK(m->text(s, 0, 1, 2) == "1/8 triplet");
        // Orange: bars across.
        CHECK(s.prefs.rollBars == 2);
        d.stick(true, 0.f, 1.f);
        d.frame();
        d.stick(true, 0.f, 0.f);
        d.frame();
        CHECK(s.prefs.rollBars == 4);
        CHECK(m->text(s, 0, 1, 3) == "4 bars");
        d.up(Btn::R2);
        d.frame();

        // The cursor steps in eighth triplets now: twelve to the bar.
        for (int i = 0; i < 13; ++i) d.tap(Btn::Right);
        CHECK(r.cursorTick() == kBar + kPPQ / 3);
        CHECK(m->text(s, 0, 0, 0) == "2.1.2");
        d.tap(Btn::A);
        CHECK(notesOn(d, 0) == "4160+320@60");   // one step long, whatever the step is
        CHECK(d.doc().undoDepth() == 1);
        d.seconds(1.2);   // the view is written with the preferences
    }
    Driver again(dir.path);
    CHECK(again.studio().prefs.rollGrid == kPPQ / 3);
    CHECK(again.studio().prefs.rollBars == 4);
}

TEST_CASE("roll: R2 + blue pulls the tape aloud and the cursor comes along") {
    TempDir dir;
    Driver d(dir.path);
    addClip(d, 0, 0, 4 * kBar, {note(0, 3840, 60), note(3840, 3840, 64), note(7680, 3840, 67)});
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    d.down(Btn::R2);
    d.frame();
    const int64_t t0 = d.heardFrames();
    d.stick(false, 1.f, 0.f);
    d.frames(60);
    CHECK(s.live.scrubbing);
    d.stick(false, 0.f, 0.f);
    d.frames(10);
    d.up(Btn::R2);
    d.frame();
    // Two bars across: a full push is a bar a second.
    const double bars = double(s.live.tapeFrame) / double(kBar * 30);
    CHECK(bars == doctest::Approx(1.0).epsilon(0.05));
    CHECK(rms(d.audio(), t0, t0 + 48000) > 0.005);
    CHECK(r.cursorTick() == (s.playheadTick() / kStep) * kStep);
    CHECK(d.doc().undoDepth() == 1);
}

TEST_CASE("roll: a note outside every clip makes one: the bar, or the loop; past a clip's end the clip grows") {
    TempDir dir;
    Driver d(dir.path);
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();

    // No clip, no loop: the bar under the cursor.
    r.setCursor(s, kBar + 2 * kStep, 60);
    d.tap(Btn::A);
    CHECK(clipsOn(d, 0) == "3840-7680");
    // The next bar touches that clip: it grows rather than starting another.
    r.setCursor(s, 2 * kBar, 62);
    d.tap(Btn::A);
    CHECK(clipsOn(d, 0) == "3840-11520");
    // Further off, a clip of its own.
    r.setCursor(s, 5 * kBar + kStep, 64);
    d.tap(Btn::A);
    CHECK(clipsOn(d, 0) == "3840-11520 19200-23040");
    CHECK(doc.undoDepth() == 3);
    d.tap(Btn::F2);
    d.tap(Btn::F2);
    d.tap(Btn::F2);
    CHECK(clipsOn(d, 0) == "");

    // With the loop on and the cursor inside it, the clip is the loop.
    REQUIRE(doc.commit("loop", setLoop(doc.arrangement(), true, 2 * kBar, 4 * kBar)));
    d.frame();
    r.setCursor(s, 3 * kBar + kStep, 60);
    d.tap(Btn::A);
    CHECK(clipsOn(d, 0) == "7680-15360");
    // Outside the loop: the bar again.
    r.setCursor(s, 0, 60);
    d.tap(Btn::A);
    CHECK(clipsOn(d, 0) == "0-3840 7680-15360");
    CHECK(validate(doc.arrangement()));
}

TEST_CASE("notes: entering starts at the clip nearest the playhead; clips are jumped to and deleted with Select") {
    TempDir dir;
    Driver d(dir.path);
    addClip(d, 0, kBar, kBar, {note(480, 240, 67)});
    addClip(d, 0, 3 * kBar, kBar, {note(0, 240, 72)});
    // The playhead is past both clips, as it is when the tape has run on after a recording.
    d.studio().locate(6 * kBar * 30);
    d.frames(3);
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    CHECK(r.cursorTick() == 3 * kBar);   // the clip before the playhead
    CHECK(r.cursorPitch() == 72);        // and on its first note
    CHECK(s.playheadTick() == 6 * kBar); // the tape itself has not been moved

    d.chord(Btn::Select, Btn::L1);
    CHECK(r.cursorTick() == kBar);
    CHECK(r.cursorPitch() == 67);
    d.frames(3);
    CHECK(s.playheadTick() == kBar);     // the stopped tape follows the cursor
    d.chord(Btn::Select, Btn::L1);
    CHECK(r.cursorTick() == kBar);
    CHECK(s.flash == "no clip before this");
    d.chord(Btn::Select, Btn::R1);
    CHECK(r.cursorTick() == 3 * kBar);
    d.chord(Btn::Select, Btn::R1);
    CHECK(s.flash == "no clip after this");
    CHECK(r.selection().empty());        // a jump under Select selects nothing

    // Deleting a clip takes a hold: a tap of Select + B leaves it, and says so.
    d.chord(Btn::Select, Btn::B);
    CHECK(clipsOn(d, 0) == "3840-7680 11520-15360");
    CHECK(s.flash == "hold to delete the clip");
    d.down(Btn::Select);
    d.frame();
    d.down(Btn::B);
    d.frames(16);
    CHECK(r.deletingClip());
    CHECK(clipsOn(d, 0) == "3840-7680 11520-15360");
    d.frames(16);
    CHECK_FALSE(r.deletingClip());
    d.up(Btn::B);
    d.up(Btn::Select);
    d.frame();
    CHECK(clipsOn(d, 0) == "3840-7680");
    CHECK(std::string(d.doc().undoLabel()) == "delete clip");
    d.holdChord(Btn::Select, Btn::B);
    CHECK(s.flash == "no clip here");
    d.tap(Btn::F2);
    CHECK(clipsOn(d, 0) == "3840-7680 11520-15360");

    // On a track with nothing, the cursor stays at the playhead.
    d.chord(Btn::Menu, Btn::R1);
    d.frame();
    CHECK(r.cursorTick() == 3 * kBar);
    CHECK(r.cursorPitch() == 60);

    // Leaving and coming back with the playhead inside a clip starts there.
    d.chord(Btn::Menu, Btn::L1);
    d.chord(Btn::Menu, Btn::Right);
    s.locate((kBar + 2 * kStep) * 30);
    d.frames(3);
    toNotes(d);
    CHECK(r.cursorTick() == kBar + 2 * kStep);
}

TEST_CASE("roll: it edits what the recorder writes: a loop take replaces the bar it was played in, backwards plays, and it prints") {
    TempDir dir;
    Driver d(dir.path);
    d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean"));
    d.chord(Btn::Menu, Btn::R1);   // track 2
    REQUIRE(d.doc().commit("loop", setLoop(d.doc().arrangement(), true, 0, 2 * kBar)));
    d.frame();
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    d.tap(Btn::A);                 // a note from the roll: the clip is the loop
    CHECK(clipsOn(d, 1) == "0-7680");

    // Record over the loop in this room: the keys play live while the tape runs. Like tape,
    // the take is a clip of its own over the bar it was played in, and cuts away the roll's
    // note there; the second bar of the roll's clip stays.
    d.slider(true);
    d.frame();
    d.tap(Btn::F1);
    REQUIRE(d.core().recorder().on());
    d.frames(60);
    d.tap(Btn::Up, 12);            // E4, played, not stepped in
    CHECK(notesOn(d, 1) == "0+240@60");
    d.frames(300);                 // past the wrap at 288 frames
    d.tap(Btn::F1);
    d.tap(Btn::Start);
    d.slider(false);
    d.frame();
    const TrackLane& lane = *d.doc().arrangement().tracks[1];
    CHECK(clipsOn(d, 1) == "0-3840 3840-7680");
    REQUIRE(lane.clips.size() == 2);
    REQUIRE(lane.clips[0]->notes.size() == 1);
    CHECK(lane.clips[0]->notes[0].pitch == 64);
    CHECK(lane.clips[1]->notes.empty());

    // The roll shows and edits the recorded note like any other.
    const int64_t recorded = lane.clips[0]->notes[0].start;
    r.setCursor(s, recorded, 64);
    d.tap(Btn::B);
    CHECK(notesOn(d, 1) == "");
    d.tap(Btn::F2);
    REQUIRE(d.doc().arrangement().tracks[1]->clips[0]->notes.size() == 1);

    // Backwards: the tape plays the clip's notes in reverse and they are heard.
    d.doc().setTapeRate(-1.f);
    s.locate(kBar * 30);
    d.frames(3);
    const int64_t t0 = d.heardFrames();
    d.tap(Btn::Start);
    d.frames(140);
    d.tap(Btn::Start);
    CHECK(rms(d.audio(), t0, d.heardFrames()) > 0.005);
    d.doc().setTapeRate(1.f);
    d.frames(30);

    // Printed, it is tape: the roll has nothing to show there, and a note placed there goes
    // into a clip again, over the audio.
    d.chord(Btn::Menu, Btn::Right);
    s.locate(0);
    d.frames(3);
    d.hold(Btn::X);
    REQUIRE(d.doc().arrangement().tracks[1]->regions.size() == 1);
    CHECK(clipsOn(d, 1) == "3840-7680");
    toNotes(d);
    CHECK(notesOn(d, 1) == "");
    d.tap(Btn::A);
    CHECK_FALSE(notesOn(d, 1).empty());
    CHECK(d.doc().arrangement().tracks[1]->regions.size() == 1);
}

TEST_CASE("roll: while a print is out the tape cannot be edited from here either") {
    TempDir dir;
    Driver d(dir.path);
    addClip(d, 0, 0, kBar, {note(0, 240, 60), note(250, 240, 62)});
    toNotes(d);
    Studio& s = d.studio();
    const ArrangementPtr before = d.doc().project().arrangement;
    const int depth = d.doc().undoDepth();
    s.tapeLocked = true;
    const Btn edits[4] = {Btn::A, Btn::B, Btn::X, Btn::Y};
    for (int i = 0; i < 3; ++i) {
        s.flash.clear();
        d.tap(edits[i]);
        CHECK(s.flash == "printing: one moment");
    }
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.tap(Btn::A);                         // on empty tape too
    push(d, true, 1.f, 0.f, 10);           // the cursor is off the notes: this only sets the next length
    d.holdChord(Btn::Select, Btn::B);
    d.chord(Btn::Select, Btn::Y);
    CHECK((d.doc().project().arrangement == before));
    CHECK(d.doc().undoDepth() == depth);
    d.tap(Btn::Left);
    d.tap(Btn::Left);
    push(d, true, 1.f, 0.f, 10);           // on a note: refused
    CHECK((d.doc().project().arrangement == before));
    s.tapeLocked = false;
    d.tap(Btn::B);
    CHECK(notesOn(d, 0) == "250+240@62");
}

TEST_CASE("roll: another tape starts the cursor over, and what was copied comes along") {
    TempDir dir;
    Driver d(dir.path);
    addClip(d, 0, 0, 2 * kBar, {note(0, 240, 60), note(480, 240, 64)});
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    d.chord(Btn::Select, Btn::X);
    REQUIRE(r.selection().size() == 2);
    d.tap(Btn::Y);
    r.setCursor(s, kBar + 3 * kStep, 67);
    d.frames(2);

    d.core().newTape();
    d.frames(3);
    REQUIRE(d.core().tapeName() == newTapeNames(2)[1]);
    CHECK(r.cursorTick() == 0);          // at the new tape's playhead
    CHECK(r.cursorPitch() == 60);
    CHECK(r.selection().empty());
    CHECK(r.clipboardNotes() == 2);
    d.chord(Btn::Select, Btn::Y);
    CHECK(notesOn(d, 0) == "0+240@60 480+240@64");
    CHECK(clipsOn(d, 0) == "0-3840");

    // A slower tempo makes the tape shorter in ticks: a cursor past its new end comes back onto it.
    Document& doc = d.doc();
    REQUIRE(doc.commit("tempo", setTempo(doc.arrangement(), 240.0)));
    d.frame();
    const int64_t far = tapeLengthTicks(doc.arrangement()) - kBar;
    r.setCursor(s, far, 60);
    REQUIRE(r.cursorTick() == far);
    REQUIRE(doc.commit("tempo", setTempo(doc.arrangement(), 60.0)));
    d.frames(2);
    CHECK(r.cursorTick() < tapeLengthTicks(doc.arrangement()));
    CHECK(r.cursorTick() % kStep == 0);
}

TEST_CASE("roll: a note is heard when it is placed and when its pitch changes, but not taken down by a recording") {
    TempDir dir;
    Driver d(dir.path);
    d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean"));
    d.chord(Btn::Menu, Btn::R1);   // track 2: no effects
    d.doc().setParam(1, 0, Tide::kSub, 0.f);
    d.doc().setParam(1, 0, Tide::kDetune, 0.f);
    toNotes(d);
    NotesRoom& r = roll(d);
    d.frames(5);

    // Placed: C4 sounds for a quarter of a second and stops by itself.
    int64_t t0 = d.heardFrames();
    d.down(Btn::A);
    d.frames(40);
    CHECK(pitchHz(d.audio(), t0 + 2400, t0 + 2400 + 8192) == doctest::Approx(midiHz(60)).epsilon(0.01));
    CHECK(peakAbs(d.audio(), d.heardFrames() - 4800, d.heardFrames()) < 1e-3);   // though A is still held
    // Dragged up a row: D4 is heard. Dragged along the row: nothing more.
    t0 = d.heardFrames();
    d.tap(Btn::Up);
    d.frames(36);
    CHECK(pitchHz(d.audio(), t0 + 2400, t0 + 2400 + 8192) == doctest::Approx(midiHz(62)).epsilon(0.01));
    t0 = d.heardFrames();
    d.tap(Btn::Right);
    d.frames(20);
    CHECK(peakAbs(d.audio(), t0, d.heardFrames()) < 1e-3);
    d.up(Btn::A);
    d.frame();
    CHECK(notesOn(d, 1) == "240+240@62");

    // Leaving the room lets a sounding note go at once.
    d.tap(Btn::A);
    d.chord(Btn::Menu, Btn::Right);
    d.frames(30);
    CHECK(peakAbs(d.audio(), d.heardFrames() - 2400, d.heardFrames()) < 1e-3);
    toNotes(d);

    // While recording, a note placed with the cursor makes no sound of its own, so the
    // recorder has nothing to take down beside it.
    r.setCursor(d.studio(), 4 * kStep, 64);
    d.tap(Btn::F1);
    REQUIRE(d.core().recorder().on());
    d.frames(10);
    d.tap(Btn::A);
    d.frames(20);
    d.tap(Btn::F1);
    d.tap(Btn::Start);
    CHECK(notesOn(d, 1) == "240+240@62 960+240@64");
    CHECK(std::string(d.doc().undoLabel()) == "add note");
}
