// SPDX-License-Identifier: GPL-3.0-or-later
// The control refinements from the first play-through on the Brick Pro: the second row as a
// toggle in SOUND, rooms by a flick of a stick, the D-pad nudging the last-touched parameter,
// swapping modules with Select + D-pad without losing their settings, the note layouts, and
// the pads surface.
#include <cmath>
#include <string>
#include <vector>

#include "doctest.h"

#include "engines/cove.h"
#include "engines/poly_synth.h"
#include "engines/tide.h"
#include "fake_drum.h"
#include "harness.h"

using namespace nr;
using namespace nrtest;

namespace {

const ModuleState& instrument(Driver& d, int track) { return d.doc().project().sounds[(size_t)track].instrument; }

// Select + D-pad down until the focused track's instrument is `id`.
void cycleInstrumentTo(Driver& d, const char* id) {
    for (int i = 0; i < 40 && instrument(d, d.doc().project().focusTrack).id != id; ++i) d.chord(Btn::Select, Btn::Down);
    REQUIRE(instrument(d, d.doc().project().focusTrack).id == id);
}

// A flick: the stick out and back, a few frames each way.
void flick(Driver& d, bool right, float x, float y) {
    d.stick(right, x, y);
    d.frames(2);
    d.stick(right, 0.f, 0.f);
    d.frames(2);
}

}  // namespace

TEST_CASE("sound: R2 toggles the second row and it resets with the page and the room") {
    TempDir dir;
    Driver d(dir.path);
    Desk& desk = d.core().desk();
    REQUIRE(desk.room() == RoomId::Sound);
    CHECK_FALSE(d.studio().altRow);

    d.tap(Btn::R2);
    CHECK(d.studio().altRow);       // on, with R2 let go
    d.frames(30);
    CHECK(d.studio().altRow);
    // The sticks now move the second row: blue is detune.
    const float detune0 = instrument(d, 0).params[Tide::kDetune];
    const float shape0 = instrument(d, 0).params[Tide::kShape];
    d.stick(false, 1.f, 0.f);
    d.frames(12);
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(instrument(d, 0).params[Tide::kDetune] > detune0 + 0.1f);
    CHECK(instrument(d, 0).params[Tide::kShape] == shape0);
    d.tap(Btn::R2);
    CHECK_FALSE(d.studio().altRow);

    // A page turn goes back to the main row.
    d.tap(Btn::R2);
    REQUIRE(d.studio().altRow);
    d.tap(Btn::R1);
    CHECK(desk.current().page == 1);
    CHECK_FALSE(d.studio().altRow);

    // So does leaving the room and coming back.
    d.tap(Btn::R2);
    REQUIRE(d.studio().altRow);
    d.chord(Btn::Menu, Btn::Right);
    REQUIRE(desk.room() == RoomId::Tape);
    CHECK_FALSE(d.studio().altRow);
    d.chord(Btn::Menu, Btn::Up);
    REQUIRE(desk.room() == RoomId::Sound);
    CHECK_FALSE(d.studio().altRow);

    // A page with one row has nothing to toggle to: FX 2 is empty.
    d.tap(Btn::R1);
    d.tap(Btn::R1);
    REQUIRE(desk.current().page == 3);
    d.tap(Btn::R2);
    CHECK_FALSE(d.studio().altRow);
}

TEST_CASE("tape and mix: R2 still shows the second row only while held; PLAY still borrows EDIT") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::Right);
    d.tap(Btn::R2);
    CHECK_FALSE(d.studio().altRow);
    d.down(Btn::R2);
    d.frame();
    CHECK(d.studio().altRow);
    d.up(Btn::R2);
    d.frame();
    CHECK_FALSE(d.studio().altRow);

    d.chord(Btn::Menu, Btn::Down);
    REQUIRE(d.core().desk().room() == RoomId::Mix);
    d.down(Btn::R2);
    d.frame();
    CHECK(d.studio().altRow);
    d.up(Btn::R2);
    d.frame();
    CHECK_FALSE(d.studio().altRow);

    // In SOUND with the slider at PLAY, R2 is the borrow, not the toggle.
    d.chord(Btn::Menu, Btn::Up);
    d.slider(true);
    d.frame();
    d.down(Btn::R2);
    d.frame();
    CHECK_FALSE(d.studio().play);
    CHECK_FALSE(d.studio().altRow);
    d.up(Btn::R2);
    d.frame();
    CHECK(d.studio().play);
    d.slider(false);
    d.frame();
    CHECK_FALSE(d.studio().altRow);   // and it toggled nothing
}

