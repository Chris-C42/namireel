// SPDX-License-Identifier: GPL-3.0-or-later
// Printing and saving on the worker thread: the same results as in place, the tape locked
// while a print is out, and the player's preferences in the system sheet.
#include <chrono>
#include <cmath>
#include <string>
#include <thread>
#include <vector>

#include "doctest.h"

#include "app/storage.h"
#include "engines/tide.h"
#include "model/compare.h"
#include "model/fs.h"
#include "harness.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int64_t kBarFrames = kBar * 30;   // at 100 BPM

// What a fresh data folder calls its first four tapes.
const std::vector<std::string> kTapes = newTapeNames(4);

Clip phrase() {
    Clip c;
    c.start = 0;
    c.length = 2 * kBar;
    const int pitches[4] = {60, 64, 67, 72};
    for (int i = 0; i < 4; ++i) {
        Note n;
        n.start = i * 1680 + 240;
        n.length = 600;
        n.pitch = (uint8_t)pitches[i];
        n.velocity = 100;
        c.notes.push_back(n);
    }
    return c;
}

// Track 2 with the phrase on it, the clean machine, the TAPE room, the playhead on the clip.
void setUp(Driver& d) {
    Document& doc = d.doc();
    REQUIRE(doc.commit("clean", setMachine(doc.arrangement(), "nami.clean")));
    REQUIRE(doc.commit("clip", insertClip(doc.arrangement(), 1, phrase(), doc)));
    d.chord(Btn::Menu, Btn::R1);
    d.chord(Btn::Menu, Btn::Right);
    REQUIRE(d.core().desk().room() == RoomId::Tape);
    REQUIRE(d.doc().project().focusTrack == 1);
    d.frames(2);
}

// Frames go by until the worker has nothing out, for at most ten seconds of real time.
void waitForWorker(Driver& d) {
    for (int i = 0; i < 10000 && d.core().working(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        d.frame();
    }
    REQUIRE_FALSE(d.core().working());
}

std::vector<int16_t> onlyTake(Driver& d) {
    const TrackLane& lane = *d.doc().arrangement().tracks[1];
    REQUIRE(lane.regions.size() == 1);
    const TakePtr take = d.doc().takes().get(lane.regions[0].take);
    REQUIRE(bool(take));
    return take->pcm;
}

}  // namespace

TEST_CASE("print: on the worker thread it gives the take it gives in place, as one undo step") {
    std::vector<int16_t> pcm[2];
    for (int mode = 0; mode < 2; ++mode) {
        CAPTURE(mode);
        TempDir dir;
        Driver d(dir.path);
        d.core().setJobMode(mode == 0 ? AppCore::JobMode::InPlace : AppCore::JobMode::Worker);
        setUp(d);
        const int depth = d.doc().undoDepth();

        d.down(Btn::X);
        d.frames(31);   // X held for half a second: the print starts in this frame
        if (mode == 1) {
            // It is out on the worker: nothing has landed, the tape is locked, the strip says so.
            CHECK(d.core().printing());
            CHECK(d.studio().tapeLocked);
            CHECK(d.studio().busy == "printing");
            CHECK(d.doc().arrangement().tracks[1]->clips.size() == 1);
            CHECK(d.doc().undoDepth() == depth);
            waitForWorker(d);
        }
        d.up(Btn::X);
        d.frame();
        CHECK_FALSE(d.core().printing());
        CHECK_FALSE(d.studio().tapeLocked);
        d.frame();
        CHECK(d.studio().busy.empty());

        const TrackLane& lane = *d.doc().arrangement().tracks[1];
        CHECK(lane.clips.empty());
        REQUIRE(lane.regions.size() == 1);
        CHECK(lane.regions[0].start == 0);
        CHECK(lane.regions[0].length == 2 * kBarFrames);
        CHECK(d.doc().undoDepth() == depth + 1);
        CHECK(std::string(d.doc().undoLabel()) == "print");
        pcm[mode] = onlyTake(d);

        d.tap(Btn::F2);
        CHECK(d.doc().arrangement().tracks[1]->regions.empty());
        CHECK(d.doc().arrangement().tracks[1]->clips.size() == 1);
    }
    REQUIRE(pcm[0].size() == size_t(2 * kBarFrames) * 2);
    CHECK(pcm[0] == pcm[1]);
    // It is sound, not silence.
    long loud = 0;
    for (int16_t v : pcm[0]) loud += (v > 1000 || v < -1000) ? 1 : 0;
    CHECK(loud > 1000);
}

