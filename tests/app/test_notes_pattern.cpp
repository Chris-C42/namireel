// SPDX-License-Identifier: GPL-3.0-or-later
// The NOTES room on a pattern clip (model/pattern.h): making one with Select + A, turning a
// clip into one and back with a hold, the step view and its cursor, notes and step entry in
// it, its steps and repeats on R2, lock mode, hearing a step, and recording into it.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "doctest.h"

#include "core/slots.h"
#include "fake_drum.h"
#include "harness.h"
#include "model/pattern.h"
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

const Clip* clipOn(Driver& d, int track, size_t index = 0) {
    const auto& clips = d.doc().arrangement().tracks[size_t(track)]->clips;
    return index < clips.size() ? clips[index].get() : nullptr;
}

// "start+length@pitch" for each note of a clip, from the clip's start.
std::string notesOf(const Clip* c) {
    std::string s;
    if (!c) return s;
    for (const Note& n : c->notes) {
        if (!s.empty()) s += " ";
        s += std::to_string(n.start) + "+" + std::to_string(n.length) + "@" + std::to_string(int(n.pitch));
    }
    return s;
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

// One push of the left stick, as a step: out past the threshold and back.
void flickStick(Driver& d, float x, float y) {
    d.stick(false, x, y);
    d.frame();
    d.stick(false, 0.f, 0.f);
    d.frame();
}

// Makes a pattern at the cursor with Select + A.
void newPattern(Driver& d) { d.chord(Btn::Select, Btn::A); }

}  // namespace

TEST_CASE("pattern: Select + A on empty tape makes sixteen steps at the cursor; the cursor goes a step at a time") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::R1);   // track 2
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    r.setCursor(s, kBar, 60);
    CHECK_FALSE(r.pattern(s));
    d.down(Btn::Select);
    d.frame();
    CHECK(has(captions(d), "new pattern"));
    d.up(Btn::Select);
    d.frame();
    newPattern(d);
    const Clip* p = clipOn(d, 1);
    REQUIRE(p);
    CHECK(isPattern(*p));
    CHECK(p->start == kBar);
    CHECK(p->length == kBar);
    CHECK(p->steps == 16);
    CHECK(std::string(doc.undoLabel()) == "new pattern");
    CHECK(s.flash == "new pattern: 16 steps");
    REQUIRE(r.pattern(s));
    CHECK(r.cursorStep(s) == 0);
    CHECK(r.gridTicks(s) == int(kStep));
    CHECK(r.viewStart() == kBar);
    CHECK(r.model()->text(s, 0, 0, 0) == "step 1");
    CHECK(has(captions(d), "locks"));

    // Right goes a step at a time to the sixteenth, then out after the clip; Left comes back.
    for (int i = 0; i < 15; ++i) d.tap(Btn::Right);
    CHECK(r.cursorStep(s) == 15);
    d.tap(Btn::Right);
    CHECK_FALSE(r.pattern(s));
    CHECK(r.cursorTick() == 2 * kBar);
    d.tap(Btn::Left);
    CHECK(r.cursorStep(s) == 15);
    CHECK(r.cursorTick() == kBar + 15 * kStep);
    // Out at the start: the grid line before it.
    r.setCursor(s, kBar, 60);
    d.tap(Btn::Left);
    CHECK_FALSE(r.pattern(s));
    CHECK(r.cursorTick() == kBar - kStep);
    d.tap(Btn::Right);
    CHECK(r.cursorStep(s) == 0);

    // Played three times, the cursor still stands in the first pass, and leaves after the third.
    REQUIRE(doc.commit("repeats", setPatternRepeats(doc.arrangement(), p->id, 3, doc)));
    d.frame();
    r.setCursor(s, kBar + 2 * kBar + 5 * kStep, 60);   // a tick in the third pass
    CHECK(r.cursorTick() == kBar + 5 * kStep);
    r.setCursor(s, kBar + 15 * kStep, 60);
    d.tap(Btn::Right);
    CHECK(r.cursorTick() == 4 * kBar);
    d.tap(Btn::Left);                                 // from after it: its last step
    CHECK(r.cursorStep(s) == 15);
    // L1 / R1 leave it: a bar before it, or after it.
    d.tap(Btn::R1);
    CHECK(r.cursorTick() == 4 * kBar);
    d.tap(Btn::Left);
    d.tap(Btn::L1);
    CHECK(r.cursorTick() == 0);

    // Select + A on a clip does nothing at a tap: it takes a hold.
    r.setCursor(s, kBar, 60);
    const int depth = doc.undoDepth();
    newPattern(d);
    CHECK(doc.undoDepth() == depth);
    CHECK(s.flash == "hold to turn the pattern into notes");
    // No room for eight steps: no pattern.
    REQUIRE(doc.commit("clip", insertClip(doc.arrangement(), 1, [] {
        Clip c;
        c.start = 6 * kBar;
        c.length = kBar;
        return c;
    }(), doc)));
    r.setCursor(s, 6 * kBar - 4 * kStep, 60);
    newPattern(d);
    CHECK(s.flash == "no room for a pattern here");
}

