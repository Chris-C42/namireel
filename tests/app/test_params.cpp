// SPDX-License-Identifier: GPL-3.0-or-later
// Parameter pages in the SOUND room: sticks, stepped cells, fine adjust, reset, borrowing.
#include <cmath>

#include "doctest.h"

#include "engines/cove.h"
#include "engines/poly_synth.h"
#include "engines/tide.h"
#include "harness.h"

using namespace nr;
using namespace nrtest;

namespace {

float instrumentParam(Driver& d, int track, int index) {
    return d.doc().project().sounds[(size_t)track].instrument.params[(size_t)index];
}

// RMS of a one-second note on the focused track, measured over its middle.
double noteLevel(Driver& d, Btn key = Btn::Down) {
    d.down(Btn::L2);   // borrow PLAY
    d.frame();
    const int64_t t0 = d.heardFrames();
    d.down(key);
    d.frames(50);
    d.up(key);
    d.up(Btn::L2);
    d.frames(60);
    return rms(d.audio(), t0 + 9600, t0 + 9600 + 24000);
}

void focusTrack2(Driver& d) {
    d.chord(Btn::Menu, Btn::R1);
    REQUIRE(d.doc().project().focusTrack == 1);
}

}  // namespace

TEST_CASE("params: the sound room starts on the instrument's first page") {
    TempDir dir;
    Driver d(dir.path);
    d.frames(2);
    CHECK(d.core().desk().room() == RoomId::Sound);
    CHECK(d.core().desk().current().page == 0);
    PageModel* m = d.core().desk().current().model();
    REQUIRE(m);
    CHECK(m->pageCount(d.studio()) == 7);   // engine, amp, fx 1, fx 2, mod a, mod b, patch
    CHECK(m->pageName(d.studio(), 4) == "mod a");
    CHECK(m->pageName(d.studio(), 5) == "mod b");
    CHECK(m->pageName(d.studio(), 6) == "patch");
    CHECK(m->pageName(d.studio(), 0) == "engine");
    CHECK(m->pageName(d.studio(), 1) == "amp");
    CHECK(m->pageName(d.studio(), 2) == "fx 1");
    CHECK(std::string(m->cell(d.studio(), 0, 0, 1).name) == "cutoff");
    d.tap(Btn::R1);
    CHECK(d.core().desk().current().page == 1);
    d.tap(Btn::L1);
    CHECK(d.core().desk().current().page == 0);
}

TEST_CASE("params: a stick moves its value at the rate it is pushed, and it is heard") {
    TempDir dir;
    Driver d(dir.path);
    focusTrack2(d);
    const double before = noteLevel(d);
    REQUIRE(before > 0.02);

    // Left stick x, half pushed: shape moves at 0.25 / 1.2 per second.
    const float shape0 = instrumentParam(d, 1, Tide::kShape);
    d.stick(false, 0.5f, 0.f);
    d.frames(60);
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(instrumentParam(d, 1, Tide::kShape) - shape0 == doctest::Approx(0.25f / 1.2f).epsilon(0.03));

    // Left stick y, pushed fully down for 1.2 s: the cutoff goes all the way down.
    d.stick(false, 0.f, -1.f);
    d.frames(75);
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(instrumentParam(d, 1, Tide::kCutoff) == 0.f);
    const double after = noteLevel(d);
    CHECK(after < before * 0.5);
}

TEST_CASE("params: fine adjust steps, steps ten, and Select resets; the engine hears it") {
    TempDir dir;
    Driver d(dir.path);
    focusTrack2(d);
    const float shape0 = instrumentParam(d, 1, Tide::kShape);
    d.down(Btn::Y);
    d.frame();
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.tap(Btn::Up);
    d.up(Btn::Y);
    d.frame();
    CHECK(instrumentParam(d, 1, Tide::kShape) == doctest::Approx(shape0 + 0.06f).epsilon(0.001));
    d.down(Btn::Y);
    d.frame();
    d.tap(Btn::Down);
    d.up(Btn::Y);
    d.frame();
    CHECK(instrumentParam(d, 1, Tide::kShape) == doctest::Approx(shape0 + 0.01f).epsilon(0.001));
    d.chord(Btn::Select, Btn::Y);
    CHECK(instrumentParam(d, 1, Tide::kShape) == doctest::Approx(shape0));

    // Volume (AMP page, second row, orange): ten big steps down is -27 dB.
    const double loud = noteLevel(d);
    d.tap(Btn::R1);
    REQUIRE(d.core().desk().current().page == 1);
    d.tap(Btn::R2);
    REQUIRE(d.studio().altRow);
    d.down(Btn::A);
    d.frame();
    for (int i = 0; i < 10; ++i) d.tap(Btn::Down);
    d.up(Btn::A);
    d.frame();
    d.tap(Btn::R2);
    REQUIRE_FALSE(d.studio().altRow);
    CHECK(instrumentParam(d, 1, kAmpVolume) == doctest::Approx(0.889f - 0.5f).epsilon(0.001));
    const double quiet = noteLevel(d);
    CHECK(quiet < loud * 0.1);
    CHECK(quiet > loud * 0.02);
}