TEST_CASE("print: while one is out, the tape cannot be edited, and everything else carries on") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    const int depth = doc.undoDepth();

    // Hold the lock by hand, as the app does from X until the take lands.
    s.tapeLocked = true;
    const ArrangementPtr before = doc.project().arrangement;

    d.hold(Btn::B);                     // lift
    d.tap(Btn::X);                      // split
    d.tap(Btn::A);                      // loop
    d.tap(Btn::F2);                     // undo
    d.chord(Btn::Select, Btn::F2);      // redo
    d.tap(Btn::F1);                     // record
    CHECK_FALSE(d.core().recorder().on());
    d.tap(Btn::Menu);                   // the system sheet (it edits the tape)
    CHECK_FALSE(d.core().desk().sheetOpen());
    d.down(Btn::R2);                    // tempo on the stick
    d.stick(false, 1.f, 0.f);
    d.frames(20);
    d.stick(false, 0.f, 0.f);
    d.up(Btn::R2);
    d.frame();
    d.stick(false, 0.f, 0.8f);          // loop length
    d.frame();
    d.stick(false, 0.f, 0.f);
    d.frame();
    d.chord(Btn::Menu, Btn::Left);      // NOTES: quantize, transpose, delete
    d.tap(Btn::X);
    d.tap(Btn::Up);
    d.tap(Btn::B);
    CHECK((doc.project().arrangement == before));
    CHECK(doc.undoDepth() == depth);
    CHECK(s.flash == "printing: one moment");

    // Free: rooms, the playhead, the transport, playing, the sound, the mixer.
    d.chord(Btn::Menu, Btn::Right);
    CHECK(d.core().desk().room() == RoomId::Tape);
    d.tap(Btn::Right);
    d.frames(2);
    CHECK(s.live.tapeFrame == kBarFrames);
    d.tap(Btn::Start);
    d.frames(10);
    CHECK(s.live.playing);
    d.tap(Btn::Start);
    d.down(Btn::L2);
    d.frame();
    const int64_t t0 = d.heardFrames();
    d.down(Btn::Down);
    d.frames(20);
    d.up(Btn::Down);
    d.up(Btn::L2);
    d.frames(4);
    CHECK(rms(d.audio(), t0 + 2400, d.heardFrames()) > 0.01);
    const float shape = doc.project().sounds[1].instrument.params[Tide::kShape];
    d.chord(Btn::Menu, Btn::Up);
    d.tap(Btn::Up);                     // a nudge
    CHECK(doc.project().sounds[1].instrument.params[Tide::kShape] > shape);

    // Unlocked, the same buttons work again.
    s.tapeLocked = false;
    d.chord(Btn::Menu, Btn::Right);
    d.studio().locate(0);
    d.frames(3);
    d.hold(Btn::B);
    CHECK(doc.arrangement().tracks[1]->clips.empty());
    d.tap(Btn::F2);
    CHECK(doc.arrangement().tracks[1]->clips.size() == 1);

    // A print cannot start while recording, and recording cannot start under a print.
    d.tap(Btn::F1);
    REQUIRE(d.core().recorder().on());
    d.hold(Btn::X);
    CHECK_FALSE(d.core().printing());
    CHECK(doc.arrangement().tracks[1]->regions.empty());
    d.tap(Btn::F1);
    d.tap(Btn::Start);
}

