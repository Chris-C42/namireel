// SPDX-License-Identifier: GPL-3.0-or-later
// Recording notes into clips (loop off and loop on), printing a clip to tape, and undo / redo.
//
// Timing: the scripted frame is input, update, then 800 frames of sound. A command sent during a
// frame takes effect at the first 64-frame engine block at or after the sound heard so far, so
// on the clean machine (no wobble) the tape position of anything done in a frame is known
// exactly: blockAfter(heard then) - blockAfter(heard when the transport started).
#include <cmath>
#include <vector>

#include "doctest.h"

#include "harness.h"
#include "model/music.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kTick = 30;                    // frames per tick at 100 BPM
const int64_t kBar = 4 * kPPQ;               // ticks
const int64_t kBarFrames = kBar * kTick;     // 115200
const int64_t kLatency = kSampleRate / 100;  // the recorder's 10 ms

int64_t blockAfter(int64_t out) { return (out + kBlock - 1) / kBlock * kBlock; }

struct Played {
    int64_t on = 0, off = 0;   // sound heard when the press and the release were handled
    int pitch = 0;
};

// Press a key, hold it `frames` frames, let go.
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

// The tick the recorder should give an action handled at `heard`, with the transport started
// at `start` and the tape running at normal speed from frame 0 (minus whole loops).
int64_t expectedTick(int64_t heard, int64_t start, int64_t loopFrames = 0) {
    int64_t pos = blockAfter(heard) - blockAfter(start);
    if (loopFrames > 0) pos %= loopFrames;
    pos -= kLatency;
    return pos < 0 ? 0 : pos / kTick;
}

// Waits until `frame` frames have passed since `start` (in sound frames, 800 per frame).
void waitUntil(Driver& d, int64_t start, int frame) {
    while (d.heardFrames() < start + int64_t(frame) * Driver::kFrameAudio) d.frame();
}

// A fresh tape on the clean machine, focused on track 2 (no effects), in the TAPE room.
void setUp(Driver& d) {
    d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean"));
    d.chord(Btn::Menu, Btn::R1);
    d.chord(Btn::Menu, Btn::Right);
    REQUIRE(d.core().desk().room() == RoomId::Tape);
    REQUIRE(d.doc().project().focusTrack == 1);
}

const Clip* clipOn(Driver& d, int track, size_t i = 0) {
    const TrackLane& lane = *d.doc().arrangement().tracks[(size_t)track];
    return i < lane.clips.size() ? lane.clips[i].get() : nullptr;
}

// Plays the tape from the start for `frames` screen frames and returns where its sound began.
int64_t playFromStart(Driver& d, int frames) {
    if (d.studio().transport) d.tap(Btn::Start);
    d.studio().locate(0);
    d.frames(2);
    const int64_t start = d.heardFrames();
    d.down(Btn::Start);
    d.frame();
    d.up(Btn::Start);
    d.frames(frames - 1);
    return blockAfter(start);
}

}  // namespace

