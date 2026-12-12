// SPDX-License-Identifier: GPL-3.0-or-later
// Patterns II in the NOTES room (wave 7): a step's length on R2 blue, a new pattern on the
// room's grid, lock mode's step page (chance and ratchet), copying a step onto a step or a run
// of them, and copying a step's locks.
#include <string>
#include <vector>

#include "doctest.h"

#include "core/slots.h"
#include "harness.h"
#include "model/pattern.h"
#include "ui/rooms/notes_room.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int64_t kStep = kPPQ / 4;

NotesRoom& roll(Driver& d) { return static_cast<NotesRoom&>(d.core().desk().roomAt(RoomId::Notes)); }

const Clip* clipOn(Driver& d, int track, size_t index = 0) {
    const auto& clips = d.doc().arrangement().tracks[size_t(track)]->clips;
    return index < clips.size() ? clips[index].get() : nullptr;
}

std::string notesOf(const Clip* c) {
    std::string s;
    if (!c) return s;
    for (const Note& n : c->notes) {
        if (!s.empty()) s += " ";
        s += std::to_string(n.start) + "+" + std::to_string(n.length) + "@" + std::to_string(int(n.pitch));
    }
    return s;
}

void push(Driver& d, bool right, float x, float y, int frames) {
    d.stick(right, x, y);
    d.frames(frames);
    d.stick(right, 0.f, 0.f);
    d.frame();
}

// Track 1 (Tide), NOTES, a sixteen-step pattern at the start with C4 on step 1 and E4 on step 3.
void patternUp(Driver& d) {
    d.chord(Btn::Menu, Btn::Left);
    REQUIRE(d.core().desk().room() == RoomId::Notes);
    NotesRoom& r = roll(d);
    r.setCursor(d.studio(), 0, 60);
    d.chord(Btn::Select, Btn::A);
    REQUIRE(r.pattern(d.studio()));
    d.tap(Btn::A);
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.tap(Btn::Up);
    d.tap(Btn::Up);
    d.tap(Btn::A);
    REQUIRE(notesOf(clipOn(d, 0)) == "0+240@60 480+240@64");
    r.setCursor(d.studio(), 0, 60);
}

}  // namespace

TEST_CASE("patterns II, room: R2 blue sets the step's length; the notes keep their steps and the passes their count") {
    TempDir dir;
    Driver d(dir.path);
    patternUp(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    REQUIRE(doc.commit("repeats", setPatternRepeats(doc.arrangement(), clipOn(d, 0)->id, 2, doc)));
    d.frame();

    d.down(Btn::R2);
    d.frame();
    PageModel* m = r.model();
    CHECK(std::string(m->cell(s, 0, 1, 0).name) == "step");
    CHECK(m->text(s, 0, 1, 0) == "1/16");
    push(d, false, -1.f, 0.f, 3);   // coarser: 1/8 triplet
    push(d, false, -1.f, 0.f, 3);   // 1/8
    CHECK(m->text(s, 0, 1, 0) == "1/8");
    const Clip* c = clipOn(d, 0);
    REQUIRE(c);
    CHECK(patternStep(*c) == kPPQ / 2);
    CHECK(c->steps == 16);
    CHECK(notesOf(c) == "0+480@60 960+480@64");
    CHECK(c->length == 4 * kBar);   // two passes still
    CHECK(std::string(doc.undoLabel()) == "step length");
    CHECK(s.flash == "steps of 1/8");
    CHECK(r.gridTicks(s) == kPPQ / 2);   // the room's grid in it is its step
    push(d, false, 1.f, 0.f, 3);
    push(d, false, 1.f, 0.f, 3);
    push(d, false, 1.f, 0.f, 3);    // finer: 1/16 triplet
    CHECK(patternStep(*clipOn(d, 0)) == kPPQ / 6);
    d.up(Btn::R2);
    d.frame();
    d.tap(Btn::F2);
    d.tap(Btn::F2);
    d.tap(Btn::F2);
    d.tap(Btn::F2);
    d.tap(Btn::F2);
    CHECK(patternStep(*clipOn(d, 0)) == kStep);
    CHECK(clipOn(d, 0)->length == 2 * kBar);
}

TEST_CASE("patterns II, room: a new pattern's steps are the room's grid") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::Left);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    s.prefs.rollGrid = kPPQ / 3;   // eighth triplets
    r.setCursor(s, kBar, 60);
    d.chord(Btn::Select, Btn::A);
    const Clip* c = clipOn(d, 0);
    REQUIRE(c);
    CHECK(isPattern(*c));
    CHECK(c->steps == 16);
    CHECK(patternStep(*c) == kPPQ / 3);
    CHECK(c->length == 16 * (kPPQ / 3));
    CHECK(s.flash == "new pattern: 16 steps of 1/8 triplet");
}