TEST_CASE("pattern: notes go onto its steps as in the roll; a drag stays in it; step entry goes round the loop") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::R1);
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    r.setCursor(s, 0, 60);
    newPattern(d);
    REQUIRE(r.pattern(s));

    d.tap(Btn::A);                 // C4 on step 1
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.tap(Btn::Up);
    d.tap(Btn::A);                 // D4 on step 3
    CHECK(notesOf(clipOn(d, 1)) == "0+240@60 480+240@62");
    CHECK(std::string(doc.undoLabel()) == "add note");

    // Dragged, a note keeps to the pattern: not past its last step.
    for (int i = 0; i < 10; ++i) d.tap(Btn::Right);
    d.tap(Btn::A);                 // step 13
    d.down(Btn::A);
    d.frame();
    for (int i = 0; i < 6; ++i) d.tap(Btn::Right);
    d.up(Btn::A);
    d.frame();
    CHECK(notesOf(clipOn(d, 1)) == "0+240@60 480+240@62 3600+240@62");
    CHECK(r.cursorStep(s) == 15);
    REQUIRE(clipOn(d, 1)->length == kBar);   // and the pattern did not grow

    // Step entry: at the last step the cursor goes round to the first.
    d.tap(Btn::Left);              // step 15
    d.slider(true);
    d.frame();
    REQUIRE(r.stepEntry(s));
    d.tap(Btn::Down);              // C4 on 15
    CHECK(r.cursorStep(s) == 15);
    d.tap(Btn::Up);                // E4 on 16
    CHECK(r.cursorStep(s) == 0);
    CHECK(r.cursorTick() == 0);
    d.tap(Btn::B);                 // G4 on 1
    CHECK(r.cursorStep(s) == 1);
    CHECK(notesOf(clipOn(d, 1)) == "0+240@60 0+240@67 480+240@62 3360+240@60 3600+240@62 3600+240@64");
    flickStick(d, -1.f, 0.f);      // back, round the other way
    flickStick(d, -1.f, 0.f);
    CHECK(r.cursorStep(s) == 15);
    REQUIRE(clipOn(d, 1)->length == kBar);
    REQUIRE(d.doc().arrangement().tracks[1]->clips.size() == 1);
}