TEST_CASE("record, loop off: two bars of notes become a clip, and play back") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.slider(true);
    d.frame();

    const int64_t start = d.heardFrames();
    d.down(Btn::F1);
    d.frame();
    d.up(Btn::F1);
    CHECK(d.core().recorder().on());
    CHECK(d.studio().transport);

    std::vector<Played> played;
    waitUntil(d, start, 54);                    // bar 1, beat 2.5
    played.push_back(playKey(d, Btn::Down, 18));
    waitUntil(d, start, 180);                   // bar 2, beat 2
    played.push_back(playKey(d, Btn::Up, 18));
    waitUntil(d, start, 234);                   // bar 2, beat 3.5
    played.push_back(playKey(d, Btn::B, 9));
    waitUntil(d, start, 270);
    d.tap(Btn::F1);                             // stop recording in bar 2; the tape runs on
    CHECK_FALSE(d.core().recorder().on());
    CHECK(d.studio().transport);

    const Clip* c = clipOn(d, 1);
    REQUIRE(c);
    CHECK(c->start == 0);
    CHECK(c->length == 2 * kBar);
    REQUIRE(c->notes.size() == 3);
    for (size_t i = 0; i < 3; ++i) {
        const int64_t on = expectedTick(played[i].on, start), off = expectedTick(played[i].off, start);
        CHECK(std::llabs(c->notes[i].start - on) <= 3);
        CHECK(std::llabs(c->notes[i].length - (off - on)) <= 3);
        CHECK(c->notes[i].pitch == played[i].pitch);
        CHECK(c->notes[i].velocity == 102);
    }
    CHECK(std::string(d.doc().undoLabel()) == "record");
    CHECK(clipOn(d, 0) == nullptr);   // only the focused track recorded

    // Play it back with nobody at the keys.
    d.slider(false);
    const int64_t at = playFromStart(d, 300);
    CHECK(rms(d.audio(), at, at + c->notes[0].start * kTick - 2400) < 1e-4);
    for (size_t i = 0; i < 3; ++i) {
        const int64_t n = at + c->notes[i].start * kTick;
        CHECK(rms(d.audio(), n + 1200, n + 3600) > 0.01);
    }
    // At the right pitch: the first note is C4.
    const int64_t n0 = at + c->notes[0].start * kTick;
    const double hz = pitchHz(d.audio(), n0 + 2400, n0 + 2400 + 6000);
    CHECK((hz == doctest::Approx(midiHz(60)).epsilon(0.01) || hz == doctest::Approx(midiHz(48)).epsilon(0.01)));
}

TEST_CASE("record: the reported output latency moves notes earlier by that much") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.app().setOutputLatency(1920);   // 40 ms, 64 ticks at 100 BPM
    d.slider(true);
    d.frame();
    const int64_t start = d.heardFrames();
    d.down(Btn::F1);
    d.frame();
    d.up(Btn::F1);
    waitUntil(d, start, 72);
    const Played p = playKey(d, Btn::Down, 12);
    waitUntil(d, start, 120);
    d.tap(Btn::F1);
    const Clip* c = clipOn(d, 1);
    REQUIRE(c);
    REQUIRE(c->notes.size() == 1);
    CHECK(std::llabs(c->notes[0].start - (expectedTick(p.on, start) - 64)) <= 3);
}

TEST_CASE("record, loop on: each pass is merged at the wrap and plays on the next") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.tap(Btn::A);   // loop on at bar 1, two bars
    REQUIRE(d.doc().arrangement().loop);
    CHECK(d.doc().arrangement().loopIn == 0);
    CHECK(d.doc().arrangement().loopOut == 2 * kBar);
    const int64_t loopFrames = 2 * kBarFrames;

    d.slider(true);
    d.frame();
    const int64_t start = d.heardFrames();
    d.down(Btn::F1);
    d.frame();
    d.up(Btn::F1);

    std::vector<Played> played;
    waitUntil(d, start, 54);
    played.push_back(playKey(d, Btn::Down, 18));
    waitUntil(d, start, 108);
    played.push_back(playKey(d, Btn::Right, 18));
    waitUntil(d, start, 280);
    CHECK(clipOn(d, 1) == nullptr);             // nothing merged before the wrap
    waitUntil(d, start, 292);                   // the wrap is at frame 288
    const Clip* c = clipOn(d, 1);
    REQUIRE(c);
    CHECK(c->start == 0);
    CHECK(c->length == kBar);                   // like tape: only the bar that was played
    CHECK(c->notes.size() == 2);
    CHECK(d.core().recorder().on());

    // Pass 2: the first pass plays back by itself; one more note is added later.
    waitUntil(d, start, 288 + 160);
    const int64_t pass2 = blockAfter(start) + loopFrames;
    for (size_t i = 0; i < 2; ++i) {
        const int64_t n = pass2 + expectedTick(played[i].on, start) * kTick;
        CHECK(rms(d.audio(), n + 1200, n + 3600) > 0.01);
    }
    waitUntil(d, start, 288 + 180);
    played.push_back(playKey(d, Btn::X, 18));
    waitUntil(d, start, 576 + 4);
    c = clipOn(d, 1);
    REQUIRE(c);
    REQUIRE(c->notes.size() == 3);
    CHECK(c->length == 2 * kBar);               // the second bar joined the take's clip
    CHECK(clipOn(d, 1, 1) == nullptr);

    // Pass 3: all three play back.
    waitUntil(d, start, 576 + 240);
    d.tap(Btn::F1);
    CHECK_FALSE(d.core().recorder().on());
    c = clipOn(d, 1);
    REQUIRE(c);
    REQUIRE(c->notes.size() == 3);
    const int64_t pass3 = blockAfter(start) + 2 * loopFrames;
    for (size_t i = 0; i < 3; ++i) {
        const int64_t want = expectedTick(played[i].on, start, loopFrames);
        bool found = false;
        for (const Note& n : c->notes) found = found || (std::llabs(n.start - want) <= 3 && n.pitch == played[i].pitch);
        CHECK(found);
        const int64_t n = pass3 + want * kTick;
        CHECK(rms(d.audio(), n + 1200, n + 3600) > 0.01);
    }

    // Each pass was its own step.
    CHECK(std::string(d.doc().undoLabel()) == "record");
    d.tap(Btn::F2);
    c = clipOn(d, 1);
    REQUIRE(c);
    CHECK(c->notes.size() == 2);
    d.tap(Btn::F2);
    CHECK(clipOn(d, 1) == nullptr);
    CHECK(std::string(d.doc().undoLabel()) == "loop on");
}

