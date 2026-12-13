// SPDX-License-Identifier: GPL-3.0-or-later
// The card of a Brick given to someone (wave 10, tools/gift_card.py): a data folder that holds
// demo tapes and welcome.txt but no state.json. Its first start shows the welcome by name and
// opens a new, empty tape beside the demos (it does not open a demo); the second start shows no
// welcome, counts a second session for the tips, and opens the tape that was open last.
#include <cstdio>
#include <string>
#include <vector>

#include "doctest.h"
#include "harness.h"

#include "app/app_core.h"
#include "app/storage.h"
#include "model/fs.h"
#include "model/project_io.h"

using namespace nr;
using namespace nrtest;

namespace {

AppConfig giftConfig(const std::string& dir) {
    AppConfig cfg;
    cfg.dataDir = dir;
    cfg.welcome = true;   // as on the Brick
    cfg.tips = true;
    return cfg;
}

void writeText(const std::string& path, const std::string& bytes) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    REQUIRE(f);
    std::fwrite(bytes.data(), 1, bytes.size(), f);
    std::fclose(f);
}

}  // namespace

TEST_CASE("gift card: the first start of a made card opens a new tape beside the demos; the second, the last one") {
    // A tape made by the app stands in for the demo tapes.
    TempDir maker;
    { Driver d(maker.path); d.seconds(0.5); }
    const TapeShelf makerShelf(maker.path);
    const std::vector<std::string> made = makerShelf.list();
    REQUIRE(made.size() == 1);

    TempDir card;
    const TapeShelf shelf(card.path);
    const char* const demos[] = {"driftwood radio", "pier arcade"};
    for (const char* demo : demos) {
        REQUIRE(fs::makeDirs(shelf.tapeDir(demo)));
        REQUIRE(fs::copyFile(fs::join(makerShelf.tapeDir(made[0]), kProjectFileName),
                             fs::join(shelf.tapeDir(demo), kProjectFileName)));
    }
    writeText(fs::join(card.path, "welcome.txt"), "Robin\nHappy days!\n");
    REQUIRE_FALSE(fs::exists(shelf.statePath()));

    std::string opened;
    {
        Driver d(giftConfig(card.path));
        REQUIRE(d.core().welcome().isOpen());
        CHECK(d.core().welcome().text().name == "Robin");
        REQUIRE(d.core().welcome().text().note.size() == 1);
        CHECK(d.studio().sessions == 1);
        // A new, empty tape, not one of the demos.
        opened = d.core().tapeName();
        CHECK(opened != demos[0]);
        CHECK(opened != demos[1]);
        for (const auto& lane : d.doc().project().arrangement->tracks) CHECK((lane->clips.empty() && lane->regions.empty()));
        const std::vector<std::string> shelfNow = shelf.list();
        CHECK(shelfNow.size() == 3);
        d.tap(Btn::A);
        CHECK_FALSE(d.core().welcome().isOpen());
        d.seconds(1.0);
    }
    const std::string state = [&] { std::string s; fs::readFile(shelf.statePath(), &s); return s; }();
    CHECK(state.find("\"welcomeCard\": \"done\"") != std::string::npos);
    CHECK(state.find("\"sessionCount\": 1") != std::string::npos);
    CHECK(state.find("\"lastTape\": \"" + opened + "\"") != std::string::npos);

    Driver again(giftConfig(card.path));
    CHECK_FALSE(again.core().welcome().isOpen());
    CHECK(again.studio().sessions == 2);
    CHECK(again.core().tapeName() == opened);
    // welcome.txt is read, never changed or removed.
    std::string w;
    REQUIRE(fs::readFile(fs::join(card.path, "welcome.txt"), &w));
    CHECK(w == "Robin\nHappy days!\n");
}
