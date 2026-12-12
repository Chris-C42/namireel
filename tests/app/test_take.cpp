// SPDX-License-Identifier: GPL-3.0-or-later
// Sound straight to tape (wave 7; app/take_recorder.h): F1 with "record as" on the track's
// sound or the microphone lays a take on the focused track. Each source, replace and overdub,
// a punch, the loop, undo, and the limits.
//
// Timing as in test_record.cpp: a command sent during a frame takes effect at the first engine
// block at or after the sound heard so far, so with the transport started from frame 0 at
// `start`, tape frame P is output frame blockAfter(start) + P.
#include <cmath>
#include <string>
#include <vector>

#include "doctest.h"

#include "harness.h"
#include "core/capture.h"
#include "model/audio_take.h"
#include "model/edit.h"
#include "model/fs.h"
#include "model/tape_edit.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kTick = 30;                    // frames per tick at 100 BPM
const int64_t kBar = 4 * kPPQ;               // ticks
const int64_t kBarFrames = kBar * kTick;     // 115200: 144 screen frames

int64_t blockAfter(int64_t out) { return (out + kBlock - 1) / kBlock * kBlock; }

// The clean machine, track 2 (no effects), the TAPE room, the slider at PLAY, no click.
void setUp(Driver& d, RecordAs as) {
    d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean"));
    d.chord(Btn::Menu, Btn::R1);
    d.chord(Btn::Menu, Btn::Right);
    REQUIRE(d.core().desk().room() == RoomId::Tape);
    REQUIRE(d.doc().project().focusTrack == 1);
    d.studio().prefs.recordClick = false;
    d.studio().prefs.recordAs = as;
    d.slider(true);
    d.frame();
}

const std::vector<Region>& regionsOn(Driver& d, int track) { return d.doc().arrangement().tracks[(size_t)track]->regions; }
size_t clipsOn(Driver& d, int track) { return d.doc().arrangement().tracks[(size_t)track]->clips.size(); }

// A region's stretch of its take as interleaved floats, as the harness measures sound.
std::vector<float> soundOf(Driver& d, const Region& r) {
    std::vector<float> out((size_t)r.length * 2, 0.f);
    const TakePtr take = d.doc().takes().get(r.take);
    REQUIRE(bool(take));
    for (int64_t i = 0; i < r.length; ++i) {
        const int64_t at = r.offset + i;
        if (at < 0 || at >= take->frames()) continue;
        out[(size_t)i * 2] = float(take->pcm[(size_t)at * 2]) / 32768.f;
        out[(size_t)i * 2 + 1] = float(take->pcm[(size_t)at * 2 + 1]) / 32768.f;
    }
    return out;
}

// Presses F1 (or Start) for one frame. Returns the sound heard when the press was handled.
int64_t press(Driver& d, Btn b) {
    const int64_t heard = d.heardFrames();
    d.down(b);
    d.frame();
    d.up(b);
    d.frame();
    return heard;
}

void playKey(Driver& d, Btn key, int frames) {
    d.down(key);
    d.frames(frames);
    d.up(key);
    d.frame();
}

// Stops the tape if it runs and takes it back to the start.
void rewind(Driver& d) {
    if (d.studio().transport) press(d, Btn::Start);
    d.studio().locate(0);
    d.frames(3);
}

// A clip of one long note on a track, from `tick`.
void putNote(Driver& d, int track, int64_t tick, int64_t length, int pitch) {
    Clip c;
    c.start = tick;
    c.length = length;
    Note n;
    n.start = 0;
    n.length = (int32_t)length - 60;
    n.pitch = (uint8_t)pitch;
    c.notes.push_back(n);
    REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), track, c, d.doc())));
}