TEST_CASE("record over clips, loop on over them all: only the clip under the bars played is replaced") {
    // The tape from the report: eight two-bar clips on the track, the loop over all of them, and notes
    // played in bars 5 and 6.
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    ArrangementPtr a = d.doc().project().arrangement;
    for (int i = 0; i < 8; ++i) {
        Clip clip;
        clip.start = 2 * i * kBar;
        clip.length = 2 * kBar;
        Note n;
        n.start = 0;
        n.length = 240;
        n.pitch = (uint8_t)(48 + i);
        clip.notes.push_back(n);
        n.start = (int32_t)kBar;
        clip.notes.push_back(n);
        a = insertClip(*a, 1, clip, d.doc());
    }
    a = setLoop(*a, true, 0, 16 * kBar);
    REQUIRE(d.doc().commit("setup", a));
    const ArrangementPtr before = d.doc().project().arrangement;
    const TrackLane& old = *before->tracks[1];
    REQUIRE(old.clips.size() == 8);

    d.slider(true);
    d.frame();
    const int64_t start = d.heardFrames();
    d.down(Btn::F1);
    d.frame();
    d.up(Btn::F1);
    REQUIRE(d.core().recorder().on());
    waitUntil(d, start, 4 * 144 + 40);          // bar 5
    playKey(d, Btn::Down, 12);
    waitUntil(d, start, 5 * 144 + 70);          // bar 6
    playKey(d, Btn::Up, 12);
    waitUntil(d, start, 6 * 144 + 30);          // bar 7: stop; the pass is laid down
    d.tap(Btn::F1);
    REQUIRE_FALSE(d.core().recorder().on());
    d.tap(Btn::Start);

    const TrackLane& now = *d.doc().arrangement().tracks[1];
    REQUIRE(now.clips.size() == 8);
    for (size_t i = 0; i < 8; ++i) {
        CAPTURE(i);
        if (i != 2) CHECK(now.clips[i].get() == old.clips[i].get());   // untouched: the very same clips
    }
    CHECK(now.clips[2]->start == 4 * kBar);
    CHECK(now.clips[2]->length == 2 * kBar);
    REQUIRE(now.clips[2]->notes.size() == 2);
    CHECK(now.clips[2]->notes[0].start > 0);      // the old clip's notes are gone
    CHECK(now.clips[2]->notes[1].start > (int32_t)kBar);

    // One undo brings the tape back exactly.
    d.tap(Btn::F2);
    CHECK(d.doc().project().arrangement.get() == before.get());
}

