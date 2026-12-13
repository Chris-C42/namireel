// SPDX-License-Identifier: GPL-3.0-or-later
// A Brick on the stable lane while only the test lane has a file (wave 10: the Bricks given away
// start before anything is released to stable, and the server answers 404 for stable.json). curl
// --fail turns the 404 into its exit status 22; the updater must take that as no answer, offer
// nothing, leave nothing behind, and look again at the next start. The real curl against a real
// 404 is tests/update/lane_404.sh.
#include "doctest.h"
#include "util.h"

#include "update/updater.h"

using namespace nrtest;

namespace {

const char* const kBase = "https://example.org/nr";

std::string laneFile(const std::string& lane, const std::string& version) {
    const std::string content = "tarball of " + version;
    return "{\"format\":1,\"app\":\"namireel\",\"platform\":\"brick\",\"lane\":\"" + lane + "\",\"version\":\"" + version +
           "\",\"notes\":[\"new\"],\"url\":\"https://example.org/dl/" + version + ".tar.gz\",\"size\":" +
           std::to_string(content.size()) + ",\"sha256\":\"" + sha256Hex(content) + "\"}";
}

}  // namespace

TEST_CASE("updater: no stable.json yet (404) is no answer: nothing offered, nothing left, checked again later") {
    // curl's exit status for an HTTP error under --fail, in the words the card would use.
    bool offline = false;
    CHECK(std::string(curlExitText(22, &offline)) == "the server has no such file");
    CHECK(offline);

    TempDir tmp;
    const std::string root = tmp / "Apps/NamiReel", data = tmp / "NamiReel";
    writeSlot(root + "/v0.8.1", slotFiles("0.8.1"));
    REQUIRE(fs::makeDirs(root + "/update"));
    writeAll(root + "/update/current", "0.8.1\n");
    REQUIRE(fs::makeDirs(data + "/tapes/driftwood radio"));
    writeAll(data + "/tapes/driftwood radio/project.json", "{}");
    writeAll(data + "/welcome.txt", "Robin\n");

    FakeTools* tools = new FakeTools();
    // Only the test lane is published, as on the day the Bricks are given.
    tools->web[std::string(kBase) + "/test.json"] = laneFile("test", "0.8.2");
    UpdaterSettings s;
    s.appRoot = root;
    s.dataDir = data;
    s.baseUrl = kBase;
    s.lane = AppFolder(root).laneFromFile();   // no lane.txt: stable
    s.running = "0.8.1";
    Updater up(s, std::unique_ptr<UpdateTools>(tools));
    up.setInline(true);
    CHECK(s.lane == "stable");
    CHECK(up.shown());

    up.check();
    UpdateStatus st = up.status();
    CHECK(st.phase == Phase::NoAnswer);
    CHECK(st.detail == "the server has no such file");
    CHECK(st.offered.empty());
    CHECK(st.notes.empty());
    CHECK(st.checks == 1);
    CHECK(tools->fetches == 1);   // the stable lane's file only; never the test lane's
    // Nothing behind: no part file, no download, no unpacking, the app folder and the player's as they were.
    std::vector<std::string> names;
    fs::listDir(data + "/update", &names);
    for (const std::string& n : names) CHECK_MESSAGE(fs::isDir(fs::join(data + "/update", n)), n);
    std::vector<std::string> downloads;
    fs::listDir(data + "/update/download", &downloads);
    CHECK(downloads.empty());
    CHECK_FALSE(fs::exists(data + "/update/unpack"));
    CHECK_FALSE(fs::exists(root + "/update/pending"));
    CHECK(readAll(root + "/update/current") == "0.8.1\n");
    CHECK_FALSE(fs::exists(data + "/state.json"));
    CHECK(readAll(data + "/welcome.txt") == "Robin\n");
    CHECK(readAll(data + "/tapes/driftwood radio/project.json") == "{}");

    // The day stable.json goes up, the next check offers it.
    tools->web[std::string(kBase) + "/stable.json"] = laneFile("stable", "0.8.2");
    up.check();
    st = up.status();
    CHECK(st.phase == Phase::Offer);
    CHECK(st.offered == "0.8.2");
}
