// SPDX-License-Identifier: GPL-3.0-or-later
// Wave 8's engines in the app: each is in the instrument list after the synths before it, a
// swap to it is one undo step, it plays from the keys and from the chord surface (Arcade's
// arpeggio too), and its settings survive saving and opening the tape again.
#include <string>
#include <vector>

#include "doctest.h"

#include "engines/inst/arcade.h"
#include "engines/inst/beacon.h"
#include "harness.h"
#include "model/compare.h"

using namespace nr;
using namespace nrtest;

namespace {

const ModuleState& instrumentOf(Driver& d) { return d.doc().project().sounds[(size_t)d.doc().project().focusTrack].instrument; }

// Plays the first key (or chord) for a third of a second and gives how loud it was.
double playFirst(Driver& d) {
    const int64_t at = d.heardFrames();
    d.down(Btn::Down);
    d.frames(20);
    d.up(Btn::Down);
    d.frames(30);
    return rms(d.audio(), at, d.heardFrames());
}

}  // namespace

TEST_CASE("wave 8 engines: after the synths in the list, one undo step, keys and chords, saved and opened") {
    struct Engine {
        const char* id;
        int index, value;   // a setting to keep through saving: parameter index and a step of 100
    };
    const Engine engines[2] = {{"nami.beacon", Beacon::kDepth, 63}, {"nami.arcade", Arcade::kRaw, 27}};
    for (const Engine& e : engines) {
        CAPTURE(e.id);
        TempDir dir;
        Sound kept;
        {
            Driver d(dir.path);
            d.frames(2);
            // Up the list from Tide: the earlier synths come first.
            std::vector<std::string> seen;
            for (int i = 0; i < 8 && instrumentOf(d).id != e.id; ++i) {
                d.chord(Btn::Select, Btn::Up);
                seen.push_back(instrumentOf(d).id);
            }
            REQUIRE(instrumentOf(d).id == e.id);
            CHECK(seen.size() >= 3);
            CHECK(seen[0] == "nami.halyard");
            CHECK(seen[1] == "nami.drift");
            CHECK(std::string(d.doc().undoLabel()) == "instrument");
            // Undone, the one before it is back; redone, it returns.
            d.tap(Btn::F2);
            CHECK(instrumentOf(d).id == seen[seen.size() - 2]);
            d.chord(Btn::Select, Btn::F2);
            CHECK(instrumentOf(d).id == e.id);

            // The keys.
            d.slider(true);
            d.frames(2);
            CHECK(playFirst(d) > 0.01);
            // The chord surface.
            d.chord(Btn::Select, Btn::R1);
            REQUIRE(d.doc().project().sounds[(size_t)d.doc().project().focusTrack].surface == PlaySurface::Chords);
            CHECK(playFirst(d) > 0.01);
            if (std::string(e.id) == "nami.arcade") {
                // The arpeggio on the chord surface: one voice stepping through the chord.
                d.doc().setParam(d.doc().project().focusTrack, 0, Arcade::kArp, 0.25f);
                d.frames(2);
                CHECK(playFirst(d) > 0.01);
            }
            d.chord(Btn::Select, Btn::L1);
            d.slider(false);
            d.frames(2);

            d.doc().setParam(d.doc().project().focusTrack, 0, e.index, (float)e.value / 100.f);
            d.frame();
            d.app().saveNow();
            kept = d.doc().project().sounds[(size_t)d.doc().project().focusTrack];
        }
        Driver again(dir.path);
        const Sound& back = again.doc().project().sounds[(size_t)again.doc().project().focusTrack];
        CHECK(back.instrument.id == e.id);
        CHECK(equal(back, kept));
        CHECK(back.instrument.params[(size_t)e.index] == doctest::Approx((float)e.value / 100.f));
        again.slider(true);
        again.frames(2);
        CHECK(playFirst(again) > 0.01);
    }
}