TEST_CASE("print: the clip becomes a region that sounds the same; undo and redo") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);

    // A clip, written straight into the document.
    Clip clip;
    clip.start = 0;
    clip.length = 2 * kBar;
    const int pitches[4] = {60, 64, 67, 72};
    for (int i = 0; i < 4; ++i) {
        Note n;
        n.start = i * 1680 + 240;
        n.length = 600;
        n.pitch = (uint8_t)pitches[i];
        n.velocity = 100;
        clip.notes.push_back(n);
    }
    REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), 1, clip, d.doc())));
    d.frame();

    const int64_t a0 = playFromStart(d, 300);
    const std::vector<float> before = d.audio();
    d.tap(Btn::Start);
    d.studio().locate(0);
    d.frames(3);

    d.hold(Btn::X);   // print the clip under the playhead
    const TrackLane& lane = *d.doc().arrangement().tracks[1];
    CHECK(lane.clips.empty());
    REQUIRE(lane.regions.size() == 1);
    CHECK(lane.regions[0].start == 0);
    CHECK(lane.regions[0].length == 2 * kBarFrames);
    const TakeId take = lane.regions[0].take;
    CHECK(d.doc().takes().contains(take));
    CHECK(std::string(d.doc().undoLabel()) == "print");

    const int64_t b0 = playFromStart(d, 300);
    const int64_t span = 2 * kBarFrames - 4800;
    const double ra = rms(before, a0, a0 + span), rb = rms(d.audio(), b0, b0 + span);
    CHECK(ra > 0.01);
    CHECK(rb == doctest::Approx(ra).epsilon(0.1));
    CHECK(correlation(before, a0, d.audio(), b0, span) > 0.95);

    d.tap(Btn::Start);
    d.tap(Btn::F2);
    {
        const TrackLane& l = *d.doc().arrangement().tracks[1];
        CHECK(l.regions.empty());
        REQUIRE(l.clips.size() == 1);
        CHECK(l.clips[0]->notes.size() == 4);
    }
    d.chord(Btn::Select, Btn::F2);
    {
        const TrackLane& l = *d.doc().arrangement().tracks[1];
        CHECK(l.clips.empty());
        REQUIRE(l.regions.size() == 1);
        CHECK(l.regions[0].take == take);
    }
}

// ---- recording aids: count-in, click while recording, record quantize ----

namespace {

// A note at the very start of the tape on track 3 (no effects), to hear where the tape starts.
void addDownbeatNote(Driver& d) {
    Clip clip;
    clip.start = 0;
    clip.length = kBar;
    Note n;
    n.start = 0;
    n.length = 480;
    n.pitch = 72;
    n.velocity = 110;
    clip.notes.push_back(n);
    REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), 2, clip, d.doc())));
    d.frame();
}

const int64_t kBeatFrames = kBarFrames / 4;   // 28800

}  // namespace

TEST_CASE("count-in: a bar of clicks with the tape still, then recording starts on the downbeat") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    addDownbeatNote(d);
    d.studio().prefs.countIn = true;
    d.studio().prefs.recordClick = false;   // only the count is to click
    d.slider(true);
    d.frame();

    const int64_t start = d.heardFrames();
    d.down(Btn::F1);
    d.frame();
    d.up(Btn::F1);
    const int64_t count = blockAfter(start);          // where the count began
    const int64_t downbeat = count + kBarFrames;      // where the tape starts
    CHECK(d.core().recorder().on());
    CHECK(d.core().recorder().counting());
    CHECK(d.studio().transport);

    // A note played during the count is heard.
    waitUntil(d, start, 40);
    CHECK(d.studio().live.counting);
    CHECK(d.studio().rec.counting);
    CHECK_FALSE(d.studio().live.playing);
    CHECK(d.studio().live.tapeFrame == 0);
    const Played early = playKey(d, Btn::Down, 6);
    CHECK(rms(d.audio(), early.on + 1600, early.on + 4800) > 0.01);

    // Right up to the downbeat the tape stands still; then it runs.
    waitUntil(d, start, 143);
    CHECK(d.studio().live.counting);
    CHECK(d.studio().live.tapeFrame == 0);
    waitUntil(d, start, 152);
    CHECK(d.studio().live.playing);
    CHECK_FALSE(d.studio().live.counting);
    CHECK_FALSE(d.core().recorder().counting());
    CHECK(d.core().recorder().on());
    // The live view is from before this frame's sound was made.
    const int64_t expected = d.heardFrames() - Driver::kFrameAudio - downbeat;
    CHECK(std::llabs(d.studio().live.tapeFrame - expected) <= kBlock);

    // Four clicks a beat apart, and none on the downbeat (the click level is at zero).
    for (int k = 0; k < 4; ++k) {
        CAPTURE(k);
        CHECK(peakAbs(d.audio(), count + k * kBeatFrames, count + k * kBeatFrames + 240) > 0.1);
    }
    CHECK(peakAbs(d.audio(), count + kBeatFrames - 2400, count + kBeatFrames - 64) < 1e-4);
    // The note at the start of the tape begins on the downbeat, to within a block.
    const int64_t onset = firstAbove(d.audio(), downbeat - 4000, downbeat + 4000, 0.02f);
    CHECK(onset >= downbeat);
    CHECK(onset < downbeat + 1200);

    // A note played after the downbeat is recorded; the one from the count is not.
    waitUntil(d, start, 170);
    const Played late = playKey(d, Btn::Up, 10);
    waitUntil(d, start, 200);
    d.tap(Btn::F1);
    CHECK_FALSE(d.core().recorder().on());
    const Clip* c = clipOn(d, 1);
    REQUIRE(c);
    REQUIRE(c->notes.size() == 1);
    CHECK(c->notes[0].pitch == late.pitch);
    CHECK(std::llabs(c->notes[0].start - expectedTick(late.on, downbeat)) <= 3);
    d.tap(Btn::Start);
}