TEST_CASE("pattern: R2 white turns the step count, 1 to 64, a turn an undo step; orange the repeats, a push a step") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::R1);
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    r.setCursor(s, 0, 60);
    newPattern(d);
    d.tap(Btn::A);
    for (int i = 0; i < 4; ++i) d.tap(Btn::Right);
    d.tap(Btn::A);
    REQUIRE(notesOf(clipOn(d, 1)) == "0+240@60 960+240@60");

    d.down(Btn::R2);
    d.frame();
    PageModel* m = r.model();
    CHECK(std::string(m->cell(s, 0, 1, 0).name) == "step");
    CHECK(std::string(m->cell(s, 0, 1, 2).name) == "steps");
    CHECK(std::string(m->cell(s, 0, 1, 3).name) == "repeats");
    CHECK(m->cell(s, 0, 1, 2).steps == 0);   // a rate, not a list
    CHECK(m->text(s, 0, 1, 0) == "1/16");
    CHECK(m->text(s, 0, 1, 2) == "16 steps");
    CHECK(m->text(s, 0, 1, 3) == "1 time");
    // A short push is one step more: 17, an odd count, which plays a bar and a step. More steps
    // repeat the pattern into the new ones: step 17 is step 1 again.
    const int depth = doc.undoDepth();
    push(d, true, 1.f, 0.f, 3);
    const Clip* p = clipOn(d, 1);
    REQUIRE(p);
    CHECK(p->steps == 17);
    CHECK(p->length == 17 * kStep);
    CHECK(notesOf(p) == "0+240@60 960+240@60 3840+240@60");
    CHECK(doc.undoDepth() == depth + 1);
    // Held, it goes on at twelve steps a second: 80 frames from 17 are sixteen more, 33. One
    // turn, one undo step, whatever it passed.
    push(d, true, 1.f, 0.f, 80);
    p = clipOn(d, 1);
    CHECK(p->steps == 33);
    CHECK(doc.undoDepth() == depth + 2);
    CHECK(std::string(doc.undoLabel()) == "pattern steps");
    // Step 17 took step 1's note when there were 17; the second pass of those is steps 18 to 33.
    CHECK(notesOf(p) == "0+240@60 960+240@60 3840+240@60 4080+240@60 5040+240@60");
    d.tap(Btn::F2);                // undo: back to 17
    CHECK(clipOn(d, 1)->steps == 17);
    // Down to 32 and then on down within one turn: what it passes over comes back if it turns
    // back, as it works from where the turn began.
    d.tap(Btn::F2);
    REQUIRE(clipOn(d, 1)->steps == 16);
    push(d, true, 1.f, 0.f, 80);   // 16 more: 32 steps, the pattern written twice
    p = clipOn(d, 1);
    CHECK(p->steps == 32);
    CHECK(p->length == 2 * kBar);
    CHECK(notesOf(p) == "0+240@60 960+240@60 3840+240@60 4800+240@60");
    push(d, true, -1.f, 0.f, 118);   // 24 fewer: 8 steps, the second beat's note gone
    p = clipOn(d, 1);
    CHECK(p->steps == 8);
    CHECK(notesOf(p) == "0+240@60 960+240@60");
    CHECK(p->length == 2 * kBar);  // kept: it plays four times now
    CHECK(m->text(s, 0, 1, 3) == "4 times");
    CHECK(s.flash.find("the rest are gone") != std::string::npos);

    // Orange: one repeat more for each push; never over the next clip.
    REQUIRE(doc.commit("clip", insertClip(doc.arrangement(), 1, [] {
        Clip c;
        c.start = 3 * kBar;
        c.length = kBar;
        return c;
    }(), doc)));
    d.frame();
    push(d, true, 0.f, 1.f, 3);
    CHECK(clipOn(d, 1)->length == 5 * kBar / 2);
    push(d, true, 0.f, 1.f, 3);
    CHECK(clipOn(d, 1)->length == 3 * kBar);
    push(d, true, 0.f, 1.f, 3);
    CHECK(clipOn(d, 1)->length == 3 * kBar);
    CHECK(s.flash == "no room: the next clip is in the way");
    push(d, true, 0.f, -1.f, 3);
    CHECK(clipOn(d, 1)->length == 5 * kBar / 2);
    d.up(Btn::R2);
    d.frame();
    // Each was an undo step.
    d.tap(Btn::F2);
    CHECK(clipOn(d, 1)->length == 3 * kBar);
}

TEST_CASE("pattern: Select + A held turns a clip into a pattern, and a pattern back into notes") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::R1);
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    Clip c;
    c.start = 0;
    c.length = 2 * kBar;
    Note n;
    n.length = int32_t(kStep);
    n.pitch = 60;
    n.start = 0;
    c.notes.push_back(n);
    n.start = int32_t(4 * kStep + 70);   // off the steps
    n.pitch = 64;
    c.notes.push_back(n);
    n.start = int32_t(kBar + kStep);     // after the first bar
    n.pitch = 67;
    c.notes.push_back(n);
    REQUIRE(doc.commit("clip", insertClip(doc.arrangement(), 1, c, doc)));
    d.frame();
    r.setCursor(s, 0, 60);
    CHECK_FALSE(r.pattern(s));

    d.holdChord(Btn::Select, Btn::A);
    const Clip* p = clipOn(d, 1);
    REQUIRE(p);
    CHECK(isPattern(*p));
    CHECK(p->length == 2 * kBar);
    CHECK(notesOf(p) == "0+240@60 960+240@64");
    CHECK(std::string(doc.undoLabel()) == "make pattern");
    CHECK(s.flash == "pattern: 1 note past its loop gone");
    CHECK(r.pattern(s));

    d.holdChord(Btn::Select, Btn::A);
    p = clipOn(d, 1);
    CHECK_FALSE(isPattern(*p));
    CHECK(notesOf(p) == "0+240@60 960+240@64 3840+240@60 4800+240@64");
    CHECK(std::string(doc.undoLabel()) == "pattern to notes");
    d.tap(Btn::F2);
    CHECK(isPattern(*clipOn(d, 1)));
}

