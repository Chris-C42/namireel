// SPDX-License-Identifier: GPL-3.0-or-later
// The updater's states, with curl, tar, and the new program played by the test (util.h). The
// launcher's side, and the real programs, are tested end to end by e2e.sh.
#include <functional>
#include <memory>

#include "doctest.h"
#include "util.h"

#include "update/scripted.h"
#include "update/updater.h"

using namespace nrtest;

namespace {

const char* const kBase = "https://example.org/nr";

std::string laneJson(const std::string& version, const std::string& url, const std::string& content,
                     const std::string& lane = "stable", const std::string& extra = std::string()) {
    return "{\"format\":1,\"app\":\"namireel\",\"platform\":\"brick\",\"lane\":\"" + lane + "\",\"version\":\"" + version +
           "\",\"notes\":[\"first\",\"second\",\"third\"],\"url\":\"" + url + "\",\"size\":" +
           std::to_string(content.size()) + ",\"sha256\":\"" + sha256Hex(content) + "\"" + extra + "}";
}

struct Rig {
    TempDir tmp;
    std::string root, data;
    FakeTools* tools = nullptr;
    std::unique_ptr<Updater> up;

    explicit Rig(const std::string& running = "0.8.0", const std::string& lane = "stable",
                 const std::string& base = kBase) {
        root = tmp / "Apps/NamiReel";
        data = tmp / "NamiReel";
        writeSlot(root + "/v" + running, slotFiles(running));
        REQUIRE(fs::makeDirs(root + "/update"));
        writeAll(root + "/update/current", running + "\n");
        writeAll(root + "/args.txt", "--audio-period 128\n");
        REQUIRE(fs::makeDirs(data + "/tapes/reef wave"));
        writeAll(data + "/tapes/reef wave/project.json", "{}");
        writeAll(data + "/state.json", "{\"lastTape\":\"reef wave\"}");
        make(running, lane, base);
    }

    void make(const std::string& running, const std::string& lane = "stable", const std::string& base = kBase) {
        up.reset();
        tools = new FakeTools();
        UpdaterSettings s;
        s.appRoot = root;
        s.dataDir = data;
        s.baseUrl = base;
        s.lane = lane;
        s.running = running;
        s.caFile = "/some/cacert.pem";
        up.reset(new Updater(s, std::unique_ptr<UpdateTools>(tools)));
        up->setInline(true);
    }

    // Puts a version on the lane: its lane file, its download, and what the download unpacks to.
    std::string publish(const std::string& version, const std::string& lane = "stable",
                        const std::string& extra = std::string()) {
        const std::string url = "https://example.org/dl/namireel-" + version + "-brick.tar.gz";
        const std::string content = "tarball of " + version;
        tools->web[std::string(kBase) + "/" + lane + ".json"] = laneJson(version, url, content, lane, extra);
        tools->web[url] = content;
        tools->archives[content] = slotFiles(version);
        tools->version = version;
        return url;
    }

    UpdateStatus st() const { return up->status(); }
    std::string state(const char* name) const { return readAll(root + "/update/" + name); }
    bool playerDataIntact() const {
        return readAll(data + "/tapes/reef wave/project.json") == "{}" &&
               readAll(data + "/state.json") == "{\"lastTape\":\"reef wave\"}" &&
               readAll(root + "/args.txt") == "--audio-period 128\n";
    }
    // What the updater left in <data>/update besides its folders.
    std::vector<std::string> leftovers() const {
        std::vector<std::string> out, names;
        fs::listDir(data + "/update/download", &names);
        for (const std::string& n : names) out.push_back("download/" + n);
        if (fs::exists(data + "/update/unpack")) out.push_back("unpack");
        return out;
    }
};

}  // namespace

TEST_CASE("updater: off without an address or a launcher") {
    Rig r("0.8.0", "stable", "");
    CHECK(r.st().phase == Phase::Off);
    CHECK_FALSE(r.up->shown());
    r.up->check();
    CHECK(r.st().phase == Phase::Off);
    CHECK(r.tools->fetches == 0);

    // An http:// address is no address.
    r.make("0.8.0", "stable", "http://example.org/nr");
    CHECK_FALSE(r.up->shown());

    // No app folder (not started by the launcher): nothing either.
    UpdaterSettings s;
    s.baseUrl = kBase;
    s.running = "0.8.0";
    Updater bare(s, std::unique_ptr<UpdateTools>(new FakeTools()));
    CHECK_FALSE(bare.shown());
    CHECK(bare.status().phase == Phase::Off);
}

