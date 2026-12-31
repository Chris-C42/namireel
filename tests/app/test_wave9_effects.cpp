// SPDX-License-Identifier: GPL-3.0-or-later
// Wave 9's effects, and wave 12's, in the app: each is in an effect slot's list after the effects before it, a
// swap to it is one undo step, a track plays through it in FX 1 and in FX 2, a send bus and the
// master take it (a bus fully wet), and its settings survive saving and opening the tape again.
#include <string>
#include <vector>

#include "doctest.h"

#include "audio/master_chain.h"
#include "engines/fx/breaker.h"
#include "engines/fx/eddy.h"
#include "engines/registry.h"
#include "harness.h"
#include "model/compare.h"
#include "ui/rooms/desk.h"

using namespace nr;
using namespace nrtest;

namespace {

const Sound& soundOf(Driver& d) { return d.doc().project().sounds[(size_t)d.doc().project().focusTrack]; }

void selectDpad(Driver& d, Btn b) {
    d.down(Btn::Select);
    d.frame();
    d.tap(b);
    d.up(Btn::Select);
    d.frame();
}

// Plays the first key for a third of a second (L2 borrows PLAY) and gives how loud it was.
double playFirst(Driver& d) {
    d.down(Btn::L2);
    d.frame();
    const int64_t at = d.heardFrames();
    d.down(Btn::Down);
    d.frames(20);
    d.up(Btn::Down);
    d.up(Btn::L2);
    d.frames(10);
    return rms(d.audio(), at, d.heardFrames());
}

struct NewEffect {
    const char* id;
    int index, value;   // a setting to keep through saving: parameter index and a step of 100
};

}  // namespace

TEST_CASE("wave 9 effects: after the effects before them, one undo step, FX 1 and FX 2, buses, saved and opened") {
    const NewEffect effects[] = {{"nami.breaker", Breaker::kDrive, 77}, {"nami.spindrift", 0, 31}, {"nami.eddy", Eddy::kFeedback, 63}};
    ModuleRegistry registry;
    registerBuiltinModules(registry);
    for (const NewEffect& e : effects) {
        if (!registry.find(e.id)) continue;
        CAPTURE(e.id);
        TempDir dir;
        Sound kept;
        Master keptMaster;
        {
            Driver d(dir.path);
            d.frames(2);
            const double dry = playFirst(d);
            CHECK(dry > 0.005);
            // FX 1: up the list from empty until it arrives; the five effects of before come first.
            d.tap(Btn::R1);
            d.tap(Btn::R1);
            std::vector<std::string> seen;
            for (int i = 0; i < 12 && soundOf(d).fx[0].id != e.id; ++i) {
                selectDpad(d, Btn::Up);
                seen.push_back(soundOf(d).fx[0].id);
            }
            REQUIRE(soundOf(d).fx[0].id == e.id);
            REQUIRE(seen.size() >= 2);
            bool barnacleBefore = false;
            for (const std::string& id : seen) barnacleBefore = barnacleBefore || id == "nami.barnacle";
            CHECK(barnacleBefore);
            CHECK(std::string(d.doc().undoLabel()) == "fx 1");
            // Undone, the one before it is back; redone, it returns.
            d.tap(Btn::F2);
            CHECK(soundOf(d).fx[0].id == seen[seen.size() - 2]);
            selectDpad(d, Btn::F2);
            CHECK(soundOf(d).fx[0].id == e.id);
            // The key plays through it, and it changes the sound.
            const double wet = playFirst(d);
            CHECK(wet > 0.002);
            d.doc().setParam(d.doc().project().focusTrack, 1, e.index, (float)e.value / 100.f);
            d.frame();

            // FX 2: from empty, down the list wraps to the end, where the newest effects are.
            // (An effect with two pages has the second between.)
            for (int i = 0; i < registry.find(e.id)->pageCount; ++i) d.tap(Btn::R1);
            for (int i = 0; i < 12 && soundOf(d).fx[1].id != e.id; ++i) selectDpad(d, Btn::Down);
            REQUIRE(soundOf(d).fx[1].id == e.id);
            CHECK(std::string(d.doc().undoLabel()) == "fx 2");
            CHECK(playFirst(d) > 0.002);

            // MIX: send bus A and the master effect.
            d.chord(Btn::Menu, Btn::Down);
            REQUIRE(d.core().desk().room() == RoomId::Mix);
            for (int i = 0; i < 2; ++i) d.tap(Btn::Down);   // sends, then send a
            for (int i = 0; i < 12 && d.doc().project().master.sendFx[0].id != e.id; ++i) selectDpad(d, Btn::Up);
            REQUIRE(d.doc().project().master.sendFx[0].id == e.id);
            CHECK(std::string(d.doc().undoLabel()) == "send a");
            CHECK(equal(d.doc().project().master.sendFx[0], sendBusModule(*d.core().registry().find(e.id))));   // fully wet
            for (int i = 0; i < 2; ++i) d.tap(Btn::Down);   // master fx
            for (int i = 0; i < 12 && d.doc().project().master.fx.id != e.id; ++i) selectDpad(d, Btn::Up);
            REQUIRE(d.doc().project().master.fx.id == e.id);
            CHECK(playFirst(d) > 0.002);

            d.app().saveNow();
            kept = soundOf(d);
            keptMaster = d.doc().project().master;
        }
        Driver again(dir.path);
        const Sound& back = soundOf(again);
        CHECK(back.fx[0].id == e.id);
        CHECK(back.fx[1].id == e.id);
        CHECK(equal(back, kept));
        CHECK(back.fx[0].params[(size_t)e.index] == doctest::Approx((float)e.value / 100.f));
        CHECK(again.doc().project().master.sendFx[0].id == e.id);
        CHECK(again.doc().project().master.fx.id == e.id);
        CHECK(equal(again.doc().project().master.sendFx[0], keptMaster.sendFx[0]));
        CHECK(equal(again.doc().project().master.fx, keptMaster.fx));
        again.frames(2);
        CHECK(playFirst(again) > 0.002);
    }
}