TEST_CASE("count-in: F1 or Start during it calls it off, and a running tape punches in at once") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.studio().prefs.countIn = true;
    const int depth = d.doc().undoDepth();

    d.tap(Btn::F1);
    d.frames(20);
    REQUIRE(d.core().recorder().counting());
    d.tap(Btn::F1);   // off again
    CHECK_FALSE(d.core().recorder().on());
    CHECK_FALSE(d.studio().transport);
    d.seconds(3.0);   // well past where the bar would have ended
    CHECK_FALSE(d.studio().live.playing);
    CHECK_FALSE(d.studio().live.counting);
    CHECK(d.studio().live.tapeFrame == 0);

    d.tap(Btn::F1);
    d.frames(20);
    REQUIRE(d.core().recorder().counting());
    d.tap(Btn::Start);
    CHECK_FALSE(d.core().recorder().on());
    CHECK_FALSE(d.studio().transport);
    d.seconds(3.0);
    CHECK_FALSE(d.studio().live.playing);
    CHECK(d.doc().undoDepth() == depth);

    // Already playing: no count, recording at once.
    d.tap(Btn::Start);
    d.frames(30);
    REQUIRE(d.studio().live.playing);
    const int64_t at = d.studio().live.tapeFrame;
    d.tap(Btn::F1);
    CHECK(d.core().recorder().on());
    CHECK_FALSE(d.core().recorder().counting());
    CHECK(d.studio().live.playing);
    CHECK(d.studio().live.tapeFrame > at);
    d.tap(Btn::F1);
    d.tap(Btn::Start);
}

TEST_CASE("click while recording: heard with the click level at zero, and only while recording") {
    for (int pref = 0; pref < 2; ++pref) {
        CAPTURE(pref);
        TempDir dir;
        Driver d(dir.path);
        setUp(d);
        d.studio().prefs.recordClick = pref == 1;
        REQUIRE(d.doc().project().metronome == 0.f);
        d.frame();

        const int64_t start = d.heardFrames();
        d.down(Btn::F1);
        d.frame();
        d.up(Btn::F1);
        const int64_t t0 = blockAfter(start);
        waitUntil(d, start, 150);   // four beats and a bit
        if (pref == 1) {
            for (int k = 0; k < 4; ++k) {
                CAPTURE(k);
                CHECK(peakAbs(d.audio(), t0 + k * kBeatFrames, t0 + k * kBeatFrames + 240) > 0.1);
            }
        } else {
            CHECK(peakAbs(d.audio(), start, d.heardFrames()) < 1e-4);
        }
        // Recording off, the tape still running: the click goes with it.
        d.tap(Btn::F1);
        REQUIRE_FALSE(d.core().recorder().on());
        REQUIRE(d.studio().transport);
        const int64_t t1 = d.heardFrames() + 2 * Driver::kFrameAudio;
        d.frames(120);
        CHECK(peakAbs(d.audio(), t1 + 1440, d.heardFrames()) < 1e-4);
        d.tap(Btn::Start);
    }

    // With a click level set, that level is used: recording does not turn it up.
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.doc().setMetronome(0.2f);
    d.frame();
    CHECK(d.core().recorder().clickLevel(d.studio()) == doctest::Approx(0.2f));
    const int64_t start = d.heardFrames();
    d.tap(Btn::F1);
    CHECK(d.core().recorder().clickLevel(d.studio()) == doctest::Approx(0.2f));
    waitUntil(d, start, 40);
    const double loud = peakAbs(d.audio(), blockAfter(start), blockAfter(start) + 240);
    CHECK(loud > 0.05);
    CHECK(loud < 0.12);   // 0.2 of the click's half-scale peak
    d.tap(Btn::F1);
    d.tap(Btn::Start);
}