TEST_CASE("updater: no network is no answer, and leaves nothing behind") {
    Rig r;
    CHECK(r.st().phase == Phase::Idle);
    CHECK(r.up->shown());
    r.tools->offline = true;
    r.up->check();
    CHECK(r.st().phase == Phase::NoAnswer);
    CHECK(r.st().detail == "no network");
    CHECK(r.st().checks == 1);
    CHECK(r.leftovers().empty());
    CHECK_FALSE(fs::exists(r.data + "/update/stable.json.part"));
    // Checking again later is allowed.
    r.tools->offline = false;
    r.publish("0.8.1");
    r.up->check();
    CHECK(r.st().phase == Phase::Offer);
}

TEST_CASE("updater: a lane file that is garbage is no answer") {
    Rig r;
    r.tools->web[std::string(kBase) + "/stable.json"] = "<html>moved</html>";
    r.up->check();
    CHECK(r.st().phase == Phase::NoAnswer);
    r.tools->web[std::string(kBase) + "/stable.json"] = laneJson("0.8.1", "https://e.org/x", "abc").substr(0, 60);
    r.up->check();
    CHECK(r.st().phase == Phase::NoAnswer);
    // A test lane file put up as the stable one.
    r.tools->web[std::string(kBase) + "/stable.json"] = laneJson("0.8.1", "https://e.org/x", "abc", "test");
    r.up->check();
    CHECK(r.st().phase == Phase::NoAnswer);
    CHECK(r.st().detail.find("test lane") != std::string::npos);
}

TEST_CASE("updater: an offer, and what the request says about us") {
    Rig r;
    r.publish("0.8.1");
    r.up->check();
    const UpdateStatus s = r.st();
    CHECK(s.phase == Phase::Offer);
    CHECK(s.offered == "0.8.1");
    REQUIRE(s.notes.size() == 3);
    CHECK(s.notes[0] == "first");
    CHECK(s.running == "0.8.0");
    CHECK(s.lane == "stable");
    REQUIRE(r.tools->userAgents.size() == 1);
    CHECK(r.tools->userAgents[0] == "NamiReel/0.8.0");
}

TEST_CASE("updater: nothing newer, a downgrade, a version gone back from") {
    Rig r;
    r.publish("0.8.0");
    r.up->check();
    CHECK(r.st().phase == Phase::UpToDate);
    r.publish("0.7.9");
    r.up->check();
    CHECK(r.st().phase == Phase::UpToDate);
    CHECK(r.st().offered.empty());
    writeAll(r.root + "/update/skip", "0.8.1\n");
    r.publish("0.8.1");
    r.up->check();
    CHECK(r.st().phase == Phase::UpToDate);
    r.publish("0.8.2");
    r.up->check();
    CHECK(r.st().phase == Phase::Offer);
    CHECK(r.st().offered == "0.8.2");
}

TEST_CASE("updater: the test lane") {
    Rig r("0.8.0", "test");
    r.publish("0.8.3", "test");
    r.up->check();
    CHECK(r.st().phase == Phase::Offer);
    CHECK(r.st().lane == "test");
}

TEST_CASE("updater: installing puts the new version beside the old and asks for a restart") {
    Rig r;
    r.publish("0.8.1");
    r.up->check();
    r.up->install();
    const UpdateStatus s = r.st();
    CHECK(s.phase == Phase::Ready);
    CHECK_FALSE(s.goingBack);
    CHECK(r.state("pending") == "install 0.8.1\n");
    CHECK(r.state("current") == "0.8.0\n");   // the launcher changes it, not the app
    AppFolder f(r.root);
    CHECK(f.slotComplete("0.8.1"));
    CHECK(f.slotComplete("0.8.0"));
    CHECK(readAll(r.root + "/v0.8.1/namireel") == "program 0.8.1");
    std::string why;
    CHECK(verifyManifest(r.root + "/v0.8.1", why));
    CHECK(r.leftovers().empty());
    CHECK(r.playerDataIntact());
    // Nothing more happens until the restart.
    r.up->check();
    CHECK(r.st().phase == Phase::Ready);
    r.up->install();
    CHECK(r.tools->fetches == 2);   // the lane file and the download
}

TEST_CASE("updater: a damaged download changes nothing") {
    Rig r;
    const std::string url = r.publish("0.8.1");
    r.up->check();
    r.tools->web[url] = "tarball of 0.8.X";   // same size, other bytes
    r.up->install();
    CHECK(r.st().phase == Phase::Failed);
    CHECK(r.st().detail.find("damaged") != std::string::npos);
    CHECK_FALSE(fs::exists(r.root + "/v0.8.1"));
    CHECK_FALSE(fs::exists(r.root + "/update/pending"));
    CHECK(r.leftovers().empty());
    CHECK(r.playerDataIntact());
    // A download larger than the lane file says is refused by curl's limit.
    r.tools->web[url] = "tarball of 0.8.1 and more";
    r.up->install();
    CHECK(r.st().phase == Phase::Failed);
    CHECK(r.leftovers().empty());
}