// A microphone for tests. It hears what the test hands it, counts its frames as a stream does,
// and says where its stream is in time.
class TestMic : public CaptureDevice {
public:
    bool present = true;
    int opens = 0, closes = 0;
    double framesAtZero = 0.0;
    bool timed = true;
    bool open(std::string& error) override {
        if (!present) {
            error = "no such device";
            return false;
        }
        ++opens;
        open_ = true;
        ring_.drain();
        return true;
    }
    void close() override {
        if (open_) ++closes;
        open_ = false;
    }
    bool isOpen() const override { return open_; }
    uint32_t read(float* out, uint32_t count) override { return ring_.read(out, count); }
    uint32_t dropped() const override { return ring_.dropped(); }
    std::string describe() const override { return "test microphone"; }
    CaptureTiming timing() const override {
        CaptureTiming t;
        t.known = timed;
        t.nextFrame = heard_ - int64_t(ring_.available());
        t.framesAtZero = framesAtZero;
        return t;
    }
    // The stream moves on by these samples; they reach the app only while it is open.
    void hear(const std::vector<float>& x) {
        if (open_) ring_.write(x.data(), (uint32_t)x.size());
        heard_ += int64_t(x.size());
    }
    int64_t heard() const { return heard_; }

private:
    CaptureRing ring_{1u << 17};
    bool open_ = false;
    int64_t heard_ = 0;
};

}  // namespace

TEST_CASE("take writer: at normal speed the frames are the samples; a gap is silence") {
    TakeWriter w;
    w.begin(machineAt(0), 48000);
    for (int i = 0; i < 300; ++i) w.feed(1000.0 + i, 1.0, 0.25f * float(std::sin(i * 0.1)), -0.125f);
    for (int i = 400; i < 600; ++i) w.feed(1000.0 + i, 1.0, 0.5f, 0.5f);   // frames 1300 to 1399 never came
    w.finish();
    REQUIRE(w.opened());
    CHECK(w.from() == 1000);
    REQUIRE(w.frames() == 600);
    const std::vector<int16_t>& pcm = w.pcm();
    for (int i = 0; i < 300; ++i) {
        // Dither moves a sample by a step at most.
        CHECK(std::abs(pcm[(size_t)i * 2] - int(std::lround(0.25 * std::sin(i * 0.1) * 32768.0))) <= 2);
        CHECK(std::abs(pcm[(size_t)i * 2 + 1] + 4096) <= 2);
    }
    for (int i = 300; i < 400; ++i) CHECK(std::abs(pcm[(size_t)i * 2]) <= 2);
    CHECK(std::abs(pcm[2 * 500] - 16384) <= 2);
}

TEST_CASE("take writer: at another tape speed the sound is written where the tape was") {
    // A tape running at 0.8: five source frames lay down four tape frames. A 300 Hz tone as
    // heard is 375 Hz on the tape.
    TakeWriter w;
    w.begin(machineAt(0), 48000);
    const double rate = 0.8, hz = 300.0;
    for (int i = 0; i < 20000; ++i) {
        const float x = 0.5f * float(std::sin(6.283185307179586 * hz * i / 48000.0));
        w.feed(500.25 + i * rate, rate, x, x);
    }
    w.finish();
    CHECK(w.from() == 501);
    CHECK(std::llabs(w.frames() - 16000) <= 2);
    const std::vector<int16_t>& pcm = w.pcm();
    double worst = 0.0;
    for (int64_t f = 100; f < w.frames() - 100; ++f) {
        const double src = (double(w.from() + f) - 500.25) / rate;   // the source frame that sat on this tape frame
        const double want = 0.5 * std::sin(6.283185307179586 * hz * src / 48000.0);
        worst = std::max(worst, std::fabs(double(pcm[(size_t)f * 2]) / 32768.0 - want));
    }
    CHECK(worst < 0.002);
    // The cap is kept.
    TakeWriter small;
    small.begin(machineAt(0), 1000);
    for (int i = 0; i < 5000; ++i) small.feed(double(i), 1.0, 0.1f, 0.1f);
    CHECK(small.full());
    small.finish();
    CHECK(small.frames() == 1000);
}

