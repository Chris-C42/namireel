// SPDX-License-Identifier: GPL-3.0-or-later
// The recording options: a count-in of one or two bars, as clicks over a still tape or as a
// pre-roll; record quantize on every grid, with swing and strength.
//
// Timing is worked out as in test_record.cpp: a command sent during a frame takes effect at the
// first 64-frame engine block at or after the sound heard so far. Each test starts its take
// on an even frame, so that moment is itself a block edge and every figure below is exact.
#include <cmath>
#include <string>
#include <vector>

#include "doctest.h"

#include "harness.h"
#include "model/edit.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kTick = 30;                    // frames per tick at 100 BPM
const int64_t kBar = 4 * kPPQ;               // ticks
const int64_t kBarFrames = kBar * kTick;     // 115200: 144 screen frames
const int64_t kBeatFrames = kBarFrames / 4;  // 28800
const int64_t kLatency = kSampleRate / 100;  // the recorder's 10 ms: 16 ticks

int64_t blockAfter(int64_t out) { return (out + kBlock - 1) / kBlock * kBlock; }

struct Played {
    int64_t on = 0, off = 0;
    int pitch = 0;
};

Played playKey(Driver& d, Btn key, int frames) {
    Played p;
    p.pitch = d.core().desk().keys().noteFor(d.studio(), KeySurface::keyOf(key));
    p.on = d.heardFrames();
    d.down(key);
    d.frames(frames);
    p.off = d.heardFrames();
    d.up(key);
    d.frame();
    return p;
}

void waitUntil(Driver& d, int64_t start, int frame) {
    while (d.heardFrames() < start + int64_t(frame) * Driver::kFrameAudio) d.frame();
}

// The clean machine, track 2 (no effects), the TAPE room, and an even frame.
void setUp(Driver& d) {
    d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean"));
    d.chord(Btn::Menu, Btn::R1);
    d.chord(Btn::Menu, Btn::Right);
    REQUIRE(d.core().desk().room() == RoomId::Tape);
    REQUIRE(d.doc().project().focusTrack == 1);
}

void evenFrame(Driver& d) {
    if ((d.heardFrames() / Driver::kFrameAudio) % 2 != 0) d.frame();
    REQUIRE(d.heardFrames() % kBlock == 0);
}

// Presses F1 and returns the sound frame at which the engine acts on it.
int64_t pressRecord(Driver& d) {
    evenFrame(d);
    const int64_t start = d.heardFrames();
    d.down(Btn::F1);
    d.frame();
    d.up(Btn::F1);
    return start;
}

const Clip* clipOn(Driver& d, int track, size_t i = 0) {
    const TrackLane& lane = *d.doc().arrangement().tracks[(size_t)track];
    return i < lane.clips.size() ? lane.clips[i].get() : nullptr;
}

// A note on track 3 that starts exactly at a tape tick, to hear when the tape gets there.
void addMarker(Driver& d, int64_t tick) {
    Clip clip;
    clip.start = tick - tick % kBar;
    clip.length = kBar;
    Note n;
    n.start = int32_t(tick - clip.start);
    n.length = 480;
    n.pitch = 72;
    n.velocity = 110;
    clip.notes.push_back(n);
    REQUIRE(d.doc().commit("marker", insertClip(d.doc().arrangement(), 2, clip, d.doc())));
    d.frame();
}

// The tape position the engine reports in the frame just run: it was read before that
// frame's sound was made, and the tape has moved one block for every block rendered since
// it started.
int64_t tapeNow(Driver& d, int64_t from, int64_t started) {
    return from + blockAfter(d.heardFrames() - Driver::kFrameAudio) - started;
}

}  // namespace