TEST_CASE("rooms: a stick flick with Menu held picks a room, once per flick") {
    TempDir dir;
    Driver d(dir.path);
    Desk& desk = d.core().desk();
    d.down(Btn::Menu);
    d.frame();
    flick(d, false, 1.f, 0.f);    // left stick right: TAPE
    CHECK(desk.room() == RoomId::Tape);
    flick(d, true, 0.f, -1.f);    // right stick down: MIX
    CHECK(desk.room() == RoomId::Mix);
    flick(d, false, -0.9f, 0.3f); // mostly left: NOTES
    CHECK(desk.room() == RoomId::Notes);
    flick(d, true, 0.2f, 0.8f);   // mostly up: SOUND
    CHECK(desk.room() == RoomId::Sound);

    // Under 0.6 is not a flick.
    flick(d, false, 0.55f, 0.f);
    CHECK(desk.room() == RoomId::Sound);

    // Held over, it picks once; it must come back under 0.3 before it picks again.
    d.stick(false, 1.f, 0.f);
    d.frames(3);
    CHECK(desk.room() == RoomId::Tape);
    d.tap(Btn::Up);               // the D-pad still works: SOUND
    CHECK(desk.room() == RoomId::Sound);
    d.frames(20);                 // the stick is still held right: no second pick
    CHECK(desk.room() == RoomId::Sound);
    d.stick(false, 0.4f, 0.f);    // not far enough back
    d.frames(2);
    d.stick(false, 1.f, 0.f);
    d.frames(2);
    CHECK(desk.room() == RoomId::Sound);
    d.stick(false, 0.1f, 0.f);
    d.frames(2);
    d.stick(false, 1.f, 0.f);
    d.frames(2);
    CHECK(desk.room() == RoomId::Tape);
    d.stick(false, 0.f, 0.f);
    d.up(Btn::Menu);
    d.frame();
    CHECK_FALSE(desk.sheetOpen());   // Menu was used

    // A Menu tap with no pick still opens the sheet; a flick while it is open closes it.
    d.tap(Btn::Menu);
    CHECK(desk.sheetOpen());
    d.down(Btn::Menu);
    d.frame();
    flick(d, false, 0.f, 1.f);
    d.up(Btn::Menu);
    d.frame();
    CHECK(desk.room() == RoomId::Sound);
    CHECK_FALSE(desk.sheetOpen());

    // A stick that was already pushed when Menu went down is not a flick.
    d.stick(true, 1.f, 0.f);
    d.frames(2);
    d.down(Btn::Menu);
    d.frames(3);
    CHECK(desk.room() == RoomId::Sound);
    d.stick(true, 0.f, 0.f);
    d.up(Btn::Menu);
    d.frame();
    // And without Menu the sticks never change the room.
    flick(d, false, 1.f, 0.f);
    CHECK(desk.room() == RoomId::Sound);
}