TEST_CASE("record the track's sound: a take where it sounded, as it sounded; no notes; one undo step") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d, RecordAs::Sound);
    const int depth = d.doc().undoDepth();

    const int64_t start = press(d, Btn::F1);
    REQUIRE(d.core().recorder().on());
    REQUIRE(d.core().takeRecorder().on());
    CHECK(d.studio().transport);
    d.frames(10);
    playKey(d, Btn::Down, 24);
    d.frames(20);
    const int64_t stop = press(d, Btn::F1);   // the tape runs on
    d.frames(3);
    CHECK_FALSE(d.core().recorder().on());
    CHECK_FALSE(d.core().takeRecorder().on());
    CHECK(d.studio().transport);

    REQUIRE(regionsOn(d, 1).size() == 1);
    const Region r = regionsOn(d, 1)[0];
    CHECK(r.start == 0);
    CHECK(r.offset == 0);
    // It ends where the tape was when the stop was asked for, to within a screen frame.
    const int64_t stopAt = blockAfter(stop) - blockAfter(start);
    CHECK(std::llabs(r.length - stopAt) <= 2 * Driver::kFrameAudio);
    CHECK(clipsOn(d, 1) == 0);   // the playing was not also taken as notes
    CHECK(regionsOn(d, 0).empty());
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK(std::string(d.doc().undoLabel()) == "record");

    // Track 2 has no effects and the mixer is at unity: what went to the output is the take.
    const std::vector<float> take = soundOf(d, r);
    const int64_t out0 = blockAfter(start);
    const int64_t on = firstAbove(take, 0, r.length, 0.01f);
    REQUIRE(on > 0);
    CHECK(firstAbove(d.audio(), out0, out0 + r.length, 0.01f) == out0 + on);
    CHECK(correlation(take, on, d.audio(), out0 + on, 12000) > 0.999);
    CHECK(rms(take, on, on + 12000) == doctest::Approx(rms(d.audio(), out0 + on, out0 + on + 12000)).epsilon(0.02));

    // Played back with nobody at the keys, it sounds where it sounded.
    rewind(d);
    const int64_t again = blockAfter(press(d, Btn::Start));
    d.frames(60);
    CHECK(firstAbove(d.audio(), again, again + r.length, 0.01f) == again + on);
    CHECK(correlation(take, on, d.audio(), again + on, 12000) > 0.999);

    // One undo takes the recording off the tape; redo puts it back.
    rewind(d);
    d.tap(Btn::F2);
    CHECK(regionsOn(d, 1).empty());
    CHECK(d.doc().undoDepth() == depth);
    d.chord(Btn::Select, Btn::F2);
    CHECK(regionsOn(d, 1).size() == 1);
}

TEST_CASE("record the track's sound over a clip: the take holds what the clip played, and the clip is cut away") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d, RecordAs::Sound);
    putNote(d, 1, 0, kBar, 60);          // bar 1
    putNote(d, 1, 2 * kBar, kBar, 64);   // bar 3: not reached
    d.frames(2);

    // What the clip sounds like before anything is recorded.
    const int64_t before = blockAfter(press(d, Btn::Start));
    d.frames(40);
    const double level = rms(d.audio(), before + 2400, before + 24000);
    REQUIRE(level > 0.005);
    rewind(d);

    // Record half a bar of it, playing nothing.
    const int64_t start = press(d, Btn::F1);
    d.frames(70);
    press(d, Btn::Start);
    d.frames(3);
    REQUIRE(regionsOn(d, 1).size() == 1);
    const Region r = regionsOn(d, 1)[0];
    CHECK(r.start == 0);
    const std::vector<float> take = soundOf(d, r);
    CHECK(correlation(take, 2400, d.audio(), blockAfter(start) + 2400, 24000) > 0.999);

    // The first clip now starts where the take ends; the one further on is untouched.
    const Arrangement& a = d.doc().arrangement();
    REQUIRE(a.tracks[1]->clips.size() == 2);
    CHECK(std::llabs(ticksToFrames(a.tracks[1]->clips[0]->start, a.bpm) - r.length) <= kTick);
    CHECK(a.tracks[1]->clips[1]->start == 2 * kBar);

    // So the bar sounds once, as loud as before, not twice.
    rewind(d);
    const int64_t again = blockAfter(press(d, Btn::Start));
    d.frames(40);
    CHECK(rms(d.audio(), again + 2400, again + 24000) == doctest::Approx(level).epsilon(0.03));

    // Undo: the clip is whole again and the audio gone.
    rewind(d);
    d.tap(Btn::F2);
    CHECK(regionsOn(d, 1).empty());
    REQUIRE(d.doc().arrangement().tracks[1]->clips.size() == 2);
    CHECK(d.doc().arrangement().tracks[1]->clips[0]->start == 0);
    CHECK(d.doc().arrangement().tracks[1]->clips[0]->length == kBar);
}