TEST_CASE("params: a stepped parameter steps, then repeats while held") {
    TempDir dir;
    Driver d(dir.path);
    d.tap(Btn::R1);   // AMP
    d.tap(Btn::R2);   // its second row (R2 toggles it in SOUND): blue is the play mode
    CHECK(d.studio().altRow);
    CHECK(instrumentParam(d, 0, kAmpMode) == 0.f);
    d.stick(false, 0.3f, 0.f);   // under the threshold: nothing
    d.frames(30);
    CHECK(instrumentParam(d, 0, kAmpMode) == 0.f);
    d.stick(false, 0.8f, 0.f);
    d.frame();
    CHECK(instrumentParam(d, 0, kAmpMode) == 0.5f);   // mono
    d.frames(10);
    CHECK(instrumentParam(d, 0, kAmpMode) == 0.5f);
    d.frames(10);                                      // past 0.25 s: one more
    CHECK(instrumentParam(d, 0, kAmpMode) == 1.f);    // legato
    d.stick(false, 0.f, 0.f);
    d.frame();
    // Fine adjust moves a stepped parameter one position.
    d.down(Btn::Y);
    d.frame();
    d.tap(Btn::Left);
    d.up(Btn::Y);
    d.frame();
    CHECK(instrumentParam(d, 0, kAmpMode) == 0.5f);
    d.tap(Btn::R2);
    CHECK_FALSE(d.studio().altRow);
}

TEST_CASE("params: R2 in PLAY borrows EDIT: the D-pad stops playing and the sticks edit") {
    TempDir dir;
    Driver d(dir.path);
    focusTrack2(d);
    d.slider(true);
    d.down(Btn::R2);
    d.frame();
    CHECK_FALSE(d.studio().play);
    CHECK_FALSE(d.studio().altRow);   // borrowing EDIT shows the main row
    const int64_t t0 = d.heardFrames();
    d.tap(Btn::Down);
    d.frames(10);
    CHECK(peakAbs(d.audio(), t0, d.heardFrames()) < 1e-6);
    const float shape0 = instrumentParam(d, 1, Tide::kShape);
    d.stick(false, 1.f, 0.f);
    d.frames(12);
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(instrumentParam(d, 1, Tide::kShape) > shape0 + 0.1f);
    d.up(Btn::R2);
    d.frame();
    CHECK(d.studio().play);
}

TEST_CASE("params: the right stick in PLAY bends the tone without touching the document") {
    TempDir dir;
    Driver d(dir.path);
    focusTrack2(d);
    const float cutoff0 = instrumentParam(d, 1, Tide::kCutoff);
    d.slider(true);
    d.stick(true, 0.f, -1.f);   // green (cutoff) down by 0.35 while held
    d.frame();
    const int64_t t0 = d.heardFrames();
    d.down(Btn::Down);
    d.frames(40);
    d.up(Btn::Down);
    d.frames(30);
    const double dark = rms(d.audio(), t0 + 9600, t0 + 24000);
    CHECK(instrumentParam(d, 1, Tide::kCutoff) == cutoff0);
    d.stick(true, 0.f, 0.f);
    d.frame();
    const int64_t t1 = d.heardFrames();
    d.down(Btn::Down);
    d.frames(40);
    d.up(Btn::Down);
    d.frames(30);
    const double bright = rms(d.audio(), t1 + 9600, t1 + 24000);
    CHECK(bright > dark * 1.2);
}

TEST_CASE("sound room: Select + D-pad changes the effect in an FX slot as one undo step") {
    TempDir dir;
    Driver d(dir.path);
    d.tap(Btn::R1);
    d.tap(Btn::R1);
    Room& r = d.core().desk().current();
    REQUIRE(r.page == 2);
    CHECK(r.model()->pageName(d.studio(), 2) == "fx 1");
    CHECK(d.doc().project().sounds[0].fx[0].id == "nami.cove");
    // The echo is the first effect, so one step down from it is the empty slot.
    d.chord(Btn::Select, Btn::Down);
    CHECK(d.doc().project().sounds[0].fx[0].id == "");
    CHECK(d.doc().undoDepth() == 1);
    d.chord(Btn::Select, Btn::Up);   // back to the echo
    CHECK(d.doc().project().sounds[0].fx[0].id == "nami.cove");
    CHECK(d.doc().project().sounds[0].fx[0].params[Cove::kMix] == doctest::Approx(0.35f));
    d.tap(Btn::F2);
    CHECK(d.doc().project().sounds[0].fx[0].id == "");
    d.chord(Btn::Select, Btn::F2);
    CHECK(d.doc().project().sounds[0].fx[0].id == "nami.cove");
    // Without Select the D-pad no longer swaps anything.
    const int depth = d.doc().undoDepth();
    d.tap(Btn::Up);
    d.tap(Btn::Down);
    CHECK(d.doc().project().sounds[0].fx[0].id == "nami.cove");
    CHECK(d.doc().undoDepth() == depth);
    // FX 2 is empty; it still has a page.
    d.tap(Btn::R1);
    CHECK(r.model()->pageName(d.studio(), r.page) == "fx 2");
    CHECK_FALSE(r.model()->cell(d.studio(), r.page, 0, 0).name);
}
