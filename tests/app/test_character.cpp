// SPDX-License-Identifier: GPL-3.0-or-later
// The machine's character amount in the system sheet (wave 6): the row under the machine, 0 to
// 200 % in steps of 5 % (50 % with the shoulders), inactive on the clean machine, one undo step
// with the rest of the sheet, and saved with the tape only when it is not 100 %.
#include <string>

#include "doctest.h"

#include "harness.h"
#include "model/edit.h"
#include "model/fs.h"
#include "model/project_io.h"

using namespace nr;
using namespace nrtest;

namespace {

bool hintSays(Driver& d, const char* caption) {
    std::vector<kit::Hint> hints;
    d.core().desk().hints(hints);
    for (const kit::Hint& h : hints)
        if (h.caption == caption) return true;
    return false;
}

}  // namespace

TEST_CASE("character: the row under the machine sets it, 5 % a step and 50 % with the shoulders") {
    TempDir dir;
    {
        Driver d(dir.path);
        Desk& desk = d.core().desk();
        REQUIRE(d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean")));
        const ArrangementPtr before = d.doc().project().arrangement;
        CHECK(before->character == 1.f);

        d.tap(Btn::Menu);
        REQUIRE(desk.sheetOpen());
        REQUIRE(d.app().selectSheetRow("character"));
        REQUIRE(desk.sheet().selected() == SystemSheet::kCharacter);
        // On the clean machine it is there, but does nothing.
        CHECK_FALSE(hintSays(d, "change"));
        d.tap(Btn::Right);
        CHECK(d.doc().arrangement().character == 1.f);
        CHECK(d.studio().flash == "clean has no character");
        d.tap(Btn::R1);
        CHECK(d.doc().arrangement().character == 1.f);
        CHECK(d.doc().arrangement().bpm == before->bpm + 10.0);   // the shoulders are the tempo's there
        d.tap(Btn::L1);

        // The cassette: the row comes alive.
        d.tap(Btn::Up);
        d.tap(Btn::Right);
        REQUIRE(d.doc().arrangement().machine == "nami.pocket");
        d.tap(Btn::Down);
        CHECK(hintSays(d, "change"));
        CHECK(hintSays(d, "character 50"));
        d.tap(Btn::Right);
        CHECK(d.doc().arrangement().character == doctest::Approx(1.05f));
        d.tap(Btn::R1);
        CHECK(d.doc().arrangement().character == doctest::Approx(1.55f));
        d.tap(Btn::R1);
        CHECK(d.doc().arrangement().character == doctest::Approx(2.f));   // it stops at the top
        d.tap(Btn::Left);
        d.tap(Btn::L1);
        CHECK(d.doc().arrangement().character == doctest::Approx(1.45f));
        for (int i = 0; i < 4; ++i) d.tap(Btn::L1);
        CHECK(d.doc().arrangement().character == 0.f);   // and at the bottom
        for (int i = 0; i < 3; ++i) d.tap(Btn::R1);
        d.tap(Btn::Left);
        d.tap(Btn::Left);
        CHECK(d.doc().arrangement().character == doctest::Approx(1.4f));
        CHECK(d.doc().arrangement().bpm == before->bpm);   // the shoulders left the tempo alone here
        d.tap(Btn::Menu);
        CHECK_FALSE(desk.sheetOpen());

        // The machine, the amount, and the tempo there and back: one step.
        CHECK(std::string(d.doc().undoLabel()) == "settings");
        d.tap(Btn::F2);
        CHECK(d.doc().arrangement().machine == "nami.clean");
        CHECK(d.doc().arrangement().character == 1.f);
        d.chord(Btn::Select, Btn::F2);
        CHECK(d.doc().arrangement().character == doctest::Approx(1.4f));

        // The engine was given it, and the tape keeps it.
        d.core().saveNow();
        std::string text, error;
        REQUIRE(fs::readFile(fs::join(d.core().tapeDir(), kProjectFileName), &text));
        CHECK(text.find("\"character\"") != std::string::npos);
        Project loaded;
        REQUIRE(projectFromJson(text, &loaded, &error));
        CHECK(loaded.arrangement->character == d.doc().arrangement().character);
        CHECK(projectFormatFor(loaded) == 1);   // an older build plays it at 100 %
    }
    {
        Driver d(dir.path);
        CHECK(d.doc().arrangement().character == doctest::Approx(1.4f));
    }
}

TEST_CASE("character: a tape at 100 % is written as before, without the field") {
    Project p;
    p.arrangement = emptyArrangement();
    CHECK(projectToJson(p).find("\"character\"") == std::string::npos);
    auto a = std::make_shared<Arrangement>(*p.arrangement);
    a->character = 0.f;
    p.arrangement = a;
    const std::string text = projectToJson(p);
    CHECK(text.find("\"character\"") != std::string::npos);
    Project back;
    std::string error;
    REQUIRE(projectFromJson(text, &back, &error));
    CHECK(back.arrangement->character == 0.f);
    // Out of range in a hand-edited file is held to the range.
    std::string hand = text;
    const size_t at = hand.find("\"character\"");
    REQUIRE(at != std::string::npos);
    const size_t colon = hand.find(':', at);
    const size_t end = hand.find_first_of(",}\n", colon);
    REQUIRE(end != std::string::npos);
    hand.replace(colon + 1, end - colon - 1, " 7");
    REQUIRE(projectFromJson(hand, &back, &error));
    CHECK(back.arrangement->character == kMaxCharacter);
}