TEST_CASE("replace and overdub: a second take over the first cuts it away, or carries it") {
    // 0: replace. 1: overdub, the player's setting. 2: replace is the setting and Select + F1
    // starts this one take the other way, an overdub.
    for (int mode = 0; mode < 3; ++mode) {
        CAPTURE(mode);
        TempDir dir;
        Driver d(dir.path);
        setUp(d, RecordAs::Sound);

        // First take: a note early on.
        press(d, Btn::F1);
        d.frames(6);
        playKey(d, Btn::Down, 15);
        d.frames(60);
        press(d, Btn::Start);
        d.frames(3);
        REQUIRE(regionsOn(d, 1).size() == 1);
        const Region first = regionsOn(d, 1)[0];
        const std::vector<float> one = soundOf(d, first);
        const int64_t onOne = firstAbove(one, 0, first.length, 0.01f);
        REQUIRE(onOne > 0);
        REQUIRE(rms(one, 40000, 60000) < 0.0005);   // quiet again well before its end

        // Second take from the start, shorter, with a note where the first was quiet.
        rewind(d);
        d.studio().prefs.recordMode = mode == 1 ? RecordMode::Overdub : RecordMode::Replace;
        if (mode == 2) d.chord(Btn::Select, Btn::F1);
        else press(d, Btn::F1);
        REQUIRE(d.core().takeRecorder().on());
        CHECK(d.studio().rec.overdub == (mode != 0));   // the plus by the record light
        d.frames(54);
        playKey(d, Btn::Up, 6);
        d.frames(8);
        press(d, Btn::Start);
        d.frames(3);

        // The new take from the start; behind it, what is left of the first.
        const std::vector<Region>& rs = regionsOn(d, 1);
        REQUIRE(rs.size() == 2);
        CHECK(rs[0].start == 0);
        CHECK(rs[0].take != first.take);
        CHECK(rs[1].take == first.take);
        CHECK(rs[1].start == rs[0].length);
        CHECK(rs[1].offset == rs[0].length);
        const std::vector<float> two = soundOf(d, rs[0]);
        const int64_t onTwo = firstAbove(two, 40000, rs[0].length, 0.01f);
        CHECK(onTwo > 40000);   // the new note
        if (mode == 0) {
            // Replace: where only the first take's note was, there is silence now.
            CHECK(rms(two, onOne, onOne + 9600) < 0.0005);
        } else {
            // Overdub: the first take's note is in the new take, sample for sample (but for a
            // step of dither), and the first take itself is as it was.
            CHECK(correlation(two, onOne, one, onOne, 9600) > 0.9999);
            CHECK(rms(two, onOne, onOne + 9600) == doctest::Approx(rms(one, onOne, onOne + 9600)).epsilon(0.001));
            const TakePtr kept = d.doc().takes().get(first.take);
            REQUIRE(bool(kept));
            CHECK(kept->frames() == first.length);
        }
        // Either way one undo step brings the first take back whole.
        d.tap(Btn::F2);
        REQUIRE(regionsOn(d, 1).size() == 1);
        CHECK(regionsOn(d, 1)[0].take == first.take);
        CHECK(regionsOn(d, 1)[0].length == first.length);
    }
}

TEST_CASE("punch: recording sound in the TAPE room with a selection lays the take exactly over it") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d, RecordAs::Sound);
    // Select bar 2 on the focused track, and park the playhead half a bar before it.
    d.slider(false);
    d.studio().locate(kBarFrames);
    d.frames(3);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(d.studio().tapeSel.on);
    REQUIRE(d.studio().tapeSel.range.tickStart == kBar);
    REQUIRE(d.studio().tapeSel.range.tickEnd == 2 * kBar);
    d.studio().locate(kBarFrames / 2);
    d.frames(3);
    d.slider(true);
    d.frame();

    press(d, Btn::F1);   // the tape leads in
    REQUIRE(d.core().takeRecorder().on());
    d.down(Btn::Down);   // held from before the selection to after it
    for (int i = 0; i < 400 && d.core().takeRecorder().on(); ++i) d.frame();
    d.up(Btn::Down);
    d.frames(3);
    CHECK_FALSE(d.core().takeRecorder().on());
    CHECK(d.studio().transport);   // punched out; the tape plays on

    REQUIRE(regionsOn(d, 1).size() == 1);
    const Region r = regionsOn(d, 1)[0];
    CHECK(r.start == kBarFrames);
    CHECK(r.length == kBarFrames);
    const std::vector<float> take = soundOf(d, r);
    CHECK(rms(take, 0, 4800) > 0.005);                       // the held note, from the selection's first frame
    CHECK(rms(take, kBarFrames - 4800, kBarFrames) > 0.005); // ... to its last
}

