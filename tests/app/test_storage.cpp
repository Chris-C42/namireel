// SPDX-License-Identifier: GPL-3.0-or-later
// The system sheet, and tapes on storage: save, reopen, new tapes, autosave.
#include <cmath>

#include "doctest.h"

#include "app/storage.h"
#include "engines/tide.h"
#include "model/compare.h"
#include "model/fs.h"
#include "harness.h"

using namespace nr;
using namespace nrtest;

namespace {

// What a fresh data folder calls its first tapes.
const std::vector<std::string> kTapes = newTapeNames(3);

}  // namespace

TEST_CASE("sheet: tempo and key changes while it is open are one undo step") {
    TempDir dir;
    Driver d(dir.path);
    Desk& desk = d.core().desk();
    const int depth = d.doc().undoDepth();
    d.tap(Btn::Menu);
    REQUIRE(desk.sheetOpen());
    CHECK(desk.sheet().selected() == SystemSheet::kTempo);
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.tap(Btn::R1);
    CHECK(d.doc().arrangement().bpm == 112.0);
    d.tap(Btn::Down);
    d.tap(Btn::Right);   // key: C#
    d.tap(Btn::Down);
    d.tap(Btn::Right);   // scale: natural minor
    d.tap(Btn::Down);
    d.tap(Btn::Left);    // machine: pocket -> clean
    CHECK(d.doc().arrangement().machine == "nami.clean");
    d.tap(Btn::Menu);
    CHECK_FALSE(desk.sheetOpen());
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK(std::string(d.doc().undoLabel()) == "settings");
    CHECK(d.doc().arrangement().root == 1);
    CHECK(d.doc().arrangement().scale == 1);

    d.tap(Btn::F2);
    CHECK(d.doc().arrangement().bpm == 100.0);
    CHECK(d.doc().arrangement().root == 0);
    CHECK(d.doc().arrangement().machine == "nami.pocket");
    d.chord(Btn::Select, Btn::F2);
    CHECK(d.doc().arrangement().bpm == 112.0);
    CHECK(d.doc().arrangement().machine == "nami.clean");

    // The keys follow the key: degree 1 in C# minor, octave 4, is C#4.
    CHECK(d.core().desk().keys().noteFor(d.studio(), 0) == 61);
    CHECK(d.core().desk().keys().noteFor(d.studio(), 2) == 64);   // E4: the minor third
}

TEST_CASE("sheet: quit") {
    TempDir dir;
    Driver d(dir.path);
    d.tap(Btn::Menu);
    REQUIRE(d.app().selectSheetRow("quit"));
    CHECK(d.core().desk().sheet().selected() == SystemSheet::kQuit);
    CHECK_FALSE(d.app().wantsQuit());
    d.tap(Btn::A);
    CHECK(d.app().wantsQuit());
}

TEST_CASE("storage: a new tape has the starting sound") {
    TempDir dir;
    Driver d(dir.path);
    const Project& p = d.doc().project();
    CHECK(d.core().tapeName() == kTapes[0]);
    CHECK(fs::isFile(fs::join(dir.path, "tapes/" + kTapes[0] + "/project.json")));
    CHECK(p.arrangement->bpm == 100.0);
    CHECK(p.arrangement->sigNum == 4);
    CHECK(p.arrangement->sigDen == 4);
    CHECK(p.arrangement->root == 0);
    CHECK(p.arrangement->scale == 0);
    CHECK(p.arrangement->machine == "nami.pocket");
    for (int t = 0; t < kTracks; ++t) {
        CHECK(p.sounds[(size_t)t].instrument.id == "nami.tide");
        CHECK(p.sounds[(size_t)t].instrument.params[Tide::kCutoff] == doctest::Approx(0.55f));
        CHECK(p.sounds[(size_t)t].fx[1].id.empty());
        if (t > 0) CHECK(p.sounds[(size_t)t].fx[0].id.empty());
    }
    CHECK(p.sounds[0].fx[0].id == "nami.cove");
    CHECK(p.focusTrack == 0);
    CHECK(d.doc().undoDepth() == 0);
}

