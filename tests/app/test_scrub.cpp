// SPDX-License-Identifier: GPL-3.0-or-later
// Pulling the tape with the blue stick: heard while the transport is stopped, at a speed set
// by the TAPE room's zoom; and the zoom itself.
#include <cmath>
#include <string>
#include <vector>

#include "doctest.h"

#include "app/storage.h"
#include "harness.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int64_t kBarFrames = kBar * 30;   // at 100 BPM

// The clean machine, the TAPE room, and a steady tone as a region on track 3 from bar 1 on.
void setUp(Driver& d, int bars = 40) {
    Document& doc = d.doc();
    REQUIRE(doc.commit("clean", setMachine(doc.arrangement(), "nami.clean")));
    const int64_t frames = int64_t(bars) * kBarFrames;
    std::vector<int16_t> pcm(size_t(frames) * 2);
    for (int64_t i = 0; i < frames; ++i) {
        const int16_t v = int16_t(9000.0 * std::sin(double(i) * 6.283185307179586 * 330.0 / kSampleRate));
        pcm[size_t(i) * 2] = pcm[size_t(i) * 2 + 1] = v;
    }
    Region r;
    r.take = doc.takes().add(std::move(pcm));
    r.start = 0;
    r.length = frames;
    REQUIRE(doc.commit("region", insertRegion(doc.arrangement(), 2, r, doc)));
    d.chord(Btn::Menu, Btn::Right);
    REQUIRE(d.core().desk().room() == RoomId::Tape);
    d.frames(2);
}

double tapeBars(Driver& d) { return d.studio().live.tapePos / double(kBarFrames); }

}  // namespace

TEST_CASE("scrub: the blue stick pulls the stopped tape and it is heard; centred is silence") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.frames(10);
    CHECK(peakAbs(d.audio(), 0, d.heardFrames()) < 1e-6);

    // Right: forwards, sounding, and not "playing".
    const int64_t t0 = d.heardFrames();
    d.stick(false, 0.5f, 0.f);   // a quarter of full speed: one bar a second at eight bars
    d.frames(60);
    CHECK(rms(d.audio(), t0 + 9600, d.heardFrames()) > 0.02);
    CHECK(d.studio().live.scrubbing);
    CHECK_FALSE(d.studio().live.playing);
    CHECK_FALSE(d.studio().transport);
    CHECK(tapeBars(d) == doctest::Approx(1.0).epsilon(0.04));
    // One bar a second at 100 BPM is 2.4 times the tape's speed: the tone is that much higher.
    CHECK(pitchHz(d.audio(), t0 + 24000, t0 + 24000 + 8192) == doctest::Approx(330.0 * 2.4).epsilon(0.02));

    // Centred: it coasts to a stop and falls silent, and the playhead stays where it is.
    d.stick(false, 0.f, 0.f);
    d.frames(8);
    const int64_t t1 = d.heardFrames();
    const double rest = d.studio().live.tapePos;
    d.frames(30);
    CHECK(peakAbs(d.audio(), t1, d.heardFrames()) < 1e-6);
    CHECK(d.studio().live.tapePos == rest);
    CHECK_FALSE(d.studio().live.scrubbing);

    // Left: backwards, and heard.
    const int64_t t2 = d.heardFrames();
    d.stick(false, -0.5f, 0.f);
    d.frames(30);
    CHECK(rms(d.audio(), t2 + 4800, d.heardFrames()) > 0.02);
    CHECK(d.studio().live.rate < 0.f);
    CHECK(d.studio().live.tapePos < rest - double(kBarFrames) * 0.4);
    d.stick(false, 0.f, 0.f);
    d.frames(8);

    // The D-pad's bar jumps and fine steps stay silent.
    const int64_t t3 = d.heardFrames();
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.tap(Btn::Left);
    d.down(Btn::Y);
    d.frame();
    d.tap(Btn::Right);
    d.up(Btn::Y);
    d.frames(4);
    CHECK(peakAbs(d.audio(), t3, d.heardFrames()) < 1e-6);

    // Nothing here was an edit.
    CHECK(std::string(d.doc().undoLabel()) == "region");
}