TEST_CASE("record quantize: note starts snap to the grid as a pass is merged; lengths are kept") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    d.studio().prefs.recordQuantize = kQuantizeSixteenth;   // 240 ticks
    d.studio().prefs.recordClick = false;
    d.slider(true);
    d.frame();

    const int64_t start = d.heardFrames();
    d.down(Btn::F1);
    d.frame();
    d.up(Btn::F1);
    std::vector<Played> played;
    waitUntil(d, start, 46);    // tick 1210 as heard: nearest sixteenth 1200
    played.push_back(playKey(d, Btn::Down, 17));
    waitUntil(d, start, 97);    // tick 2570: nearest 2640
    played.push_back(playKey(d, Btn::Up, 5));
    waitUntil(d, start, 181);   // tick 4810: nearest 4800
    played.push_back(playKey(d, Btn::B, 30));
    waitUntil(d, start, 250);
    d.tap(Btn::F1);
    d.tap(Btn::Start);

    const Clip* c = clipOn(d, 1);
    REQUIRE(c);
    REQUIRE(c->notes.size() == 3);
    for (size_t i = 0; i < 3; ++i) {
        CAPTURE(i);
        const int64_t on = expectedTick(played[i].on, start), off = expectedTick(played[i].off, start);
        const int64_t snapped = (on + 120) / 240 * 240;
        CHECK(c->notes[i].start % 240 == 0);
        CHECK(c->notes[i].start == snapped);
        CHECK(std::llabs(c->notes[i].length - (off - on)) <= 3);   // as played
        CHECK(c->notes[i].pitch == played[i].pitch);
    }
    CHECK(c->notes[0].start == 1200);
    CHECK(c->notes[1].start == 2640);
    CHECK(c->notes[2].start == 4800);

    // Eighths, in a loop: a note played just before the loop's end belongs to its first beat.
    TempDir dir2;
    Driver e(dir2.path);
    setUp(e);
    e.studio().prefs.recordQuantize = kQuantizeEighth;
    e.studio().prefs.recordClick = false;
    e.tap(Btn::A);   // loop on at bar 1, two bars
    REQUIRE(e.doc().arrangement().loop);
    e.slider(true);
    e.frame();
    const int64_t s2 = e.heardFrames();
    e.down(Btn::F1);
    e.frame();
    e.up(Btn::F1);
    waitUntil(e, s2, 60);       // tick 1584: nearest eighth 1440
    const Played mid = playKey(e, Btn::Left, 12);
    waitUntil(e, s2, 284);      // tick 7557 of 7680: nearest eighth is the loop's end
    const Played last = playKey(e, Btn::X, 2);
    waitUntil(e, s2, 296);      // past the wrap at frame 288: the pass is merged
    const Clip* lc = clipOn(e, 1);
    REQUIRE(lc);
    REQUIRE(lc->notes.size() == 2);
    CHECK(lc->notes[0].start == 0);
    CHECK(lc->notes[0].pitch == last.pitch);
    CHECK(lc->notes[1].start == 1440);
    CHECK(lc->notes[1].pitch == mid.pitch);
    CHECK(std::llabs(lc->notes[1].length - (expectedTick(mid.off, s2) - expectedTick(mid.on, s2))) <= 3);
    e.tap(Btn::F1);
    e.tap(Btn::Start);
}
