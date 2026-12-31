// SPDX-License-Identifier: GPL-3.0-or-later
// The quick slots through the real app: the eight buttons with Select held in PLAY, the PATCH
// page's slot cell, what a switch does to undo and to what is held, and two of the SOUND room's
// smaller manners (L2 keeps row 2 in sight, Y opens the record panel).
#include <algorithm>
#include <ostream>   // doctest prints the pointers the checks compare
#include <string>
#include <vector>

#include "doctest.h"
#include "harness.h"
#include "model/compare.h"
#include "model/document.h"
#include "ui/rooms/desk.h"
#include "ui/sound/quick_slots.h"

using namespace nr;
using namespace nrtest;

namespace {

const Sound& sound(Driver& d) { return d.doc().project().sounds[(size_t)d.doc().project().focusTrack]; }
const SoundPtr& slot(Driver& d, int k) {
    return d.doc().project().quick[(size_t)d.doc().project().focusTrack][(size_t)k];
}
Room& room(Driver& d) { return d.core().desk().current(); }
std::string pageName(Driver& d) { return room(d).model()->pageName(d.studio(), room(d).page); }
void goToPage(Driver& d, const char* name) {
    for (int i = 0; i < 12 && pageName(d) != name; ++i) d.tap(Btn::R1);
    REQUIRE(pageName(d) == name);
}
void nextPatch(Driver& d) { d.chord(Btn::Select, Btn::Right); }

// Three patches in slots 1, 2, and 5 (Down, Left, B), filled from PLAY.
void fillThree(Driver& d, std::vector<Sound>& kept) {
    const Btn buttons[3] = {Btn::Down, Btn::Left, Btn::B};
    for (Btn b : buttons) {
        d.slider(false);
        d.frames(2);
        nextPatch(d);
        d.slider(true);
        d.frames(2);
        d.chord(Btn::Select, b);
        kept.push_back(sound(d));
    }
}

}  // namespace

TEST_CASE("quick slots: Select + a button keeps the sound in an empty slot, and puts a filled one on") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    d.frames(5);
    std::vector<Sound> kept;
    fillThree(d, kept);
    REQUIRE(slot(d, 0) != nullptr);
    REQUIRE(slot(d, 1) != nullptr);
    REQUIRE(slot(d, 4) != nullptr);
    CHECK(slot(d, 2) == nullptr);
    CHECK(d.studio().flash == "kept in slot 5: " + kept[2].name);
    const int steps = d.doc().undoDepth();

    // The press switches, not the release, and plays no note.
    d.seconds(1.0);
    const int64_t quiet = d.heardFrames();
    d.down(Btn::Select);
    d.frames(2);
    d.down(Btn::Down);
    d.frame();
    CHECK(equal(sound(d), kept[0]));
    CHECK(d.studio().flash == "slot 1: " + kept[0].name);
    d.frames(10);
    d.up(Btn::Down);
    d.tap(Btn::Left);
    CHECK(equal(sound(d), kept[1]));
    d.up(Btn::Select);
    d.frames(5);
    CHECK(peakAbs(d.audio(), quiet, d.heardFrames()) < 0.01);
    // Let go, the buttons are keys again.
    const int64_t from = d.heardFrames();
    d.tap(Btn::Down, 20);
    CHECK(peakAbs(d.audio(), from, d.heardFrames()) > 0.01);

    // The two switches are one undo step; the sound before them comes back.
    CHECK(d.doc().undoDepth() == steps + 1);
    d.tap(Btn::F2);
    CHECK(equal(sound(d), kept[2]));

    // A tweak since the switch is not lost: the next switch is a step of its own.
    d.chord(Btn::Select, Btn::Down);
    d.doc().setParam(0, 0, 1, 0.123f);
    d.frame();
    const Sound tweaked = sound(d);
    d.chord(Btn::Select, Btn::Left);
    CHECK(d.doc().undoDepth() == steps + 2);
    d.tap(Btn::F2);
    CHECK(equal(sound(d), tweaked));
}