TEST_CASE("scrub: it stops at the start of the tape, and takes no notice of the loop or the click") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.tap(Btn::A);   // loop on at bar 1, two bars
    REQUIRE(d.doc().arrangement().loop);
    d.doc().setMetronome(0.8f);
    d.frame();

    // Out through the loop's end without wrapping.
    d.stick(false, 1.f, 0.f);
    d.frames(60);    // four bars
    d.stick(false, 0.f, 0.f);
    d.frames(8);
    CHECK(tapeBars(d) == doctest::Approx(4.0).epsilon(0.04));
    CHECK(d.studio().live.loopPass == 0);

    // Back past the start: it stops there.
    d.stick(false, -1.f, 0.f);
    d.frames(90);
    CHECK(d.studio().live.tapeFrame == 0);
    CHECK_FALSE(d.studio().live.playing);
    d.stick(false, 0.f, 0.f);
    d.frames(8);

    // The click never joined in: mute the tone and pull a bar of tape past the head.
    Strip st = d.doc().project().strips[2];
    st.mute = true;
    d.doc().setStrip(2, st);
    d.frames(12);
    const int64_t t0 = d.heardFrames();
    d.stick(false, 0.5f, 0.f);
    d.frames(60);
    d.stick(false, 0.f, 0.f);
    d.frames(8);
    CHECK(peakAbs(d.audio(), t0, d.heardFrames()) < 1e-6);
}

TEST_CASE("zoom: R2 white sets how many bars show, and the scrub speed follows it") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d, 120);
    PageModel* m = d.core().desk().current().model();
    REQUIRE(m);
    CHECK(d.studio().zoomBars == 8);
    CHECK(std::string(m->cell(d.studio(), 0, 1, 2).name) == "zoom");
    CHECK(m->cell(d.studio(), 0, 1, 2).steps == 7);
    CHECK(m->text(d.studio(), 0, 1, 2) == "8 bars");

    // Right stick right with R2 held: one step out per push, then repeating.
    d.down(Btn::R2);
    d.frame();
    d.stick(true, 0.8f, 0.f);
    d.frame();
    CHECK(d.studio().zoomBars == 16);
    d.stick(true, 0.f, 0.f);
    d.frame();
    d.stick(true, -0.8f, 0.f);
    d.frames(32);   // a push and two repeats: 8, 4, 2
    d.stick(true, 0.f, 0.f);
    d.frame();
    CHECK(d.studio().zoomBars == 2);
    CHECK(m->text(d.studio(), 0, 1, 2) == "2 bars");
    // It stops at the ends of its range.
    for (int i = 0; i < 4; ++i) {
        d.stick(true, -0.8f, 0.f);
        d.frame();
        d.stick(true, 0.f, 0.f);
        d.frame();
    }
    CHECK(d.studio().zoomBars == 1);
    CHECK(m->text(d.studio(), 0, 1, 2) == "1 bar");
    for (int i = 0; i < 3; ++i) {
        d.stick(true, 0.8f, 0.f);
        d.frame();
        d.stick(true, 0.f, 0.f);
        d.frame();
    }
    CHECK(d.studio().zoomBars == 8);
    d.up(Btn::R2);
    d.frame();
    CHECK(d.doc().undoDepth() == 2);   // the machine and the region: zoom is not an edit

    // Full deflection moves half of what shows each second.
    const int zooms[4] = {2, 8, 32, 64};
    for (int z : zooms) {
        CAPTURE(z);
        d.studio().zoomBars = z;
        d.studio().locate(0);
        d.frames(4);
        d.stick(false, 1.f, 0.f);
        d.frames(60);
        d.stick(false, 0.f, 0.f);
        d.frames(10);
        CHECK(tapeBars(d) == doctest::Approx(double(z) * 0.5).epsilon(0.04));
    }
    // Half deflection is a quarter of that (the stick's curve is a square).
    d.studio().zoomBars = 4;
    d.studio().locate(0);
    d.frames(4);
    d.stick(false, 0.5f, 0.f);
    d.frames(120);
    d.stick(false, 0.f, 0.f);
    d.frames(10);
    CHECK(tapeBars(d) == doctest::Approx(1.0).epsilon(0.04));

    // The room draws at every zoom, and the NOTES room scrubs by the same rule.
    for (int i = 0; i < kZoomChoices; ++i) {
        d.studio().zoomBars = kZoomBars[i];
        d.frames(2);
    }
    d.studio().zoomBars = 8;
    d.chord(Btn::Menu, Btn::Left);
    REQUIRE(d.core().desk().room() == RoomId::Notes);
    // There the position is on the R2 row, and the speed follows the room's own view: half
    // of its bars across (eight here) each second.
    d.studio().prefs.rollBars = 8;
    d.studio().locate(0);
    d.frames(4);
    d.down(Btn::R2);
    d.frame();
    const int64_t t0 = d.heardFrames();
    d.stick(false, 1.f, 0.f);
    d.frames(60);
    CHECK(d.studio().live.scrubbing);
    d.stick(false, 0.f, 0.f);
    d.frames(10);
    d.up(Btn::R2);
    d.frame();
    CHECK(tapeBars(d) == doctest::Approx(4.0).epsilon(0.04));
    CHECK(rms(d.audio(), t0, t0 + 24000) > 0.001);   // wound at 9.6 times the speed: faint, but there
}