TEST_CASE("updater: a download cut short carries on next time") {
    Rig r;
    r.publish("0.8.1");
    r.up->check();
    r.tools->cutAfter = 5;
    r.up->install();
    CHECK(r.st().phase == Phase::Failed);
    CHECK(fs::exists(r.data + "/update/download/namireel-0.8.1-brick.tar.gz.part"));
    CHECK_FALSE(fs::exists(r.root + "/v0.8.1"));
    // Again: it asks for the rest, and finishes.
    r.up->install();
    CHECK(r.st().phase == Phase::Ready);
    REQUIRE(r.tools->resumed.size() == 3);
    CHECK_FALSE(r.tools->resumed[1]);
    CHECK(r.tools->resumed[2]);
    CHECK(r.leftovers().empty());
}

TEST_CASE("updater: what was kept from another version's download is thrown away") {
    Rig r;
    REQUIRE(fs::makeDirs(r.data + "/update/download"));
    writeAll(r.data + "/update/download/namireel-0.7.5-brick.tar.gz.part", "old");
    writeAll(r.data + "/update/download/namireel-0.8.1-brick.tar.gz.part", "garbage that is not a prefix");
    r.publish("0.8.1");
    r.up->check();
    r.up->install();
    CHECK(r.st().phase == Phase::Ready);
    CHECK(r.leftovers().empty());
}

TEST_CASE("updater: a full card") {
    Rig r;
    r.publish("0.8.1");
    r.up->check();
    r.tools->free = 1000;
    r.up->install();
    CHECK(r.st().phase == Phase::Failed);
    CHECK(r.st().detail.find("not enough room") != std::string::npos);
    CHECK(r.tools->fetches == 1);   // the download was not even started
    // A write that fails part way (curl's exit 23) is a failure, not "no network".
    r.tools->free = -1;
    r.tools->failWith = "could not write the download (is the card full?)";
    r.up->install();
    CHECK(r.st().phase == Phase::Failed);
    CHECK(r.leftovers().empty());
    CHECK_FALSE(fs::exists(r.root + "/v0.8.1"));
}

TEST_CASE("updater: a new version that fails its checks is not kept") {
    Rig r;
    r.publish("0.8.1");
    r.up->check();
    r.tools->selfTestFails = "its program fails its self-test (signal 11)";
    r.up->install();
    CHECK(r.st().phase == Phase::Failed);
    CHECK(r.st().detail.find("did not pass its checks") != std::string::npos);
    CHECK_FALSE(fs::exists(r.root + "/v0.8.1"));
    CHECK_FALSE(fs::exists(r.root + "/update/pending"));
    CHECK(r.leftovers().empty());
    // Fixed (say the card was full when it ran): installing again works.
    r.tools->selfTestFails.clear();
    r.up->install();
    CHECK(r.st().phase == Phase::Ready);
}

TEST_CASE("updater: an archive with a path outside the app is refused before unpacking") {
    Rig r;
    r.publish("0.8.1");
    r.tools->extraNames["tarball of 0.8.1"] = {"NamiReel/../../NamiReel/state.json"};
    r.up->check();
    r.up->install();
    CHECK(r.st().phase == Phase::Failed);
    CHECK_FALSE(fs::exists(r.data + "/update/unpack"));
    CHECK(r.playerDataIntact());
}

TEST_CASE("updater: an archive that unpacks to the wrong version is refused") {
    Rig r;
    r.publish("0.8.1");
    r.tools->archives["tarball of 0.8.1"] = slotFiles("0.8.9");
    r.up->check();
    r.up->install();
    CHECK(r.st().phase == Phase::Failed);
    CHECK_FALSE(fs::exists(r.root + "/v0.8.1"));
}

TEST_CASE("updater: unpacking that fails (a full card) cleans up") {
    Rig r;
    r.publish("0.8.1");
    r.up->check();
    r.tools->unpackFails = "tar: write error: No space left on device";
    r.up->install();
    CHECK(r.st().phase == Phase::Failed);
    CHECK(r.leftovers().empty());
    CHECK_FALSE(fs::exists(r.root + "/v0.8.1"));
}