TEST_CASE("the loop: every pass is a take; passes stack, each its own undo step, heard from the loop's first frame") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d, RecordAs::Sound);
    putNote(d, 1, 0, kPPQ, 60);   // a beat of notes at the loop's very start
    d.slider(false);
    d.frame();
    d.tap(Btn::A);   // loop on at bar 1, two bars
    REQUIRE(d.doc().arrangement().loop);
    REQUIRE(d.doc().arrangement().loopOut == 2 * kBar);
    const int64_t loopFrames = 2 * kBarFrames;
    d.slider(true);
    d.frame();
    const int depth = d.doc().undoDepth();

    const int64_t start = press(d, Btn::F1);
    const int64_t out0 = blockAfter(start);
    // Pass 1: nothing played by hand; the clip's beat is what there is.
    while (d.heardFrames() < out0 + loopFrames + 4 * Driver::kFrameAudio) d.frame();
    REQUIRE(d.core().takeRecorder().on());
    CHECK(d.core().takeRecorder().report().passes == 1);
    REQUIRE(regionsOn(d, 1).size() == 1);
    CHECK(regionsOn(d, 1)[0].start == 0);
    CHECK(regionsOn(d, 1)[0].length == loopFrames);
    CHECK(clipsOn(d, 1) == 0);   // the clip is in the take
    CHECK(d.doc().undoDepth() == depth + 1);   // the head and the whole pass are one step
    const TakeId passOne = regionsOn(d, 1)[0].take;

    // The second pass plays the first from the loop's first frame: no gap at the wrap.
    const int64_t wrap1 = out0 + loopFrames;
    CHECK(correlation(d.audio(), out0 + 480, d.audio(), wrap1 + 480, 2400) > 0.999);
    CHECK(rms(d.audio(), wrap1 + 96, wrap1 + 960) == doctest::Approx(rms(d.audio(), out0 + 96, out0 + 960)).epsilon(0.02));

    // Pass 2: a note by hand in the second bar.
    while (d.heardFrames() < wrap1 + kBarFrames + 9600) d.frame();
    playKey(d, Btn::Up, 12);
    while (d.heardFrames() < out0 + 2 * loopFrames + 4 * Driver::kFrameAudio) d.frame();
    CHECK(d.core().takeRecorder().report().passes == 2);
    REQUIRE(regionsOn(d, 1).size() == 1);
    const Region two = regionsOn(d, 1)[0];
    CHECK(two.take != passOne);
    CHECK(two.length == loopFrames);
    CHECK(d.doc().undoDepth() == depth + 2);
    // Replace is the mode, and still the second pass carries the first: passes of one recording stack.
    const std::vector<float> take2 = soundOf(d, two);
    CHECK(rms(take2, 480, 9600) > 0.005);                              // the first pass's beat
    CHECK(rms(take2, kBarFrames + 9600, kBarFrames + 24000) > 0.005);  // the second pass's note

    // Stop early in pass 3: what was played of it is laid down, the rest of the loop keeps pass 2.
    press(d, Btn::Start);
    d.frames(3);
    CHECK_FALSE(d.core().takeRecorder().on());
    const std::vector<Region>& rs = regionsOn(d, 1);
    REQUIRE(rs.size() == 2);
    CHECK(rs[0].start == 0);
    CHECK(rs[1].take == two.take);
    CHECK(rs[1].start + rs[1].length == loopFrames);
    CHECK(d.doc().undoDepth() == depth + 3);

    // Undo peels the passes off one at a time.
    d.tap(Btn::F2);
    REQUIRE(regionsOn(d, 1).size() == 1);
    CHECK(regionsOn(d, 1)[0].take == two.take);
    d.tap(Btn::F2);
    REQUIRE(regionsOn(d, 1).size() == 1);
    CHECK(regionsOn(d, 1)[0].take == passOne);
    d.tap(Btn::F2);
    CHECK(regionsOn(d, 1).empty());
    CHECK(clipsOn(d, 1) == 1);
}