TEST_CASE("patterns II, room: lock mode's step page sets chance (blue) and ratchet (green) for the step's notes") {
    TempDir dir;
    Driver d(dir.path);
    patternUp(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    // A chord on step 1: a second note there.
    d.tap(Btn::Up);
    d.tap(Btn::A);
    REQUIRE(clipOn(d, 0)->notes.size() == 3u);
    r.setCursor(s, 0, 60);

    d.tap(Btn::L3);
    REQUIRE(r.stepPage());
    PageModel* m = r.model();
    const int page = d.core().desk().current().page;
    CHECK(page == 1);
    CHECK(std::string(m->cell(s, page, 0, 0).name) == "chance");
    CHECK(std::string(m->cell(s, page, 0, 1).name) == "ratchet");
    CHECK_FALSE(m->cell(s, page, 0, 2).name);
    CHECK(m->text(s, page, 0, 0) == "100 %");
    CHECK(m->text(s, page, 0, 1) == "off");

    // Blue, the left stick left: the chance comes down, for both notes of the step; one undo
    // step for the turn.
    const int depth = doc.undoDepth();
    push(d, false, -1.f, 0.f, 24);
    const StepPlay play = stepPlayOf(*clipOn(d, 0), 0);
    CHECK(play.chance < 75);
    CHECK(play.chance > 55);
    for (const Note& n : clipOn(d, 0)->notes) CHECK(n.chance == (n.start == 0 ? play.chance : 100));
    CHECK(doc.undoDepth() == depth + 1);
    CHECK(std::string(doc.undoLabel()) == "chance");
    // Green, the left stick up: a push a step of the ratchet.
    push(d, false, 0.f, 1.f, 3);
    push(d, false, 0.f, 1.f, 3);
    CHECK(stepPlayOf(*clipOn(d, 0), 0).ratchet == 3);
    CHECK(m->text(s, page, 0, 1) == "3 x");
    CHECK(std::string(doc.undoLabel()) == "ratchet");
    CHECK(s.flash == "ratchet: 3 times");
    // The tape now needs format 3.
    CHECK(usesStepPlay(*clipOn(d, 0)));
    // Select + Y and Select + X put them back.
    d.chord(Btn::Select, Btn::Y);
    CHECK(stepPlayOf(*clipOn(d, 0), 0).chance == 100);
    d.chord(Btn::Select, Btn::X);
    CHECK(stepPlayOf(*clipOn(d, 0), 0).ratchet == 1);
    CHECK(s.flash == "ratchet off");

    // On a step with no notes there is nothing to set: the cells are grey and say so.
    d.tap(Btn::Right);
    CHECK(r.cursorStep(s) == 1);
    CHECK(m->cell(s, page, 0, 0).inactive);
    const int before = doc.undoDepth();
    push(d, false, -1.f, 0.f, 10);
    CHECK(doc.undoDepth() == before);
    CHECK(s.flash == "nothing on this step");

    // A note put on a step with a chance takes it.
    r.setCursor(s, 0, 60);
    push(d, false, -1.f, 0.f, 24);
    const int chance = stepPlayOf(*clipOn(d, 0), 0).chance;
    REQUIRE(chance < 100);
    d.tap(Btn::L3);
    REQUIRE_FALSE(r.lockMode());
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    d.tap(Btn::A);
    for (const Note& n : clipOn(d, 0)->notes)
        if (n.start == 0) CHECK(n.chance == chance);
}

TEST_CASE("patterns II, room: Y copies a step; Select + Y lays it down and moves on, or fills a stretch") {
    TempDir dir;
    Driver d(dir.path);
    patternUp(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    {
        Clip c = *clipOn(d, 0);
        c = withStepChance(c, 0, 50);
        c = withLock(c, 0, kSlotInstrument, 0, 0.8f);
        REQUIRE(doc.commit("set up", replaceClip(doc.arrangement(), c.id, c, doc)));
        d.frame();
    }
    r.setCursor(s, 0, 60);
    d.tap(Btn::Y);
    CHECK(s.flash == "copy step 1");
    CHECK(r.clipboardHoldsSteps());
    CHECK(r.copiedSteps().count == 1);

    // Onto step 5, then 6: what was there goes; the cursor moves on each time.
    r.setCursor(s, 4 * kStep, 60);
    d.chord(Btn::Select, Btn::Y);
    CHECK(s.flash == "paste 1 step");
    CHECK(r.cursorStep(s) == 5);
    d.chord(Btn::Select, Btn::Y);
    CHECK(r.cursorStep(s) == 6);
    const Clip* c = clipOn(d, 0);
    CHECK(notesOf(c) == "0+240@60 480+240@64 960+240@60 1200+240@60");
    CHECK(stepPlayOf(*c, 4).chance == 50);
    CHECK(lockAt(*c, 4, kSlotInstrument, 0) == doctest::Approx(0.8f));
    CHECK(lockAt(*c, 5, kSlotInstrument, 0) == doctest::Approx(0.8f));
    CHECK(std::string(doc.undoLabel()) == "paste steps");

    // A stretch over steps 9 to 12, still under Select: Y fills it with copies.
    r.setCursor(s, 8 * kStep, 60);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.tap(Btn::Y);
    d.up(Btn::Select);
    d.frame();
    CHECK(s.flash == "fill steps 9 to 12");
    c = clipOn(d, 0);
    for (int st = 8; st < 12; ++st) {
        CAPTURE(st);
        CHECK(stepPlayOf(*c, st).notes == 1);
        CHECK(stepPlayOf(*c, st).chance == 50);
        CHECK(lockAt(*c, st, kSlotInstrument, 0) == doctest::Approx(0.8f));
    }
    CHECK(stepPlayOf(*c, 12).notes == 0);
    CHECK(std::string(doc.undoLabel()) == "fill steps");
    // The filled steps' notes are the selection now.
    CHECK(r.selection().size() == 4u);

    // Off the pattern, steps go down as plain notes.
    d.tap(Btn::Select);   // let the selection go
    r.setCursor(s, 2 * kBar, 60);
    REQUIRE_FALSE(r.pattern(s));
    d.chord(Btn::Select, Btn::Y);
    const Clip* plain = clipOn(d, 0, 1);
    REQUIRE(plain);
    REQUIRE(plain->notes.size() == 1u);
    CHECK(plain->notes[0].chance == 100);
    CHECK(plain->lanes.empty());
}

TEST_CASE("patterns II, room: in lock mode Y copies a step's locks and X lays them on, step after step") {
    TempDir dir;
    Driver d(dir.path);
    patternUp(d);
    NotesRoom& r = roll(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    d.tap(Btn::L3);
    d.tap(Btn::R1);   // the instrument's first page
    REQUIRE(r.lockPage() == 1);
    push(d, false, 1.f, 0.f, 20);   // a lock on step 1's blue parameter
    const float locked = lockAt(*clipOn(d, 0), 0, kSlotInstrument, 0);
    REQUIRE(locked >= 0.f);
    d.tap(Btn::Y);
    CHECK(s.flash == "copy 1 lock");
    CHECK(r.copiedLocks().locks.size() == 1u);

    d.tap(Btn::Right);
    d.tap(Btn::Right);   // step 3, which has a note: it keeps it
    d.tap(Btn::X);
    CHECK(r.cursorStep(s) == 3);
    CHECK(lockAt(*clipOn(d, 0), 2, kSlotInstrument, 0) == locked);
    CHECK(std::string(doc.undoLabel()) == "paste locks");
    d.tap(Btn::X);
    CHECK(lockAt(*clipOn(d, 0), 3, kSlotInstrument, 0) == locked);
    CHECK(r.cursorStep(s) == 4);
    CHECK(notesOf(clipOn(d, 0)) == "0+240@60 480+240@64");
    // A lock goes only onto the module it was set on: another instrument takes none.
    ModuleState other = doc.project().sounds[0].instrument;
    other.id = "nami.halyard";
    doc.setModule(0, kSlotInstrument, other);
    d.frames(2);
    d.tap(Btn::X);
    CHECK(lockAt(*clipOn(d, 0), 4, kSlotInstrument, 0) == kNoLock);
    CHECK(s.flash == "1 lock left out: another module");
}