TEST_CASE("updater: an old copy of the new version in the way is replaced") {
    Rig r;
    writeSlot(r.root + "/v0.8.1", slotFiles("0.8.1-old"));
    r.publish("0.8.1");
    r.up->check();
    r.up->install();
    CHECK(r.st().phase == Phase::Ready);
    CHECK(readAll(r.root + "/v0.8.1/namireel") == "program 0.8.1");
    CHECK_FALSE(fs::exists(r.root + "/trash-v0.8.1"));
}

TEST_CASE("updater: stopping a download") {
    Rig r;
    r.publish("0.8.1");
    r.up->check();
    // The player presses B part way through the download: what came is kept, and the offer
    // stands.
    Updater* u = r.up.get();
    r.tools->cutAfter = 4;
    r.tools->during = [u] { u->cancel(); };
    r.up->install();
    CHECK(r.st().phase == Phase::Offer);
    CHECK(r.st().detail == "stopped");
    CHECK(readAll(r.data + "/update/download/namireel-0.8.1-brick.tar.gz.part") == "tarb");
    CHECK_FALSE(fs::exists(r.root + "/v0.8.1"));
    // Not downloading: cancel does nothing.
    r.tools->during = nullptr;
    r.up->cancel();
    r.up->install();
    CHECK(r.st().phase == Phase::Ready);
    CHECK(r.tools->resumed.back());
}

TEST_CASE("updater: going back") {
    Rig r;
    CHECK(r.st().previous.empty());
    r.up->goBack();
    CHECK_FALSE(fs::exists(r.root + "/update/pending"));

    writeSlot(r.root + "/v0.7.0", slotFiles("0.7.0"));
    writeAll(r.root + "/update/previous", "0.7.0\n");
    r.make("0.8.0");
    CHECK(r.st().previous == "0.7.0");
    r.up->goBack();
    CHECK(r.st().phase == Phase::Ready);
    CHECK(r.st().goingBack);
    CHECK(r.state("pending") == "back\n");
    CHECK(r.playerDataIntact());

    // An incomplete previous version is not offered.
    removeTree(r.root + "/v0.7.0/namireel");
    fs::removeFile(r.root + "/v0.7.0/namireel");
    fs::removeFile(r.root + "/update/pending");
    r.make("0.8.0");
    CHECK(r.st().previous.empty());
}

TEST_CASE("updater: coming up, and the launcher's note") {
    Rig r;
    r.up->cameUp();
    CHECK(r.state("up") == "0.8.0\n");
    CHECK(r.up->takeNote().empty());
    writeAll(r.root + "/update/note", "back 0.8.1 0.8.0 auto\n");
    CHECK(r.up->takeNote() == "back 0.8.1 0.8.0 auto");
    CHECK_FALSE(fs::exists(r.root + "/update/note"));
}

TEST_CASE("updater: the lane from lane.txt") {
    TempDir t;
    AppFolder f(t.path);
    CHECK(f.laneFromFile() == "stable");
    writeAll(t / "lane.txt", "test\r\n");
    CHECK(f.laneFromFile() == "test");
    writeAll(t / "lane.txt", "stable please\n");
    CHECK(f.laneFromFile() == "stable");
    writeAll(t / "lane.txt", "");
    CHECK(f.laneFromFile() == "stable");
}

TEST_CASE("updater: on its own thread") {
    Rig r;
    r.publish("0.8.1");
    r.up->setInline(false);
    r.up->check();
    r.up->wait();
    CHECK(r.st().phase == Phase::Offer);
    r.up->install();
    r.up->wait();
    CHECK(r.st().phase == Phase::Ready);
    r.up->cameUp();
    r.up->wait();
    CHECK(r.state("up") == "0.8.0\n");
}

TEST_CASE("scripted updates: the same pictures every time") {
    ScriptedUpdates s("0.8.0");
    CHECK(s.shown());
    CHECK(s.status().phase == Phase::Idle);
    CHECK(s.status().previous == "0.7.0");
    s.check();
    CHECK(s.status().phase == Phase::Checking);
    for (int i = 0; i < 40; ++i) s.tick(1.0 / 60.0);
    CHECK(s.status().phase == Phase::Offer);
    CHECK(s.status().offered == "0.8.1");
    s.install();
    for (int i = 0; i < 90; ++i) s.tick(1.0 / 60.0);
    CHECK(s.status().phase == Phase::Downloading);
    CHECK(s.status().got > 0);
    s.cancel();
    CHECK(s.status().phase == Phase::Offer);
    s.install();
    for (int i = 0; i < 400; ++i) s.tick(1.0 / 60.0);
    CHECK(s.status().phase == Phase::Ready);
    ScriptedUpdates b("0.8.0");
    b.goBack();
    CHECK(b.status().phase == Phase::Ready);
    CHECK(b.status().goingBack);
}