TEST_CASE("record the microphone: what it heard lands on the tape where it was performed") {
    // A microphone that hears the speaker `lag` frames late: the capture frame that holds
    // output frame e is e + lag. The platform says as much through the two streams' clocks.
    const int64_t lag = 1777;
    for (int timed = 1; timed >= 0; --timed) {
        CAPTURE(timed);
        TempDir dir;
        Driver d(dir.path);
        setUp(d, RecordAs::Mic);
        // The record panel's gain is the tape's too: -6 dB in the timed round.
        const double gain = timed ? 0.5012 : 1.0;
        d.studio().prefs.micGainDb = timed ? -6.f : 0.f;
        TestMic mic;
        mic.timed = timed == 1;
        d.core().setCapture(&mic);
        AudioHealth health;
        health.outputTimed = timed == 1;
        health.outputFramesAtZero = 1000.0;
        mic.framesAtZero = 1000.0 + double(lag) - TakeRecorder::kDefaultTripFrames;
        d.core().setAudioHealth(health);
        d.core().setOutputLatency(0);

        // Something to hear: a note on track 1, a bar long. The take goes on track 2.
        putNote(d, 0, kPPQ / 2, kBar, 62);
        d.frames(2);

        // Each frame the microphone hears what the speaker has played, `lag` frames on.
        int64_t fed = 0;
        auto step = [&](int frames) {
            for (int i = 0; i < frames; ++i) {
                d.frame();
                const int64_t upTo = d.heardFrames() + lag;   // capture frames that exist now
                std::vector<float> x((size_t)(upTo - fed));
                for (int64_t c = fed; c < upTo; ++c) {
                    const int64_t e = c - lag;
                    x[(size_t)(c - fed)] = e >= 0 ? 0.5f * (d.audio()[(size_t)e * 2] + d.audio()[(size_t)e * 2 + 1]) : 0.f;
                }
                mic.hear(x);
                fed = upTo;
            }
        };
        step(3);

        const int64_t heard = d.heardFrames();
        d.down(Btn::F1);
        step(1);
        d.up(Btn::F1);
        REQUIRE(d.core().takeRecorder().on());
        CHECK(mic.opens == 1);
        step(100);
        d.down(Btn::Start);
        step(1);
        d.up(Btn::Start);
        for (int i = 0; i < 60 && d.core().takeRecorder().on(); ++i) step(1);
        REQUIRE_FALSE(d.core().takeRecorder().on());
        CHECK(mic.closes == 1);

        REQUIRE(regionsOn(d, 1).size() == 1);
        const Region r = regionsOn(d, 1)[0];
        CHECK(r.start == 0);
        CHECK(clipsOn(d, 0) == 1);   // nobody's clips are cut for a microphone take
        const std::vector<float> take = soundOf(d, r);
        const int64_t out0 = blockAfter(heard);
        const int64_t on = firstAbove(d.audio(), out0, out0 + r.length, 0.01f) - out0;
        REQUIRE(on > 0);
        if (timed) {
            // To the frame: the take at tape frame P is what the speaker played for P.
            CHECK(d.core().takeRecorder().report().micTimed);
            CHECK(d.core().takeRecorder().report().micOffset == lag);
            CHECK(firstAbove(take, 0, r.length, float(0.01 * gain)) == on);
            CHECK(correlation(take, on, d.audio(), out0 + on, 24000) > 0.995);
            CHECK(correlation(take, on, d.audio(), out0 + on + 12, 24000) < 0.99);
            CHECK(rms(take, on, on + 24000) == doctest::Approx(gain * rms(d.audio(), out0 + on, out0 + on + 24000)).epsilon(0.03));
        } else {
            // Without the streams' clocks the place is a guess from what is at hand, good to a
            // screen frame or two.
            CHECK_FALSE(d.core().takeRecorder().report().micTimed);
            CHECK(std::llabs(firstAbove(take, 0, r.length, 0.01f) - on) < 3 * Driver::kFrameAudio);
        }
        d.core().setCapture(nullptr);
    }
}