TEST_CASE("quick slots: each track has its own; the surface and the perform page stay with the track") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    d.frames(5);
    std::vector<Sound> kept;
    fillThree(d, kept);
    d.doc().setFocusTrack(1);
    d.frames(2);
    CHECK(slot(d, 0) == nullptr);
    d.doc().setFocusTrack(0);
    PerformSettings perform;
    perform.arp = ArpMode::Up;
    d.doc().setSoundPerform(0, perform);
    d.doc().setSoundSurface(0, PlaySurface::Chords);
    d.frames(2);
    // On the chord surface Select alone is the progression list's.
    d.chord(Btn::Select, Btn::Down);
    CHECK(equal(sound(d).instrument, kept[2].instrument));
    d.down(Btn::Select);
    d.down(Btn::R2);
    d.frames(2);
    CHECK(quickLayer(d.studio()));
    d.tap(Btn::Down);
    d.up(Btn::R2);
    d.up(Btn::Select);
    d.frames(2);
    CHECK(equal(sound(d).instrument, kept[0].instrument));
    CHECK(sound(d).surface == PlaySurface::Chords);
    CHECK(sound(d).perform.arp == ArpMode::Up);
}

TEST_CASE("quick slots: an arpeggio runs on into another instrument, and keys let go after a switch hang no note") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    d.frames(5);
    d.chord(Btn::Select, Btn::Up);   // the next instrument on ENGINE
    d.slider(true);
    d.frames(2);
    d.chord(Btn::Select, Btn::Down);
    d.slider(false);
    d.frames(2);
    d.chord(Btn::Select, Btn::Down);
    d.slider(true);
    d.frames(2);
    d.chord(Btn::Select, Btn::Left);
    REQUIRE(slot(d, 0) != nullptr);
    REQUIRE(slot(d, 1) != nullptr);
    REQUIRE(slot(d, 0)->instrument.id != slot(d, 1)->instrument.id);
    PerformSettings perform;
    perform.arp = ArpMode::Up;
    d.doc().setSoundPerform(0, perform);
    d.frames(2);
    d.down(Btn::A);
    d.down(Btn::X);
    d.seconds(0.5);
    d.down(Btn::Select);
    d.tap(Btn::Down);
    d.up(Btn::Select);
    d.seconds(0.5);
    const int64_t from = d.heardFrames();
    d.seconds(1.0);
    CHECK(peakAbs(d.audio(), from, d.heardFrames()) > 0.02);   // still stepping, in the new sound
    d.up(Btn::A);
    d.up(Btn::X);
    d.seconds(6.0);
    const int64_t end = d.heardFrames();
    CHECK(peakAbs(d.audio(), end - kSampleRate / 2, end) < 0.01);
}

TEST_CASE("quick slots: the PATCH page picks a slot, Select + A keeps (held over a full one), Select + B held empties") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    d.frames(5);
    goToPage(d, "patch");
    PageModel& m = *room(d).model();
    CHECK(m.cell(d.studio(), room(d).page, 0, 2).name == std::string("slot"));
    d.chord(Btn::Select, Btn::Down);   // Select + down: the next slot
    CHECK(m.text(d.studio(), room(d).page, 0, 2) == "2");
    d.stick(true, 1.f, 0.f);           // and so does the white cell
    d.frames(2);
    d.stick(true, 0.f, 0.f);
    d.frames(2);
    CHECK(m.text(d.studio(), room(d).page, 0, 2) == "3");
    const Sound first = sound(d);
    const int steps = d.doc().undoDepth();
    d.chord(Btn::Select, Btn::A);
    REQUIRE(slot(d, 2) != nullptr);
    CHECK(sameAsSlot(first, *slot(d, 2)));
    CHECK(equal(sound(d), first));     // A with Select loads nothing
    CHECK(d.doc().undoDepth() == steps);

    nextPatch(d);
    d.chord(Btn::Select, Btn::A);
    CHECK(d.studio().flash == "hold to replace slot 3");
    CHECK(sameAsSlot(first, *slot(d, 2)));
    d.holdChord(Btn::Select, Btn::A);
    CHECK(sameAsSlot(sound(d), *slot(d, 2)));

    d.chord(Btn::Select, Btn::B);
    CHECK(d.studio().flash == "hold to empty slot 3");
    CHECK(slot(d, 2) != nullptr);
    // Select let go before the ring is full: nothing is emptied.
    d.down(Btn::Select);
    d.down(Btn::B);
    d.frames(10);
    d.up(Btn::Select);
    d.frames(40);
    d.up(Btn::B);
    d.frames(2);
    CHECK(slot(d, 2) != nullptr);
    d.holdChord(Btn::Select, Btn::B);
    CHECK(slot(d, 2) == nullptr);
}