TEST_CASE("save: on the worker thread it writes the files it writes in place") {
    std::string json[2];
    std::vector<std::string> files[2];
    for (int mode = 0; mode < 2; ++mode) {
        CAPTURE(mode);
        TempDir dir;
        Driver d(dir.path);
        d.core().setJobMode(mode == 0 ? AppCore::JobMode::InPlace : AppCore::JobMode::Worker);
        setUp(d);
        d.hold(Btn::X);         // a take to write
        waitForWorker(d);
        REQUIRE(d.doc().arrangement().tracks[1]->regions.size() == 1);
        d.doc().setParam(3, 0, Tide::kShape, 0.9f);
        d.frame();
        REQUIRE(d.core().dirty());

        // "save now" in the system sheet.
        d.tap(Btn::Menu);
        REQUIRE(d.app().selectSheetRow("save now"));
        REQUIRE(d.core().desk().sheet().selected() == SystemSheet::kSave);
        d.down(Btn::A);
        d.frame();
        if (mode == 1) {
            CHECK(d.core().saving());
            CHECK(d.studio().busy == "saving");
            // Editing goes on while it writes, and what changes now is not part of this save.
            d.doc().setParam(4, 0, Tide::kShape, 0.2f);
        }
        d.up(Btn::A);
        d.frame();
        waitForWorker(d);
        CHECK_FALSE(d.core().saving());
        CHECK(d.studio().flash == "saved " + kTapes[0]);
        CHECK(d.core().dirty() == (mode == 1));   // the late change is still to be saved
        const std::string tape = fs::join(dir.path, "tapes/" + kTapes[0]);
        REQUIRE(fs::readFile(fs::join(tape, "project.json"), &json[mode]));
        REQUIRE(fs::listDir(fs::join(tape, "takes"), &files[mode]));
        d.tap(Btn::Menu);
        d.core().setJobMode(AppCore::JobMode::InPlace);
    }
    CHECK(json[0] == json[1]);
    CHECK(files[0] == files[1]);
    CHECK(files[0].size() == 1);
    CHECK(json[0].size() > 1000);
}

TEST_CASE("autosave: on the worker it lands by itself, and leaving waits for it") {
    TempDir dir;
    {
        Driver d(dir.path, false);
        d.core().setJobMode(AppCore::JobMode::Worker);
        d.frames(2);
        d.doc().setParam(0, 0, Tide::kShape, 0.21f);
        d.seconds(19.0);
        CHECK(d.core().dirty());
        d.seconds(1.5);
        waitForWorker(d);
        CHECK_FALSE(d.core().dirty());
        // A change, then straight out: the destructor writes it.
        d.doc().setParam(0, 0, Tide::kShape, 0.33f);
        d.frame();
    }
    Driver again(dir.path);
    CHECK(again.doc().project().sounds[0].instrument.params[Tide::kShape] == doctest::Approx(0.33f));
}