TEST_CASE("no microphone, the panel has it, or no memory: the recording does not start and says why") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d, RecordAs::Mic);

    press(d, Btn::F1);
    CHECK_FALSE(d.core().recorder().on());
    CHECK_FALSE(d.studio().transport);
    CHECK(d.studio().flash == "no microphone");

    TestMic mic;
    mic.present = false;
    d.core().setCapture(&mic);
    press(d, Btn::F1);
    CHECK_FALSE(d.core().recorder().on());
    CHECK_FALSE(d.core().takeRecorder().on());
    CHECK_FALSE(d.studio().transport);
    CHECK(d.studio().flash == "no microphone");

    // The record panel is listening: the tape does not take the microphone from it.
    mic.present = true;
    REQUIRE(d.core().listen(true));
    press(d, Btn::F1);
    CHECK_FALSE(d.core().recorder().on());
    CHECK(d.studio().flash == "the record panel has the microphone");
    d.core().listen(false);

    // And the other way round.
    press(d, Btn::F1);
    REQUIRE(d.core().takeRecorder().on());
    CHECK_FALSE(d.core().listen(true));
    CHECK(d.studio().flash == "the tape has the microphone");
    press(d, Btn::Start);
    d.frames(50);
    CHECK_FALSE(d.core().takeRecorder().on());

    // Too little memory to record anything worth having.
    d.studio().prefs.recordAs = RecordAs::Sound;
    rewind(d);
    AppCore::recordRoomMb = 90.0;
    press(d, Btn::F1);
    CHECK_FALSE(d.core().recorder().on());
    CHECK_FALSE(d.core().takeRecorder().on());
    CHECK_FALSE(d.studio().transport);
    CHECK(d.studio().flash == "not enough memory to record");
    AppCore::recordRoomMb = -1.0;
    d.core().setCapture(nullptr);
}

TEST_CASE("the take is full: a recording stops by itself at the length there is memory for") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d, RecordAs::Sound);
    // 97 MB free less the 96 kept back: 1 MB, which is 5.46 s of 16-bit stereo.
    AppCore::recordRoomMb = TakeRecorder::kKeepFreeMb + 1.0;
    press(d, Btn::F1);
    REQUIRE(d.core().takeRecorder().on());
    d.down(Btn::Down);
    for (int i = 0; i < 600 && (d.core().recorder().on() || d.core().takeRecorder().on()); ++i) d.frame();
    d.up(Btn::Down);
    d.frames(2);
    AppCore::recordRoomMb = -1.0;
    CHECK_FALSE(d.core().recorder().on());
    CHECK_FALSE(d.core().takeRecorder().on());
    REQUIRE(regionsOn(d, 1).size() == 1);
    const int64_t cap = int64_t(1048576.0 / 4.0);
    CHECK(regionsOn(d, 1)[0].length <= cap);
    CHECK(regionsOn(d, 1)[0].length > cap - 3 * Driver::kFrameAudio);
    CHECK(d.studio().transport);   // the tape plays on
}

TEST_CASE("record as: the system sheet's row, kept with the player's settings; notes stay the default") {
    TempDir dir;
    {
        Driver d(dir.path);
        CHECK(d.studio().prefs.recordAs == RecordAs::Notes);
        d.studio().prefs.recordAs = RecordAs::Mic;
        d.studio().host.prefsChanged();
        d.seconds(2.0);
    }
    Driver d(dir.path);
    CHECK(d.studio().prefs.recordAs == RecordAs::Mic);
    CHECK(std::string(recordAsName(RecordAs::Sound)) == "track sound");
}