TEST_CASE("storage: save, close, and open again: the tape comes back") {
    TempDir dir;
    Project saved;
    {
        Driver d(dir.path);
        Document& doc = d.doc();
        Clip c;
        c.start = 960;
        c.length = 3840;
        Note n;
        n.start = 0;
        n.length = 480;
        n.pitch = 62;
        c.notes.push_back(n);
        REQUIRE(doc.commit("clip", insertClip(doc.arrangement(), 2, c, doc)));
        d.frame();
        d.chord(Btn::Menu, Btn::Right);
        d.tap(Btn::Down);
        d.tap(Btn::Down);   // focus track 3, where the clip is
        d.studio().locate(960 * 30);
        d.frames(3);
        d.hold(Btn::X);     // print it: the take must come back too
        REQUIRE(doc.arrangement().tracks[2]->regions.size() == 1);
        d.doc().setParam(4, 0, Tide::kShape, 0.9f);
        Strip st = doc.project().strips[5];
        st.mute = true;
        st.level = 0.4f;
        doc.setStrip(5, st);
        d.frame();
        d.app().saveNow();
        saved = doc.project();
    }
    Driver again(dir.path);
    CHECK(again.core().tapeName() == kTapes[0]);
    const Project& p = again.doc().project();
    CHECK(equal(*p.arrangement, *saved.arrangement));
    for (int t = 0; t < kTracks; ++t) {
        CHECK(equal(p.sounds[(size_t)t], saved.sounds[(size_t)t]));
        CHECK(equal(p.strips[(size_t)t], saved.strips[(size_t)t]));
    }
    CHECK(p.focusTrack == 2);
    const TrackLane& lane = *p.arrangement->tracks[2];
    REQUIRE(lane.regions.size() == 1);
    CHECK(again.doc().takes().contains(lane.regions[0].take));

    // And it plays: the printed note is heard.
    again.chord(Btn::Menu, Btn::Right);
    again.studio().locate(0);
    again.frames(2);
    const int64_t at = again.heardFrames();
    again.tap(Btn::Start);
    again.frames(90);
    CHECK(rms(again.audio(), at + 960 * 30 + 2400, at + 960 * 30 + 9600) > 0.005);
}

TEST_CASE("storage: new tape from the sheet; the last tape opens next time") {
    TempDir dir;
    {
        Driver d(dir.path);
        d.doc().setParam(0, 0, Tide::kShape, 0.1f);
        d.tap(Btn::Menu);
        REQUIRE(d.app().selectSheetRow("new tape"));
        REQUIRE(d.core().desk().sheet().selected() == SystemSheet::kNewTape);
        d.tap(Btn::A);
        CHECK_FALSE(d.core().desk().sheetOpen());
        CHECK(d.core().tapeName() == kTapes[1]);
        CHECK(d.doc().project().sounds[0].instrument.params[Tide::kShape] == doctest::Approx(0.38f));
        d.doc().setParam(1, 0, Tide::kShape, 0.7f);
        d.app().saveNow();
    }
    {
        Driver d(dir.path);
        CHECK(d.core().tapeName() == kTapes[1]);
        CHECK(d.doc().project().sounds[1].instrument.params[Tide::kShape] == doctest::Approx(0.7f));
    }
    // The first tape kept its change: it was saved when the new one was made.
    AppConfig cfg;
    cfg.dataDir = dir.path;
    cfg.openProject = fs::join(dir.path, "tapes/" + kTapes[0]);
    App app(cfg);
    AppCore* core = debugCore(app);
    REQUIRE(core);
    CHECK(core->tapeName() == kTapes[0]);
    CHECK(core->doc().project().sounds[0].instrument.params[Tide::kShape] == doctest::Approx(0.1f));
}

TEST_CASE("storage: autosave 20 seconds after the last change, but not while recording") {
    TempDir dir;
    Driver d(dir.path, false);
    d.frames(2);
    CHECK_FALSE(d.core().dirty());
    d.doc().setParam(0, 0, Tide::kShape, 0.2f);
    d.seconds(19.0);
    CHECK(d.core().dirty());
    d.seconds(1.5);
    CHECK_FALSE(d.core().dirty());

    d.tap(Btn::F1);   // recording
    REQUIRE(d.core().recorder().on());
    d.doc().setParam(0, 0, Tide::kShape, 0.3f);
    d.seconds(22.0);
    CHECK(d.core().dirty());
    d.tap(Btn::F1);
    d.seconds(21.0);
    CHECK_FALSE(d.core().dirty());
}