TEST_CASE("count-in, two bars: eight clicks, the first of each bar higher, then the downbeat") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    addMarker(d, 0);
    d.studio().prefs.countIn = 2;
    d.studio().prefs.recordClick = false;
    d.slider(true);
    d.frame();

    const int64_t count = pressRecord(d);
    const int64_t downbeat = count + 2 * kBarFrames;
    CHECK(d.core().recorder().counting());
    CHECK_FALSE(d.core().recorder().prerolling());
    waitUntil(d, count, 150);                       // into the second bar, still counting
    CHECK(d.studio().live.counting);
    CHECK(d.studio().live.tapeFrame == 0);
    CHECK(d.studio().flash == "count-in 2.1");      // bar and beat
    const Played early = playKey(d, Btn::Down, 6);  // heard, not recorded
    waitUntil(d, count, 287);
    CHECK(d.studio().live.counting);
    waitUntil(d, count, 292);
    CHECK(d.studio().live.playing);
    CHECK_FALSE(d.core().recorder().counting());
    CHECK(d.studio().live.tapeFrame == tapeNow(d, 0, downbeat));

    for (int k = 0; k < 8; ++k) {
        CAPTURE(k);
        CHECK(peakAbs(d.audio(), count + k * kBeatFrames, count + k * kBeatFrames + 240) > 0.1);
    }
    CHECK(peakAbs(d.audio(), count + kBeatFrames - 2400, count + kBeatFrames - 64) < 1e-4);
    // The marker at the start of the tape sounds on the downbeat.
    const int64_t onset = firstAbove(d.audio(), downbeat - 4000, downbeat + 4000, 0.02f);
    CHECK(onset >= downbeat);
    CHECK(onset < downbeat + 1200);

    waitUntil(d, count, 310);
    const Played late = playKey(d, Btn::Up, 10);
    waitUntil(d, count, 340);
    d.tap(Btn::F1);
    const Clip* c = clipOn(d, 1);
    REQUIRE(c);
    REQUIRE(c->notes.size() == 1);
    CHECK(c->notes[0].pitch == late.pitch);
    CHECK(c->notes[0].pitch != early.pitch);
    CHECK(c->notes[0].start == (blockAfter(late.on) - downbeat - kLatency) / kTick);
    d.tap(Btn::Start);
}

TEST_CASE("pre-roll: the tape plays the bar before the point, and recording starts at the point, to the sample") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    s.prefs.countIn = 1;
    s.prefs.countStyle = CountStyle::PreRoll;
    s.prefs.recordClick = false;
    const int64_t pointTick = 2 * kBar, pointFrame = 2 * kBarFrames;   // the start of bar 3
    s.locate(pointFrame);
    d.frames(3);
    d.slider(true);
    d.frame();

    const int64_t start = pressRecord(d);
    const int64_t point = start + kBarFrames;   // the sound frame at which the tape is at the point
    CHECK(d.core().recorder().on());
    CHECK(d.core().recorder().counting());
    CHECK(d.core().recorder().prerolling());
    CHECK(s.transport);
    CHECK(s.rec.preroll);
    CHECK(s.rec.fromFrame == pointFrame);

    // The tape is running, not counting, from exactly one bar before the point.
    waitUntil(d, start, 10);
    CHECK(s.live.playing);
    CHECK_FALSE(s.live.counting);
    CHECK(s.live.tapeFrame == tapeNow(d, pointFrame - kBarFrames, start));
    CHECK(s.flash == "pre-roll");

    // Played during the pre-roll: heard, not recorded.
    waitUntil(d, start, 60);
    const Played early = playKey(d, Btn::Down, 6);
    CHECK(rms(d.audio(), early.on + 1600, early.on + 4800) > 0.01);

    // Struck as the tape reaches the point. The player hears it 10 ms late, so by the
    // recorder's reckoning it came sixteen ticks early: it was meant for the point and starts
    // there.
    waitUntil(d, start, 143);
    CHECK(d.core().recorder().prerolling());
    CHECK(s.live.tapeFrame == tapeNow(d, pointFrame - kBarFrames, start));
    CHECK(s.live.tapeFrame < pointFrame);
    d.frame();
    REQUIRE(d.heardFrames() == point);
    const Played edge = playKey(d, Btn::Up, 6);
    REQUIRE(blockAfter(edge.on) == point);
    CHECK_FALSE(d.core().recorder().prerolling());
    CHECK(d.core().recorder().on());
    CHECK(s.live.tapeFrame == tapeNow(d, pointFrame - kBarFrames, start));

    // After the point: recorded where it was played.
    waitUntil(d, start, 180);
    const Played late = playKey(d, Btn::B, 10);
    waitUntil(d, start, 230);
    d.tap(Btn::F1);
    CHECK_FALSE(d.core().recorder().on());
    const Clip* c = clipOn(d, 1);
    REQUIRE(c);
    CHECK(c->start == pointTick);   // from the bar of the point, not of the pre-roll
    CHECK(c->length == kBar);
    REQUIRE(c->notes.size() == 2);
    CHECK(c->notes[0].start == 0);
    CHECK(c->notes[0].pitch == edge.pitch);
    CHECK(c->notes[1].pitch == late.pitch);
    CHECK(c->notes[1].start == (blockAfter(late.on) - point - kLatency) / kTick);
    CHECK(std::llabs(c->notes[1].length - (blockAfter(late.off) - blockAfter(late.on)) / kTick) <= 1);
    d.tap(Btn::Start);
}