TEST_CASE("sound: the D-pad nudges the last-touched parameter, blue to start with") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::R1);   // track 2: no effects
    Desk& desk = d.core().desk();
    REQUIRE(desk.room() == RoomId::Sound);
    CHECK(desk.nudgeHue() == 0);
    const float shape0 = instrument(d, 1).params[Tide::kShape];
    d.tap(Btn::Right);
    CHECK(instrument(d, 1).params[Tide::kShape] == doctest::Approx(shape0 + 0.005f).epsilon(0.0001));
    d.tap(Btn::Up);
    CHECK(instrument(d, 1).params[Tide::kShape] == doctest::Approx(shape0 + 0.055f).epsilon(0.0001));
    d.tap(Btn::Left);
    d.tap(Btn::Down);
    CHECK(instrument(d, 1).params[Tide::kShape] == doctest::Approx(shape0).epsilon(0.0001));

    // A stick touches its cell: green (cutoff) is the one nudged from now on.
    const float cutoff0 = instrument(d, 1).params[Tide::kCutoff];
    d.stick(false, 0.f, 0.3f);
    d.frames(3);
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(desk.nudgeHue() == 1);
    const float cutoff1 = instrument(d, 1).params[Tide::kCutoff];
    CHECK(cutoff1 > cutoff0);
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    CHECK(instrument(d, 1).params[Tide::kCutoff] == doctest::Approx(cutoff1 + 0.01f).epsilon(0.0001));
    CHECK(instrument(d, 1).params[Tide::kShape] == doctest::Approx(shape0).epsilon(0.0001));

    // Tapping a colour button touches its cell without changing it.
    const float sweep0 = instrument(d, 1).params[Tide::kSweep];
    d.tap(Btn::A);
    CHECK(desk.nudgeHue() == 3);
    CHECK(instrument(d, 1).params[Tide::kSweep] == sweep0);
    d.tap(Btn::Down);
    CHECK(instrument(d, 1).params[Tide::kSweep] == doctest::Approx(sweep0 - 0.05f).epsilon(0.0001));

    // Hold-a-colour + D-pad works as before, and leaves that colour the last touched.
    d.down(Btn::Y);
    d.frame();
    d.tap(Btn::Right);
    d.up(Btn::Y);
    d.frame();
    CHECK(instrument(d, 1).params[Tide::kShape] == doctest::Approx(shape0 + 0.005f).epsilon(0.0001));
    CHECK(desk.nudgeHue() == 0);

    // The second row is nudged while it shows; a new page starts at blue again.
    d.tap(Btn::A);
    d.tap(Btn::R2);
    const float drive0 = instrument(d, 1).params[Tide::kDrive];
    d.tap(Btn::Right);
    CHECK(instrument(d, 1).params[Tide::kDrive] == doctest::Approx(drive0 + 0.005f).epsilon(0.0001));
    d.tap(Btn::R1);   // AMP
    CHECK(desk.nudgeHue() == 0);
    const float attack0 = instrument(d, 1).params[kAmpAttack];
    d.tap(Btn::Right);
    CHECK(instrument(d, 1).params[kAmpAttack] == doctest::Approx(attack0 + 0.005f).epsilon(0.0001));

    // The marked cell is the one drawn with the mark, and no arrangement step was made.
    CHECK(d.doc().undoDepth() == 0);
}

TEST_CASE("tape: the D-pad keeps its own meaning outside SOUND") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::Right);
    const float rate = d.doc().project().tapeRate;
    d.tap(Btn::Right);   // a bar on, not a nudge
    d.frames(2);
    CHECK(d.studio().live.tapeFrame == 4 * kPPQ * 30);
    CHECK(d.doc().project().tapeRate == rate);
}