TEST_CASE("quick slots: they are on the tape when it is opened again") {
    TempDir dir;
    std::vector<Sound> kept;
    {
        Driver d(dir.path, false, NR_ASSET_DIR);
        d.frames(5);
        fillThree(d, kept);
        d.destroy();
    }
    Driver d(dir.path, false, NR_ASSET_DIR);
    d.frames(5);
    REQUIRE(slot(d, 1) != nullptr);
    CHECK(sameAsSlot(kept[1], *slot(d, 1)));
    CHECK(slot(d, 1)->name == kept[1].name);
}

TEST_CASE("sound room: L2 held to try a sound keeps the second row and depth mode as they were") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    d.frames(5);
    d.tap(Btn::R2);
    REQUIRE(d.studio().altRow);
    d.down(Btn::L2);
    d.frames(3);
    CHECK(d.studio().play);
    CHECK(d.studio().altRow);
    const Sound before = sound(d);
    d.stick(false, 1.f, 0.f);   // the sticks play: nothing on the row moves
    d.frames(10);
    d.stick(false, 0.f, 0.f);
    CHECK(equal(sound(d), before));
    d.up(Btn::L2);
    d.frames(3);
    CHECK(d.studio().altRow);

    auto depthMode = [&] {
        std::vector<kit::Hint> hints;
        d.core().desk().hints(hints);
        return std::any_of(hints.begin(), hints.end(), [](const kit::Hint& h) { return h.caption == "tap: done"; });
    };
    d.tap(Btn::L3);
    REQUIRE(depthMode());
    const std::string shown = room(d).model()->text(d.studio(), room(d).page, 0, 0);
    d.down(Btn::L2);
    d.frames(3);
    CHECK(room(d).model()->text(d.studio(), room(d).page, 0, 0) == shown);
    d.up(Btn::L2);
    d.frames(3);
    CHECK(depthMode());
    // The slider at PLAY still ends it.
    d.slider(true);
    d.frames(3);
    d.slider(false);
    d.frames(3);
    CHECK_FALSE(depthMode());
}

TEST_CASE("sound room: an empty effect slot steps one place at a time, both ways") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    d.frames(5);
    goToPage(d, "fx 2");
    REQUIRE(sound(d).fx[1].id.empty());
    d.chord(Btn::Select, Btn::Up);
    CHECK(sound(d).fx[1].id == d.core().registry().at(ModuleKind::Effect, 0)->id);
    d.chord(Btn::Select, Btn::Down);
    CHECK(sound(d).fx[1].id.empty());
    d.chord(Btn::Select, Btn::Down);
    CHECK(sound(d).fx[1].id ==
          d.core().registry().at(ModuleKind::Effect, d.core().registry().count(ModuleKind::Effect) - 1)->id);
    // Two presses with Select held down throughout, as the scripts do.
    d.chord(Btn::Select, Btn::Up);
    REQUIRE(sound(d).fx[1].id.empty());
    d.down(Btn::Select);
    d.frames(2);
    d.tap(Btn::Up);
    CHECK(sound(d).fx[1].id == d.core().registry().at(ModuleKind::Effect, 0)->id);
    d.tap(Btn::Up);
    CHECK(sound(d).fx[1].id == d.core().registry().at(ModuleKind::Effect, 1)->id);
    d.up(Btn::Select);
    d.frame();
}

TEST_CASE("system sheet: it stays up when an export starts, so B closes it and does nothing in the room") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    d.frames(5);
    d.tap(Btn::Menu);
    REQUIRE(d.app().selectSheetRow("export mix"));
    d.tap(Btn::A);
    CHECK(d.core().desk().sheetOpen());
    const int page = room(d).page;
    d.tap(Btn::B);
    CHECK_FALSE(d.core().desk().sheetOpen());
    CHECK(room(d).page == page);
}