TEST_CASE("scrub: with the tape running the stick moves the playhead through it instead") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.tap(Btn::Start);
    d.frames(30);
    REQUIRE(d.studio().live.playing);
    const double before = tapeBars(d);
    d.stick(false, 1.f, 0.f);
    d.frames(60);
    d.stick(false, 0.f, 0.f);
    d.frames(4);
    CHECK_FALSE(d.studio().live.scrubbing);
    CHECK(d.studio().live.playing);
    // Four bars of travel, and whatever of the second of playing (0.42 bars) the jumps left.
    CHECK(tapeBars(d) - before > 3.8);
    CHECK(tapeBars(d) - before < 4.8);
    // Start while the stick is held from a stopped tape: playing takes over.
    d.tap(Btn::Start);
    d.frames(4);
    d.stick(false, 0.3f, 0.f);
    d.frames(10);
    CHECK(d.studio().live.scrubbing);
    d.tap(Btn::Start);
    d.frames(4);
    CHECK(d.studio().live.playing);
    CHECK_FALSE(d.studio().live.scrubbing);
    d.stick(false, 0.f, 0.f);
    d.frame();
}

TEST_CASE("zoom and the preferences are kept in state.json") {
    PlayerState s;
    s.lastTape = "tape-007";
    s.prefs.noteLayout = NoteLayout::LeftToRight;
    s.prefs.countIn = true;
    s.prefs.recordQuantize = kQuantizeEighth;
    s.prefs.recordClick = false;
    s.zoomBars = 32;
    PlayerState back = stateFromJson(stateToJson(s));
    CHECK(back.lastTape == "tape-007");
    CHECK(samePrefs(back.prefs, s.prefs));
    CHECK(back.zoomBars == 32);

    // Every value of the recording options and of the NOTES room's view survives the file.
    s.prefs.countStyle = CountStyle::PreRoll;
    s.prefs.recordSwing = 0.62f;
    s.prefs.recordStrength = 0.4f;
    s.prefs.rollAllTwelve = true;
    for (int bars = 0; bars <= 2; ++bars) {
        for (int g = 0; g < kRecordGridChoices; ++g) {
            s.prefs.countIn = bars;
            s.prefs.recordQuantize = kRecordGrids[g];
            s.prefs.rollGrid = kGrids[g].ticks;
            s.prefs.rollBars = kRollBars[(bars + g) % kRollBarChoices];
            back = stateFromJson(stateToJson(s));
            CHECK(back.prefs.countIn == bars);
            CHECK(back.prefs.recordQuantize == kRecordGrids[g]);
            CHECK(back.prefs.rollGrid == kGrids[g].ticks);
            CHECK(back.prefs.rollBars == s.prefs.rollBars);
            CHECK(back.prefs.countStyle == CountStyle::PreRoll);
            CHECK(back.prefs.recordSwing == doctest::Approx(0.62f));
            CHECK(back.prefs.recordStrength == doctest::Approx(0.4f));
            CHECK(back.prefs.rollAllTwelve);
        }
    }
    // Numbers out of range are ignored one by one.
    const PlayerState wild = stateFromJson(
        "{ \"countIn\": 7, \"countStyle\": \"backwards\", \"recordQuantize\": 4, \"recordSwing\": 90,"
        " \"recordStrength\": -3, \"rollGrid\": 5, \"rollBars\": 3, \"rollRows\": \"some\" }");
    CHECK(samePrefs(wild.prefs, Prefs()));

    // Missing keys keep their defaults: this is what milestone 1 wrote.
    const PlayerState old = stateFromJson("{\n  \"lastTape\": \"tape-002\"\n}\n");
    CHECK(old.lastTape == "tape-002");
    CHECK(samePrefs(old.prefs, Prefs()));
    CHECK(old.prefs.recordClick);
    CHECK(old.zoomBars == 8);
    // Nonsense is ignored value by value.
    const PlayerState odd = stateFromJson(
        "{ \"lastTape\": \"x\", \"noteLayout\": \"sideways\", \"countIn\": maybe, \"recordQuantize\": 5,"
        " \"recordClick\": false, \"tapeZoom\": 7 }");
    CHECK(odd.prefs.noteLayout == NoteLayout::Clockwise);
    CHECK_FALSE(odd.prefs.countIn);
    CHECK(odd.prefs.recordQuantize == 0);
    CHECK_FALSE(odd.prefs.recordClick);
    CHECK(odd.zoomBars == 8);
}