TEST_CASE("sheet: the player's preferences change at once, are not undo steps, and come back") {
    TempDir dir;
    {
        Driver d(dir.path);
        Desk& desk = d.core().desk();
        const Prefs fresh;
        CHECK(samePrefs(d.studio().prefs, fresh));
        CHECK(fresh.noteLayout == NoteLayout::Clockwise);
        CHECK_FALSE(fresh.countIn);
        CHECK(fresh.recordQuantize == 0);
        CHECK(fresh.recordClick);
        const int depth = d.doc().undoDepth();

        d.tap(Btn::Menu);
        REQUIRE(desk.sheetOpen());
        REQUIRE(d.app().selectSheetRow("note layout"));
        REQUIRE(desk.sheet().selected() == SystemSheet::kLayout);
        d.tap(Btn::Right);
        CHECK(d.studio().prefs.noteLayout == NoteLayout::Alternating);
        d.tap(Btn::Right);
        CHECK(d.studio().prefs.noteLayout == NoteLayout::LeftToRight);
        d.tap(Btn::Right);
        d.tap(Btn::Right);
        CHECK(d.studio().prefs.noteLayout == NoteLayout::Clockwise);   // round again
        d.tap(Btn::Left);
        CHECK(d.studio().prefs.noteLayout == NoteLayout::Thirds);
        d.tap(Btn::Left);
        CHECK(d.studio().prefs.noteLayout == NoteLayout::LeftToRight);
        // Count-in: off, one bar, two bars, and round again.
        d.tap(Btn::Down);
        REQUIRE(desk.sheet().selected() == SystemSheet::kCountIn);
        d.tap(Btn::Right);
        CHECK(d.studio().prefs.countIn == 1);
        d.tap(Btn::Right);
        CHECK(d.studio().prefs.countIn == 2);
        d.tap(Btn::Right);
        CHECK(d.studio().prefs.countIn == 0);
        d.tap(Btn::Left);
        CHECK(d.studio().prefs.countIn == 2);
        // Its style: clicks over a still tape, or a pre-roll.
        d.tap(Btn::Down);
        REQUIRE(desk.sheet().selected() == SystemSheet::kCountStyle);
        CHECK(d.studio().prefs.countStyle == CountStyle::Click);
        d.tap(Btn::Right);
        CHECK(d.studio().prefs.countStyle == CountStyle::PreRoll);
        // Record quantize: off, 1/32, 1/16, 1/16 triplet, 1/8, 1/8 triplet.
        d.tap(Btn::Down);
        REQUIRE(desk.sheet().selected() == SystemSheet::kRecQuantize);
        const int grids[6] = {kQuantizeThirtySecond, kQuantizeSixteenth, kQuantizeSixteenthTriplet, kQuantizeEighth,
                              kQuantizeEighthTriplet, 0};
        for (int i = 0; i < 6; ++i) {
            d.tap(Btn::Right);
            CHECK(d.studio().prefs.recordQuantize == grids[i]);
        }
        for (int i = 0; i < 3; ++i) d.tap(Btn::Left);
        CHECK(d.studio().prefs.recordQuantize == kQuantizeSixteenthTriplet);
        d.tap(Btn::Right);
        CHECK(d.studio().prefs.recordQuantize == kQuantizeEighth);
        // Swing, 0 to 75 %: one at a time, ten with the shoulders, stopping at the ends.
        d.tap(Btn::Down);
        REQUIRE(desk.sheet().selected() == SystemSheet::kSwing);
        d.tap(Btn::Left);
        CHECK(d.studio().prefs.recordSwing == 0.f);
        for (int i = 0; i < 3; ++i) d.tap(Btn::Right);
        d.tap(Btn::R1);
        d.tap(Btn::R1);
        d.tap(Btn::R1);
        CHECK(d.studio().prefs.recordSwing == doctest::Approx(0.33f));
        for (int i = 0; i < 6; ++i) d.tap(Btn::R1);
        CHECK(d.studio().prefs.recordSwing == doctest::Approx(0.75f));
        for (int i = 0; i < 4; ++i) d.tap(Btn::L1);
        d.tap(Btn::Left);
        d.tap(Btn::Left);
        CHECK(d.studio().prefs.recordSwing == doctest::Approx(0.33f));
        CHECK(d.doc().arrangement().bpm == 100.0);   // the shoulders left the tempo alone on this row
        // Strength, 0 to 100 %.
        d.tap(Btn::Down);
        REQUIRE(desk.sheet().selected() == SystemSheet::kStrength);
        CHECK(d.studio().prefs.recordStrength == 1.f);
        d.tap(Btn::Right);
        CHECK(d.studio().prefs.recordStrength == 1.f);
        d.tap(Btn::L1);
        d.tap(Btn::L1);
        d.tap(Btn::Left);
        CHECK(d.studio().prefs.recordStrength == doctest::Approx(0.79f));
        d.tap(Btn::Down);
        REQUIRE(desk.sheet().selected() == SystemSheet::kRecClick);
        d.tap(Btn::Left);
        CHECK_FALSE(d.studio().prefs.recordClick);
        // The list is longer than the sheet: it has scrolled to keep the selection in sight.
        CHECK(desk.sheet().firstVisible() > 0);
        CHECK(desk.sheet().selected() < desk.sheet().firstVisible() + SystemSheet::kVisibleRows);
        d.tap(Btn::Menu);
        CHECK_FALSE(desk.sheetOpen());

        CHECK(d.doc().undoDepth() == depth);   // none of it was a step
        CHECK_FALSE(d.core().dirty());         // nor a change to the tape
        // The layout is in use at once: Left is now the first degree.
        CHECK(desk.keys().noteFor(d.studio(), KeySurface::keyOf(Btn::Left)) == 60);

        // The zoom is the player's too.
        d.chord(Btn::Menu, Btn::Right);
        d.down(Btn::R2);
        d.frame();
        d.stick(true, 0.8f, 0.f);
        d.frame();
        d.stick(true, 0.f, 0.f);
        d.up(Btn::R2);
        d.frame();
        CHECK(d.studio().zoomBars == 16);

        // Written a second after the last change, without waiting for the tape to be saved.
        d.seconds(1.2);
        std::string text;
        REQUIRE(fs::readFile(fs::join(dir.path, "state.json"), &text));
        CHECK(text.find("left to right") != std::string::npos);
        CHECK(text.find("\"tapeZoom\": 16") != std::string::npos);
        // A change right before leaving is kept as well.
        d.studio().prefs.recordClick = true;
        d.core().prefsChanged();
        d.frame();
    }
    {
        Driver d(dir.path);
        CHECK(d.core().tapeName() == kTapes[0]);
        CHECK(d.studio().prefs.noteLayout == NoteLayout::LeftToRight);
        CHECK(d.studio().prefs.countIn == 2);
        CHECK(d.studio().prefs.countStyle == CountStyle::PreRoll);
        CHECK(d.studio().prefs.recordQuantize == kQuantizeEighth);
        CHECK(d.studio().prefs.recordSwing == doctest::Approx(0.33f));
        CHECK(d.studio().prefs.recordStrength == doctest::Approx(0.79f));
        CHECK(d.studio().prefs.recordClick);
        CHECK(d.studio().zoomBars == 16);
        // A new tape keeps them: they are the player's, not the tape's.
        d.tap(Btn::Menu);
        REQUIRE(d.app().selectSheetRow("new tape"));
        d.tap(Btn::A);
        CHECK(d.core().tapeName() == kTapes[1]);
        CHECK(d.studio().prefs.noteLayout == NoteLayout::LeftToRight);
        CHECK(d.studio().zoomBars == 16);
    }
    {
        // A state file from milestone 1 has only the last tape in it.
        REQUIRE(fs::writeFile(fs::join(dir.path, "state.json"), "{\n  \"lastTape\": \"" + kTapes[0] + "\"\n}\n"));
        Driver d(dir.path);
        CHECK(d.core().tapeName() == kTapes[0]);
        CHECK(samePrefs(d.studio().prefs, Prefs()));
        CHECK(d.studio().zoomBars == 8);
    }
    {
        // One from wave 2: the count-in was on or off, and there were two grids.
        REQUIRE(fs::writeFile(fs::join(dir.path, "state.json"),
                              "{\n  \"lastTape\": \"" + kTapes[0] + "\",\n  \"noteLayout\": \"thirds\",\n  \"countIn\": true,\n"
                              "  \"recordQuantize\": 16,\n  \"recordClick\": false,\n  \"tapeZoom\": 4\n}\n"));
        Driver d(dir.path);
        const Prefs& p = d.studio().prefs;
        CHECK(p.noteLayout == NoteLayout::Thirds);
        CHECK(p.countIn == 1);
        CHECK(p.countStyle == CountStyle::Click);
        CHECK(p.recordQuantize == kQuantizeSixteenth);
        CHECK(p.recordSwing == 0.f);
        CHECK(p.recordStrength == 1.f);
        CHECK_FALSE(p.recordClick);
        CHECK(p.rollGrid == kPPQ / 4);
        CHECK(p.rollBars == 2);
        CHECK_FALSE(p.rollAllTwelve);
        CHECK(d.studio().zoomBars == 4);
    }
}