TEST_CASE("sound: swapping a module away and back keeps its settings, through undo and redo") {
    TempDir dir;
    Driver d(dir.path);
    addFakes(d);
    d.chord(Btn::Menu, Btn::R1);   // track 2
    REQUIRE(instrument(d, 1).id == "nami.tide");

    // Tide, set a certain way.
    d.doc().setParam(1, kSlotInstrument, Tide::kShape, 0.81f);
    d.doc().setParam(1, kSlotInstrument, Tide::kCutoff, 0.23f);
    d.frame();

    // One step up the list is some other instrument (whichever is registered after Tide). It
    // arrives at its defaults the first time; set its first parameter too.
    d.chord(Btn::Select, Btn::Up);
    const std::string other = instrument(d, 1).id;
    REQUIRE(other != "nami.tide");
    CHECK(std::string(d.doc().undoLabel()) == "instrument");
    const ModuleInfo* info = d.core().registry().find(other.c_str());
    REQUIRE(info);
    int p0 = -1;
    for (int i = 0; i < kParamsPerModule && p0 < 0; ++i)
        if (paramAt(*info, i)) p0 = i;
    REQUIRE(p0 >= 0);
    float defaults[kParamsPerModule];
    defaultParams(*info, defaults);
    CHECK(instrument(d, 1).params[(size_t)p0] == doctest::Approx(defaults[p0]));
    d.doc().setParam(1, kSlotInstrument, p0, 0.9f);
    d.frame();

    // Back to Tide: as it was left. And away again: the other one as that was left.
    d.chord(Btn::Select, Btn::Down);
    REQUIRE(instrument(d, 1).id == "nami.tide");
    CHECK(instrument(d, 1).params[Tide::kShape] == doctest::Approx(0.81f));
    CHECK(instrument(d, 1).params[Tide::kCutoff] == doctest::Approx(0.23f));
    d.chord(Btn::Select, Btn::Up);
    REQUIRE(instrument(d, 1).id == other);
    CHECK(instrument(d, 1).params[(size_t)p0] == doctest::Approx(0.9f));

    // Change it once more, then undo the swap: Tide is back as it was, and the other one's
    // latest settings are remembered for when it returns.
    d.doc().setParam(1, kSlotInstrument, p0, 0.12f);
    d.frame();
    d.tap(Btn::F2);
    REQUIRE(instrument(d, 1).id == "nami.tide");
    CHECK(instrument(d, 1).params[Tide::kShape] == doctest::Approx(0.81f));
    d.doc().setParam(1, kSlotInstrument, Tide::kShape, 0.4f);   // Tide moves on
    d.frame();
    d.chord(Btn::Select, Btn::Up);
    REQUIRE(instrument(d, 1).id == other);
    CHECK(instrument(d, 1).params[(size_t)p0] == doctest::Approx(0.12f));
    d.chord(Btn::Select, Btn::Down);
    REQUIRE(instrument(d, 1).id == "nami.tide");
    CHECK(instrument(d, 1).params[Tide::kShape] == doctest::Approx(0.4f));

    // Redo after an undo brings a module back as it was when undo was pressed.
    d.doc().setParam(1, kSlotInstrument, Tide::kCutoff, 0.77f);
    d.frame();
    d.tap(Btn::F2);                    // undo the last swap (to Tide)
    REQUIRE(instrument(d, 1).id == other);
    CHECK(instrument(d, 1).params[(size_t)p0] == doctest::Approx(0.12f));
    d.chord(Btn::Select, Btn::F2);     // redo it
    REQUIRE(instrument(d, 1).id == "nami.tide");
    CHECK(instrument(d, 1).params[Tide::kCutoff] == doctest::Approx(0.77f));
    CHECK(instrument(d, 1).params[Tide::kShape] == doctest::Approx(0.4f));

    // The memory is per track: on track 1 the other instrument starts at its defaults.
    d.chord(Btn::Menu, Btn::L1);
    REQUIRE(d.doc().project().focusTrack == 0);
    d.chord(Btn::Select, Btn::Up);
    REQUIRE(instrument(d, 0).id == other);
    CHECK(instrument(d, 0).params[(size_t)p0] == doctest::Approx(defaults[p0]));

    // Effects too: change the echo, empty the slot, bring the echo back.
    Room& r = d.core().desk().current();
    for (int i = 0; i < 8 && r.model()->pageName(d.studio(), r.page).compare(0, 4, "fx 1") != 0; ++i) d.tap(Btn::R1);
    REQUIRE(r.model()->pageName(d.studio(), r.page).compare(0, 4, "fx 1") == 0);
    d.doc().setParam(0, kSlotFx1, Cove::kMix, 0.71f);
    d.frame();
    d.chord(Btn::Select, Btn::Down);
    REQUIRE(d.doc().project().sounds[0].fx[0].id == "");
    d.chord(Btn::Select, Btn::Up);
    REQUIRE(d.doc().project().sounds[0].fx[0].id == "nami.cove");
    CHECK(d.doc().project().sounds[0].fx[0].params[Cove::kMix] == doctest::Approx(0.71f));
    // Another tape forgets it all: the shelf belongs to the open tape.
    ModuleState kept;
    CHECK(d.studio().shelf.recall(1, kSlotInstrument, other, &kept));
    d.core().newTape();
    CHECK_FALSE(d.studio().shelf.recall(1, kSlotInstrument, other, &kept));
}

TEST_CASE("sound: the instrument list offers drum modules after the synths") {
    TempDir dir;
    Driver d(dir.path);
    addFakes(d);
    const ModuleRegistry& reg = d.core().registry();
    const int synths = reg.count(ModuleKind::Synth), drums = reg.count(ModuleKind::Drum);
    REQUIRE(synths >= 2);
    REQUIRE(drums >= 1);
    // Up through the whole list from Tide: every synth in order, then every drum, then Tide.
    std::vector<std::string> seen;
    for (int i = 0; i < synths + drums; ++i) {
        d.chord(Btn::Select, Btn::Up);
        seen.push_back(instrument(d, 0).id);
    }
    for (int i = 1; i < synths; ++i) CHECK(seen[(size_t)i - 1] == reg.at(ModuleKind::Synth, i)->id);
    for (int i = 0; i < drums; ++i) CHECK(seen[(size_t)(synths - 1 + i)] == reg.at(ModuleKind::Drum, i)->id);
    CHECK(seen.back() == "nami.tide");
}