TEST_CASE("pre-roll: it clicks like a count, the point clicks as recording does, and the tape is where it says") {
    for (int click = 0; click < 2; ++click) {
        CAPTURE(click);
        TempDir dir;
        Driver d(dir.path);
        setUp(d);
        Studio& s = d.studio();
        s.prefs.countIn = 1;
        s.prefs.countStyle = CountStyle::PreRoll;
        s.prefs.recordClick = click == 1;
        s.locate(2 * kBarFrames);
        d.frames(3);
        const int64_t start = pressRecord(d);
        const int64_t point = start + kBarFrames;
        waitUntil(d, start, 200);
        // Four clicks through the bar before the point, whatever "rec click" says.
        for (int k = 0; k < 4; ++k) {
            CAPTURE(k);
            CHECK(peakAbs(d.audio(), start + k * kBeatFrames, start + k * kBeatFrames + 240) > 0.1);
        }
        CHECK(peakAbs(d.audio(), start + kBeatFrames - 2400, start + kBeatFrames - 64) < 1e-4);
        // From the point on the click is the recording's: there with "rec click", silent without.
        if (click == 1) {
            CHECK(peakAbs(d.audio(), point, point + 240) > 0.1);
            CHECK(peakAbs(d.audio(), point + kBeatFrames, point + kBeatFrames + 240) > 0.1);
        } else {
            CHECK(peakAbs(d.audio(), point - 2400, d.heardFrames()) < 1e-4);
        }
        d.tap(Btn::F1);
        d.tap(Btn::Start);
        CHECK(clipOn(d, 1) == nullptr);   // nothing was played
    }

    // A note that starts at the point is heard exactly a bar after the tape started: nothing
    // before it, and its first sound within two engine blocks of it.
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    addMarker(d, 2 * kBar);
    s.prefs.countIn = 1;
    s.prefs.countStyle = CountStyle::PreRoll;
    s.prefs.recordClick = false;
    s.locate(2 * kBarFrames);
    d.frames(3);
    const int64_t start = pressRecord(d);
    const int64_t point = start + kBarFrames;
    waitUntil(d, start, 200);
    CHECK(peakAbs(d.audio(), point - 4000, point) < 1e-4);
    const int64_t onset = firstAbove(d.audio(), point - 4000, point + 4000, 1e-3f);
    CHECK(onset >= point);
    CHECK(onset < point + 2 * kBlock);
    d.tap(Btn::F1);
    d.tap(Btn::Start);
}

TEST_CASE("pre-roll: two bars; called off it goes back to the point; with no tape before the point it counts instead") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    s.prefs.countIn = 2;
    s.prefs.countStyle = CountStyle::PreRoll;
    const int depth = d.doc().undoDepth();
    const int64_t pointFrame = 3 * kBarFrames + 4 * 240 * kTick;   // the second beat of bar 4

    // Two bars before the point, wherever in the bar the point is.
    s.locate(pointFrame);
    d.frames(3);
    int64_t start = pressRecord(d);
    waitUntil(d, start, 20);
    CHECK(d.core().recorder().prerolling());
    CHECK(s.live.playing);
    CHECK(s.live.tapeFrame == tapeNow(d, pointFrame - 2 * kBarFrames, start));
    waitUntil(d, start, 280);
    CHECK(d.core().recorder().prerolling());
    waitUntil(d, start, 292);
    CHECK_FALSE(d.core().recorder().prerolling());
    CHECK(d.core().recorder().on());
    CHECK(s.live.tapeFrame == tapeNow(d, pointFrame - 2 * kBarFrames, start));
    d.tap(Btn::F1);
    d.tap(Btn::Start);

    // F1 during the pre-roll calls it off: the tape stops and goes back to the point.
    s.locate(pointFrame);
    d.frames(3);
    start = pressRecord(d);
    waitUntil(d, start, 50);
    REQUIRE(d.core().recorder().prerolling());
    d.tap(Btn::F1);
    CHECK_FALSE(d.core().recorder().on());
    CHECK_FALSE(s.transport);
    d.frames(5);
    CHECK_FALSE(s.live.playing);
    CHECK(s.live.tapeFrame == pointFrame);
    // So does Start.
    start = pressRecord(d);
    waitUntil(d, start, 50);
    REQUIRE(d.core().recorder().prerolling());
    d.tap(Btn::Start);
    CHECK_FALSE(d.core().recorder().on());
    d.frames(5);
    CHECK_FALSE(s.live.playing);
    CHECK(s.live.tapeFrame == pointFrame);
    CHECK(d.doc().undoDepth() == depth);

    // One bar into the tape there is no room for two bars of pre-roll: clicks over a still tape.
    s.locate(kBarFrames);
    d.frames(3);
    start = pressRecord(d);
    waitUntil(d, start, 30);
    CHECK(d.core().recorder().counting());
    CHECK_FALSE(d.core().recorder().prerolling());
    CHECK(s.live.counting);
    CHECK_FALSE(s.live.playing);
    CHECK(s.live.tapeFrame == kBarFrames);
    d.tap(Btn::F1);

    // A tape already running takes neither: recording punches in at once.
    d.tap(Btn::Start);
    d.frames(30);
    REQUIRE(s.live.playing);
    d.tap(Btn::F1);
    CHECK(d.core().recorder().on());
    CHECK_FALSE(d.core().recorder().counting());
    d.tap(Btn::F1);
    d.tap(Btn::Start);
}