TEST_CASE("new tape: on the worker the open tape is written first, locked meanwhile, and no frame waits for it") {
    TempDir dir;
    {
        Driver d(dir.path);
        d.core().setJobMode(AppCore::JobMode::Worker);
        setUp(d);   // a clip on track 2: something to save
        d.doc().setParam(3, 0, Tide::kShape, 0.9f);
        d.frame();
        REQUIRE(d.core().dirty());

        d.tap(Btn::Menu);
        REQUIRE(d.app().selectSheetRow("new tape"));
        REQUIRE(d.core().desk().sheet().selected() == SystemSheet::kNewTape);
        d.down(Btn::A);
        d.frame();
        // Asked for, not yet done: the open tape is still the open tape, and it is locked.
        CHECK_FALSE(d.core().desk().sheetOpen());
        CHECK(d.core().changingTape());
        CHECK(d.core().tapeName() == kTapes[0]);
        CHECK(d.studio().tapeLocked);
        CHECK(d.studio().refusedWhileLocked());
        CHECK(d.studio().flash == "saving: one moment");
        CHECK(d.doc().arrangement().tracks[1]->clips.size() == 1);
        d.core().newTape();   // asked again meanwhile: once is enough
        d.up(Btn::A);
        d.frame();
        waitForWorker(d);     // the old tape lands, the new one opens, and its first save lands
        d.frames(2);
        waitForWorker(d);
        CHECK_FALSE(d.core().changingTape());
        CHECK(d.core().tapeName() == kTapes[1]);
        CHECK_FALSE(d.studio().tapeLocked);
        CHECK(d.studio().flash == "new tape " + kTapes[1]);
        CHECK(d.doc().arrangement().tracks[1]->clips.empty());
        CHECK(d.doc().undoDepth() == 0);
        CHECK_FALSE(d.core().dirty());
        CHECK(fs::isFile(fs::join(dir.path, "tapes/" + kTapes[1] + "/project.json")));
        // The lock is the print's again.
        d.studio().tapeLocked = true;
        d.studio().refusedWhileLocked();
        CHECK(d.studio().flash == "printing: one moment");
        d.studio().tapeLocked = false;

        // With nothing to write the change comes on the next frame; and again at once.
        d.core().newTape();
        d.frame();
        CHECK(d.core().tapeName() == kTapes[2]);
        d.doc().setParam(0, 0, Tide::kShape, 0.15f);
        d.core().newTape();
        d.frames(2);
        waitForWorker(d);
        d.frames(2);
        waitForWorker(d);
        CHECK(d.core().tapeName() == kTapes[3]);
    }
    // Each tape kept what it had when it was put away.
    for (int tape = 1; tape <= 4; ++tape) {
        CAPTURE(tape);
        AppConfig cfg;
        cfg.dataDir = dir.path;
        cfg.openProject = fs::join(dir.path, "tapes/" + kTapes[size_t(tape - 1)]);
        App app(cfg);
        AppCore* core = debugCore(app);
        REQUIRE(core);
        CHECK(core->tapeName() == kTapes[size_t(tape - 1)]);
        CHECK(core->doc().arrangement().tracks[1]->clips.size() == (tape == 1 ? 1u : 0u));
        const float shape3 = core->doc().project().sounds[3].instrument.params[Tide::kShape];
        const float shape0 = core->doc().project().sounds[0].instrument.params[Tide::kShape];
        if (tape == 1) CHECK(shape3 == doctest::Approx(0.9f));
        if (tape == 3) CHECK(shape0 == doctest::Approx(0.15f));
    }
}
