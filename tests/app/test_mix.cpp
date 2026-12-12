// SPDX-License-Identifier: GPL-3.0-or-later
// The MIX room: mute and solo by taps, levels and pans by the sticks, the page following focus.
#include <cmath>

#include "doctest.h"

#include "harness.h"

using namespace nr;
using namespace nrtest;

namespace {

void toMix(Driver& d) {
    d.chord(Btn::Menu, Btn::Down);
    REQUIRE(d.core().desk().room() == RoomId::Mix);
}

// RMS of a short note on the focused track (L2 borrows PLAY).
double noteLevel(Driver& d) {
    d.down(Btn::L2);
    d.frame();
    const int64_t t0 = d.heardFrames();
    d.down(Btn::Down);
    d.frames(30);
    d.up(Btn::Down);
    d.up(Btn::L2);
    d.frames(40);
    return rms(d.audio(), t0 + 4800, t0 + 4800 + 12000);
}

const Strip& strip(Driver& d, int t) { return d.doc().project().strips[(size_t)t]; }

}  // namespace

TEST_CASE("mix: a tap mutes that colour's track; Select + tap solos it") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::R1);   // focus track 2
    toMix(d);
    CHECK(d.core().desk().current().page == 0);
    const double open = noteLevel(d);
    REQUIRE(open > 0.01);

    d.tap(Btn::X);   // green: track 2
    CHECK(strip(d, 1).mute);
    CHECK(noteLevel(d) < 1e-4);
    d.tap(Btn::X);
    CHECK_FALSE(strip(d, 1).mute);
    CHECK(noteLevel(d) == doctest::Approx(open).epsilon(0.05));

    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::B);   // white: solo track 3
    d.up(Btn::Select);
    d.frame();
    CHECK(strip(d, 2).solo);
    CHECK_FALSE(strip(d, 2).mute);
    CHECK(noteLevel(d) < 1e-4);   // track 2 is not soloed
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::X);   // solo track 2 as well
    d.up(Btn::Select);
    d.frame();
    CHECK(strip(d, 1).solo);
    CHECK(noteLevel(d) > 0.01);

    // A long press is not a tap.
    d.tap(Btn::Y, 30);
    CHECK_FALSE(strip(d, 0).mute);
}

TEST_CASE("mix: the sticks set levels and pans; the page follows the focus") {
    TempDir dir;
    Driver d(dir.path);
    toMix(d);
    d.stick(false, -1.f, 0.f);   // blue: level 1 down
    d.frames(30);
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(strip(d, 0).level == doctest::Approx(0.75f - 0.5f / 1.2f).epsilon(0.02));
    d.down(Btn::R2);
    d.frame();
    d.stick(true, 0.f, 1.f);     // orange on the R2 row: pan 4 to the right
    d.frames(15);
    d.stick(true, 0.f, 0.f);
    d.up(Btn::R2);
    d.frame();
    CHECK(strip(d, 3).pan > 0.6f);
    CHECK(strip(d, 3).level == 0.75f);

    // Select + a long press resets a level.
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Y, 30);
    d.up(Btn::Select);
    d.frame();
    CHECK(strip(d, 0).level == 0.75f);
    CHECK_FALSE(strip(d, 0).solo);

    for (int i = 0; i < 5; ++i) d.tap(Btn::Right);
    CHECK(d.doc().project().focusTrack == 5);
    CHECK(d.core().desk().current().page == 1);
    d.tap(Btn::Y);   // now blue is track 5
    CHECK(strip(d, 4).mute);
    d.tap(Btn::R1);
    CHECK(d.core().desk().current().page == 2);   // sends 1-4
    for (int i = 0; i < 5; ++i) d.tap(Btn::Down); // to the master section: eq, comp, out
    d.tap(Btn::R1);
    d.tap(Btn::R1);
    d.stick(true, 1.f, 0.f);     // white on the out page: master level up
    d.frames(6);
    d.stick(true, 0.f, 0.f);
    d.frame();
    CHECK(d.doc().project().master.level > 0.8f);
}