TEST_CASE("pattern: lock mode locks the cursor's step, a page of the sound at a time; Select + colour and B held clear") {
    TempDir dir;
    Driver d(dir.path);
    toNotes(d);                    // track 1: Tide with its effects
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    r.setCursor(s, 0, 60);

    // Outside a pattern there is no lock mode.
    d.tap(Btn::L3);
    CHECK_FALSE(r.lockMode());
    CHECK(s.flash == "locks are for patterns: select + a makes one");

    newPattern(d);
    for (int i = 0; i < 4; ++i) {
        d.tap(Btn::A);
        d.tap(Btn::Right);
        d.tap(Btn::Right);
        d.tap(Btn::Right);
        d.tap(Btn::Right);
    }
    REQUIRE(clipOn(d, 0)->notes.size() == 4);
    r.setCursor(s, 4 * kStep, 60);   // step 5

    d.tap(Btn::L3);
    REQUIRE(r.lockMode());
    // Lock mode opens on the step page (chance and ratchet); R1 turns to the sound's first.
    CHECK(r.lockPage() == 0);
    CHECK(r.stepPage());
    CHECK(d.core().desk().current().page == 1);
    d.tap(Btn::R1);
    CHECK(r.lockPage() == 1);
    CHECK_FALSE(r.stepPage());
    const ModuleInfo* tide = d.core().registry().find(doc.project().sounds[0].instrument.id.c_str());
    REQUIRE(tide);
    CHECK(r.lockPageCount(s) >= 1 + tide->pageCount);
    PageModel* m = r.model();
    const int page = d.core().desk().current().page;
    REQUIRE(page == 2);
    CHECK(std::string(m->cell(s, page, 0, 1).name) == tide->pages[0].main[1].name);
    CHECK(has(captions(d), "lock the step"));
    CHECK(has(captions(d), "hear"));
    CHECK(has(captions(d), "locks off"));

    // The left stick, left and right: the blue parameter, locked on step 5 only.
    const float own = doc.project().sounds[0].instrument.params[0];
    const int depth = doc.undoDepth();
    push(d, false, 1.f, 0.f, 20);
    const Clip* p = clipOn(d, 0);
    const float locked = lockAt(*p, 4, kSlotInstrument, 0);
    CHECK(locked > own + 0.1f);
    CHECK(lockAt(*p, 3, kSlotInstrument, 0) == kNoLock);
    CHECK(lockAt(*p, 5, kSlotInstrument, 0) == kNoLock);
    CHECK(doc.project().sounds[0].instrument.params[0] == own);   // the sound itself is as it was
    CHECK(doc.undoDepth() == depth + 1);
    CHECK(std::string(doc.undoLabel()) == "lock");
    // The cell shows the lock, marked; another turn is another undo step.
    CHECK(m->norm(s, page, 0, 0) == locked);
    push(d, false, 1.f, 0.f, 5);
    CHECK(doc.undoDepth() == depth + 2);
    CHECK(lockAt(*clipOn(d, 0), 4, kSlotInstrument, 0) > locked);

    // The D-pad goes round the loop in lock mode; the lock stays on step 5.
    d.tap(Btn::Left);
    CHECK(r.cursorStep(s) == 3);
    CHECK(m->norm(s, page, 0, 0) == own);
    r.setCursor(s, 15 * kStep, 60);
    d.tap(Btn::Right);
    CHECK(r.cursorStep(s) == 0);
    CHECK(r.lockMode());

    // R1: the next page. Its own parameters lock the same way.
    r.setCursor(s, 4 * kStep, 60);
    d.tap(Btn::R1);
    CHECK(r.lockPage() == 2);
    CHECK(d.core().desk().current().page == 3);
    push(d, true, 0.f, 1.f, 10);   // orange of page 2: parameter 8 + 3
    CHECK(lockAt(*clipOn(d, 0), 4, kSlotInstrument, 11) != kNoLock);
    // On through the instrument's pages to the effects'.
    if (r.lockPageCount(s) > 1 + tide->pageCount) {
        for (int i = 1; i < tide->pageCount; ++i) d.tap(Btn::R1);
        CHECK(r.lockPage() == 1 + tide->pageCount);
        int slot = -1;
        for (int h = 0; h < 4 && slot < 0; ++h) {
            if (!m->cell(s, d.core().desk().current().page, 0, h).name) continue;
            push(d, h >= 2, h == 0 || h == 2 ? 1.f : 0.f, h == 1 || h == 3 ? 1.f : 0.f, 10);
            for (const AutoLane& l : clipOn(d, 0)->lanes)
                if (l.slot == kSlotFx1) slot = l.slot;
        }
        CHECK(slot == kSlotFx1);
        for (int i = 0; i < tide->pageCount; ++i) d.tap(Btn::L1);
    }
    CHECK(r.lockPage() == 1);
    const uint64_t bits = lockedSteps(*clipOn(d, 0));
    CHECK(bits == (1u << 4));

    // Select + Y: blue's lock on this step goes.
    d.chord(Btn::Select, Btn::Y);
    CHECK(lockAt(*clipOn(d, 0), 4, kSlotInstrument, 0) == kNoLock);
    CHECK(std::string(doc.undoLabel()) == "clear lock");
    d.chord(Btn::Select, Btn::Y);
    CHECK(s.flash == "no lock here to clear");
    // B: a tap says to hold; held, every lock of the step goes.
    d.tap(Btn::B);
    CHECK(s.flash == "hold to clear the step's locks");
    CHECK(lockedSteps(*clipOn(d, 0)) == (1u << 4));
    d.hold(Btn::B);
    CHECK(lockedSteps(*clipOn(d, 0)) == 0u);
    CHECK(clipOn(d, 0)->lanes.empty());
    CHECK(std::string(doc.undoLabel()) == "clear step");
    d.tap(Btn::F2);
    CHECK(lockedSteps(*clipOn(d, 0)) == (1u << 4));

    // A plays the step: its note is heard.
    r.setCursor(s, 4 * kStep, 60);
    const int64_t t0 = d.heardFrames();
    d.tap(Btn::A, 6);
    CHECK(rms(d.audio(), t0, d.heardFrames()) > 0.005);
    CHECK(clipOn(d, 0)->notes.size() == 4);   // and nothing was placed

    // L3 again: back to the notes; leaving the pattern ends lock mode too.
    d.tap(Btn::L3);
    CHECK_FALSE(r.lockMode());
    d.tap(Btn::L3);
    REQUIRE(r.lockMode());
    r.setCursor(s, 3 * kBar, 60);
    d.frame();
    CHECK_FALSE(r.lockMode());
}