TEST_CASE("pre-roll into a loop: the bar before the loop plays, and the first pass is recorded from the loop's start") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    REQUIRE(d.doc().commit("loop", setLoop(d.doc().arrangement(), true, 2 * kBar, 3 * kBar)));
    s.prefs.countIn = 1;
    s.prefs.countStyle = CountStyle::PreRoll;
    s.prefs.recordClick = false;
    s.locate(0);   // outside the loop: recording starts at the loop's start
    d.frames(3);
    d.slider(true);
    d.frame();
    const int64_t start = pressRecord(d);
    const int64_t point = start + kBarFrames;
    waitUntil(d, start, 20);
    CHECK(d.core().recorder().prerolling());
    CHECK(s.live.tapeFrame == tapeNow(d, kBarFrames, start));   // bar 2: the one before the loop
    waitUntil(d, start, 80);
    playKey(d, Btn::Down, 6);                    // before the loop: not recorded
    waitUntil(d, start, 190);
    const Played in = playKey(d, Btn::Up, 10);   // in the first pass
    waitUntil(d, start, 144 + 150);              // past the wrap, a bar after the point
    const Clip* c = clipOn(d, 1);
    REQUIRE(c);
    CHECK(c->start == 2 * kBar);
    CHECK(c->length == kBar);
    REQUIRE(c->notes.size() == 1);
    CHECK(c->notes[0].pitch == in.pitch);
    CHECK(c->notes[0].start == (blockAfter(in.on) - point - kLatency) / kTick);
    d.tap(Btn::F1);
    d.tap(Btn::Start);
}

TEST_CASE("record quantize: every grid, swing, and strength, as each pass is merged") {
    struct Case {
        int grid;
        float swing, strength;
    };
    const Case cases[8] = {
        {kQuantizeThirtySecond, 0.f, 1.f},     {kQuantizeSixteenth, 0.f, 1.f},
        {kQuantizeSixteenthTriplet, 0.f, 1.f}, {kQuantizeEighth, 0.f, 1.f},
        {kQuantizeEighthTriplet, 0.f, 1.f},    {kQuantizeSixteenth, 0.5f, 1.f},
        {kQuantizeEighth, 1.f / 3.f, 1.f},     {kQuantizeSixteenth, 0.25f, 0.5f},
    };
    for (const Case& k : cases) {
        CAPTURE(k.grid);
        CAPTURE(k.swing);
        CAPTURE(k.strength);
        TempDir dir;
        Driver d(dir.path);
        setUp(d);
        Prefs& p = d.studio().prefs;
        p.recordQuantize = k.grid;
        p.recordSwing = k.swing;
        p.recordStrength = k.strength;
        p.recordClick = false;
        d.slider(true);
        d.frame();
        const int64_t start = pressRecord(d);
        // Four notes at odd moments, each a different key.
        const Btn keys[4] = {Btn::Down, Btn::Left, Btn::Up, Btn::B};
        const int at[4] = {19, 46, 97, 181};
        const int held[4] = {7, 17, 5, 30};
        std::vector<Played> played;
        for (int i = 0; i < 4; ++i) {
            waitUntil(d, start, at[i]);
            played.push_back(playKey(d, keys[i], held[i]));
        }
        waitUntil(d, start, 250);
        d.tap(Btn::F1);
        d.tap(Btn::Start);

        QuantizeSpec q;
        q.grid = k.grid;
        q.swing = k.swing;
        q.strength = k.strength;
        const Clip* c = clipOn(d, 1);
        REQUIRE(c);
        REQUIRE(c->start == 0);
        REQUIRE(c->notes.size() == 4);
        bool anyMoved = false;
        for (const Played& n : played) {
            const int64_t raw = (blockAfter(n.on) - start - kLatency) / kTick;
            const int64_t want = quantizedTick(raw, q, kBar);
            anyMoved = anyMoved || want != raw;
            bool found = false;
            for (const Note& got : c->notes) {
                if (got.pitch != n.pitch) continue;
                found = true;
                CHECK(got.start == want);
                CHECK(std::llabs(got.length - (blockAfter(n.off) - blockAfter(n.on)) / kTick) <= 1);   // as played
            }
            CHECK(found);
        }
        CHECK(anyMoved);
        if (k.strength == 1.f && k.swing == 0.f)
            for (const Note& got : c->notes) CHECK(got.start % k.grid == 0);
    }
}