TEST_CASE("count-in and pre-roll: the take begins at the point, whichever leads up to it") {
    for (int style = 0; style < 2; ++style) {
        CAPTURE(style);
        TempDir dir;
        Driver d(dir.path);
        setUp(d, RecordAs::Sound);
        d.studio().prefs.countIn = 1;
        d.studio().prefs.countStyle = style == 0 ? CountStyle::Click : CountStyle::PreRoll;
        d.studio().locate(2 * kBarFrames);   // the point: bar 3
        d.frames(3);
        press(d, Btn::F1);
        REQUIRE(d.core().takeRecorder().on());
        d.down(Btn::Down);   // held through the bar that leads in and the bar after it
        d.frames(2 * 144 + 20);
        d.up(Btn::Down);
        d.frame();
        press(d, Btn::Start);
        d.frames(3);
        REQUIRE(regionsOn(d, 1).size() == 1);
        const Region r = regionsOn(d, 1)[0];
        CHECK(r.start == 2 * kBarFrames);   // nothing of the lead-in is in the take
        CHECK(r.length > kBarFrames);
        CHECK(r.length < kBarFrames + 40 * Driver::kFrameAudio);
        // The key was down before the point: the take sounds from its first frame.
        const std::vector<float> take = soundOf(d, r);
        CHECK(rms(take, 0, 2400) > 0.005);
        CHECK(d.doc().undoDepth() == 2);   // the machine, and the take
    }
}

TEST_CASE("the loop with a selection: a pass records only inside the selection") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d, RecordAs::Sound);
    d.slider(false);
    d.frame();
    d.tap(Btn::A);   // loop on at bar 1, two bars
    REQUIRE(d.doc().arrangement().loop);
    REQUIRE(d.doc().arrangement().loopOut == 2 * kBar);
    d.studio().locate(kBarFrames);
    d.frames(3);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);   // bar 2 selected
    d.up(Btn::Select);
    d.frame();
    REQUIRE(d.studio().tapeSel.on);
    REQUIRE(d.studio().tapeSel.range.tickStart == kBar);
    REQUIRE(d.studio().tapeSel.range.tickEnd == 2 * kBar);
    d.studio().locate(0);
    d.frames(3);
    d.slider(true);
    d.frame();

    const int64_t start = press(d, Btn::F1);
    REQUIRE(d.core().takeRecorder().on());
    d.down(Btn::Down);   // held all the way round
    while (d.heardFrames() < blockAfter(start) + 2 * kBarFrames + 6 * Driver::kFrameAudio) d.frame();
    d.up(Btn::Down);
    CHECK(d.core().takeRecorder().report().passes == 1);
    REQUIRE(regionsOn(d, 1).size() == 1);
    CHECK(regionsOn(d, 1)[0].start == kBarFrames);
    CHECK(regionsOn(d, 1)[0].length == kBarFrames);
    press(d, Btn::Start);   // early in the second pass, before the selection: nothing more is laid down
    d.frames(3);
    CHECK_FALSE(d.core().takeRecorder().on());
    CHECK(regionsOn(d, 1).size() == 1);
}

TEST_CASE("a recorded take is saved with the tape, as one WAV in takes/, and comes back the same") {
    TempDir dir;
    std::vector<int16_t> pcm;
    Region r;
    std::string tape;
    {
        Driver d(dir.path);
        setUp(d, RecordAs::Sound);
        press(d, Btn::F1);
        d.frames(6);
        playKey(d, Btn::Down, 20);
        d.frames(20);
        press(d, Btn::Start);
        d.frames(3);
        REQUIRE(regionsOn(d, 1).size() == 1);
        r = regionsOn(d, 1)[0];
        const TakePtr take = d.doc().takes().get(r.take);
        REQUIRE(bool(take));
        pcm = take->pcm;
        tape = d.core().tapeDir();
    }   // leaving saves
    std::vector<std::string> files;
    REQUIRE(fs::listDir(fs::join(tape, "takes"), &files));
    CHECK(files.size() == 1);
    Driver again(dir.path);
    REQUIRE(regionsOn(again, 1).size() == 1);
    const Region back = regionsOn(again, 1)[0];
    CHECK(back.start == r.start);
    CHECK(back.offset == r.offset);
    CHECK(back.length == r.length);
    const TakePtr take = again.doc().takes().get(back.take);
    REQUIRE(bool(take));
    CHECK(take->pcm == pcm);
}