TEST_CASE("pattern: a drum pattern takes hits on its steps; recording over it folds what is played onto them") {
    TempDir dir;
    Driver d(dir.path);
    addFakes(d);
    {
        const ModuleInfo* info = d.core().registry().find("test.drum");
        REQUIRE(info);
        ModuleState m;
        m.id = info->id;
        defaultParams(*info, m.params.data());
        d.doc().setModule(1, kSlotInstrument, m);
        d.frames(2);
    }
    d.chord(Btn::Menu, Btn::R1);
    toNotes(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    r.setCursor(s, 0, 36);
    newPattern(d);
    REQUIRE(r.pattern(s));
    REQUIRE(doc.commit("repeats", setPatternRepeats(doc.arrangement(), clipOn(d, 1)->id, 4, doc)));
    d.frame();
    // Pads with the slider at PLAY and the tape stopped: steps, round the loop.
    d.slider(true);
    d.frame();
    d.tap(Btn::Down);              // pad 1 on step 1
    d.tap(Btn::Left);              // pad 2 on step 2
    CHECK(notesOf(clipOn(d, 1)) == "0+240@36 240+240@37");

    // Record over the pattern's third pass: what is played lands on its steps in the loop.
    s.locate(s.frameAtTick(2 * kBar));
    d.frames(2);
    d.tap(Btn::F1);
    d.frames(20);
    d.tap(Btn::Up, 4);             // pad 3, a little after the third pass began
    d.frames(10);
    d.tap(Btn::F1);
    d.tap(Btn::Start);
    d.frames(3);
    const Clip* p = clipOn(d, 1);
    REQUIRE(p);
    CHECK(isPattern(*p));
    CHECK(p->length == 4 * kBar);   // it did not grow
    bool folded = false;
    for (const Note& n : p->notes) folded = folded || (n.pitch == 38 && n.start < kBar && n.start % kStep == 0);
    CHECK(folded);
    CHECK(doc.arrangement().tracks[1]->clips.size() == 1);
}