TEST_CASE("play: each note layout puts the scale's degrees on the buttons it says") {
    TempDir dir;
    Driver d(dir.path);
    KeySurface& keys = d.core().desk().keys();
    // C major, octave 4: degrees 1..8 are C4 D4 E4 F4 G4 A4 B4 C5.
    const int scale[8] = {60, 62, 64, 65, 67, 69, 71, 72};
    // Buttons in the order Down, Left, Up, Right, B, Y, X, A; the degree (1..8) each sounds.
    const int clockwise[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    const int alternating[8] = {1, 3, 5, 7, 2, 4, 6, 8};   // Down 1, B 2, Left 3, Y 4, Up 5, X 6, Right 7, A 8
    const int leftToRight[8] = {2, 1, 3, 4, 6, 5, 7, 8};   // Left 1, Down 2, Up 3, Right 4, Y 5, B 6, X 7, A 8
    const int* want[3] = {clockwise, alternating, leftToRight};
    const NoteLayout layouts[3] = {NoteLayout::Clockwise, NoteLayout::Alternating, NoteLayout::LeftToRight};
    const Btn buttons[8] = {Btn::Down, Btn::Left, Btn::Up, Btn::Right, Btn::B, Btn::Y, Btn::X, Btn::A};
    for (int l = 0; l < 3; ++l) {
        CAPTURE(l);
        d.studio().prefs.noteLayout = layouts[l];
        for (int k = 0; k < 8; ++k) {
            CAPTURE(k);
            REQUIRE(KeySurface::keyOf(buttons[k]) == k);
            CHECK(keys.noteFor(d.studio(), k) == scale[want[l][k] - 1]);
        }
    }

    // The hint bar's diamonds name the note on each button for the layout in use.
    d.studio().prefs.noteLayout = NoteLayout::LeftToRight;
    CHECK(keys.label(d.studio(), KeySurface::keyOf(Btn::Left)) == "C4");
    CHECK(keys.label(d.studio(), KeySurface::keyOf(Btn::Down)) == "D4");
    CHECK(keys.label(d.studio(), KeySurface::keyOf(Btn::Y)) == "G4");
    CHECK(keys.label(d.studio(), KeySurface::keyOf(Btn::B)) == "A4");
    CHECK(keys.label(d.studio(), KeySurface::keyOf(Btn::A)) == "C5");

    // And it is what sounds: in the alternating layout, Left is the third and B the second.
    d.chord(Btn::Menu, Btn::R1);
    d.doc().setParam(1, 0, Tide::kSub, 0.f);
    d.doc().setParam(1, 0, Tide::kDetune, 0.f);
    d.studio().prefs.noteLayout = NoteLayout::Alternating;
    d.slider(true);
    d.frames(5);
    const Btn play[2] = {Btn::Left, Btn::B};
    const int heard[2] = {64, 62};
    for (int i = 0; i < 2; ++i) {
        const int64_t t0 = d.heardFrames();
        d.down(play[i]);
        d.frames(60);
        d.up(play[i]);
        d.frames(40);
        CHECK(pitchHz(d.audio(), t0 + 12000, t0 + 12000 + 16384) == doctest::Approx(midiHz(heard[i])).epsilon(0.01));
    }
}

TEST_CASE("play: the thirds layout stacks thirds on both clusters, and R2 moves them up a degree") {
    TempDir dir;
    Driver d(dir.path);
    KeySurface& keys = d.core().desk().keys();
    d.studio().prefs.noteLayout = NoteLayout::Thirds;
    const Btn buttons[8] = {Btn::Down, Btn::Left, Btn::Up, Btn::Right, Btn::B, Btn::Y, Btn::X, Btn::A};
    // C major, octave 4. The D-pad is C E G B; the face buttons are the same an octave up.
    const int open[8] = {60, 64, 67, 71, 72, 76, 79, 83};
    // With R2 held: D F A C, and again an octave up.
    const int shifted[8] = {62, 65, 69, 72, 74, 77, 81, 84};
    for (int k = 0; k < 8; ++k) {
        CAPTURE(k);
        CHECK(keys.noteFor(d.studio(), KeySurface::keyOf(buttons[k])) == open[k]);
    }
    CHECK(keys.label(d.studio(), KeySurface::keyOf(Btn::Y)) == "E5");

    d.slider(true);
    d.frames(3);
    d.down(Btn::R2);
    d.frames(2);
    // R2 is the keys' shift here: it does not borrow EDIT, and the hint bar's notes follow it.
    CHECK(d.studio().play);
    for (int k = 0; k < 8; ++k) {
        CAPTURE(k);
        CHECK(keys.noteFor(d.studio(), KeySurface::keyOf(buttons[k])) == shifted[k]);
    }
    CHECK(keys.label(d.studio(), KeySurface::keyOf(Btn::Down)) == "D4");

    // A note keeps the pitch it was struck at when R2 is let go under it.
    d.doc().setParam(0, 0, Tide::kSub, 0.f);
    d.doc().setParam(0, 0, Tide::kDetune, 0.f);
    d.frames(3);
    const int64_t t0 = d.heardFrames();
    d.down(Btn::Down);
    d.frames(10);
    d.up(Btn::R2);
    d.frames(50);
    d.up(Btn::Down);
    d.frames(40);
    CHECK(pitchHz(d.audio(), t0 + 12000, t0 + 12000 + 16384) == doctest::Approx(midiHz(62)).epsilon(0.01));
    CHECK_FALSE(keys.anySounding());

    // In the other layouts R2 still borrows EDIT from PLAY.
    d.studio().prefs.noteLayout = NoteLayout::Clockwise;
    d.down(Btn::R2);
    d.frames(2);
    CHECK_FALSE(d.studio().play);
    d.up(Btn::R2);
    d.frames(2);
    CHECK(d.studio().play);
}

TEST_CASE("play: a drum module turns the keys into pads, with two banks on the shoulders") {
    TempDir dir;
    Driver d(dir.path);
    addFakes(d);
    d.chord(Btn::Menu, Btn::R1);   // track 2
    KeySurface& keys = d.core().desk().keys();
    CHECK_FALSE(KeySurface::pads(d.studio()));
    cycleInstrumentTo(d, "test.drum");
    CHECK(KeySurface::pads(d.studio()));
    d.studio().prefs.noteLayout = NoteLayout::Thirds;   // pads ignore the note layout

    d.slider(true);
    d.frames(3);
    const Btn buttons[8] = {Btn::Down, Btn::Left, Btn::Up, Btn::Right, Btn::B, Btn::Y, Btn::X, Btn::A};
    FakeDrum::clearHits();
    for (int k = 0; k < 8; ++k) d.tap(buttons[k]);
    d.frames(2);
    REQUIRE(FakeDrum::hits().size() == 8);
    for (int k = 0; k < 8; ++k) CHECK(FakeDrum::hits()[(size_t)k] == 36 + k);
    CHECK(keys.label(d.studio(), 0) == "1");
    CHECK(keys.label(d.studio(), 7) == "8");

    // R1: the second bank, 44..51, shown as pads 9..16. The octave is left alone.
    d.tap(Btn::R1);
    CHECK(keys.padBank(1) == 1);
    CHECK(d.doc().project().sounds[1].octave == 0);
    CHECK(keys.label(d.studio(), 0) == "9");
    CHECK(keys.label(d.studio(), 7) == "16");
    d.tap(Btn::R1);   // there are two banks
    CHECK(keys.padBank(1) == 1);
    FakeDrum::clearHits();
    for (int k = 0; k < 8; ++k) d.tap(buttons[k]);
    d.frames(2);
    REQUIRE(FakeDrum::hits().size() == 8);
    for (int k = 0; k < 8; ++k) CHECK(FakeDrum::hits()[(size_t)k] == 44 + k);

    // It is heard, at the pad's own pitch.
    d.frames(30);
    const int64_t t0 = d.heardFrames();
    d.tap(Btn::Up, 2);   // pad 11: note 46
    d.frames(12);
    CHECK(rms(d.audio(), t0, t0 + 4800) > 0.01);
    CHECK(pitchHz(d.audio(), t0 + 800, t0 + 800 + 4096) == doctest::Approx(FakeDrum::hz(46)).epsilon(0.02));

    d.tap(Btn::L1);
    CHECK(keys.padBank(1) == 0);
    d.tap(Btn::L1);
    CHECK(keys.padBank(1) == 0);

    // The hint bar says "bank"; on a synth track it says "octave" and the shoulders shift it.
    std::vector<kit::Hint> hints;
    d.core().desk().hints(hints);
    REQUIRE(!hints.empty());
    CHECK(hints[0].caption == "bank");
    d.slider(false);
    d.chord(Btn::Menu, Btn::R1);   // track 3: Tide
    d.slider(true);
    d.frame();
    CHECK_FALSE(KeySurface::pads(d.studio()));
    hints.clear();
    d.core().desk().hints(hints);
    CHECK(hints[0].caption == "octave");
    d.tap(Btn::R1);
    CHECK(d.doc().project().sounds[2].octave == 1);
    CHECK(keys.label(d.studio(), 0) == "C5");
}
