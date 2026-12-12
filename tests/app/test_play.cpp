// SPDX-License-Identifier: GPL-3.0-or-later
// The PLAY surface and the transport, through a real App.
#include <cmath>
#include <cstring>

#include "doctest.h"

#include "engines/tide.h"
#include "harness.h"

using namespace nr;
using namespace nrtest;

namespace {

// Focus track 2 (no effects, so silence is plain) and make its tone easy to measure: no sub
// oscillator and no detune, so the waveform repeats exactly once per period.
void cleanTrack2(Driver& d) {
    d.chord(Btn::Menu, Btn::R1);
    REQUIRE(d.doc().project().focusTrack == 1);
    d.doc().setParam(1, 0, Tide::kSub, 0.f);
    d.doc().setParam(1, 0, Tide::kDetune, 0.f);
}

// Holds a key for a second and returns the pitch of the middle of the note.
double playAndMeasure(Driver& d, Btn key) {
    const int64_t t0 = d.heardFrames();
    d.down(key);
    d.frames(60);
    d.up(key);
    d.frames(40);
    return pitchHz(d.audio(), t0 + 12000, t0 + 12000 + 16384);
}

}  // namespace

TEST_CASE("play: a key sounds within 100 ms and silence returns after it is let go") {
    TempDir dir;
    Driver d(dir.path);
    cleanTrack2(d);
    d.slider(true);
    d.frames(10);
    const int64_t t0 = d.heardFrames();
    CHECK(peakAbs(d.audio(), 0, t0) < 1e-6);

    d.down(Btn::Down);
    d.frames(30);
    const int64_t onset = firstAbove(d.audio(), t0, d.heardFrames(), 0.01f);
    REQUIRE(onset >= 0);
    CHECK(onset - t0 < kSampleRate / 10);
    CHECK(rms(d.audio(), t0 + 4800, d.heardFrames()) > 0.02);

    d.up(Btn::Down);
    d.frames(90);
    const int64_t end = d.heardFrames();
    CHECK(peakAbs(d.audio(), end - 4800, end) < 1e-4);
}

TEST_CASE("play: the keys are the scale's degrees and the shoulders shift the octave") {
    TempDir dir;
    Driver d(dir.path);
    cleanTrack2(d);
    d.slider(true);
    d.frames(5);

    CHECK(playAndMeasure(d, Btn::Down) == doctest::Approx(midiHz(60)).epsilon(0.01));    // degree 1: C4
    CHECK(playAndMeasure(d, Btn::Up) == doctest::Approx(midiHz(64)).epsilon(0.01));      // degree 3: E4
    CHECK(playAndMeasure(d, Btn::B) == doctest::Approx(midiHz(67)).epsilon(0.01));       // degree 5: G4
    CHECK(playAndMeasure(d, Btn::A) == doctest::Approx(midiHz(72)).epsilon(0.01));       // degree 8: C5

    d.tap(Btn::R1);
    CHECK(d.doc().project().sounds[1].octave == 1);
    CHECK(playAndMeasure(d, Btn::Down) == doctest::Approx(midiHz(72)).epsilon(0.01));
    d.tap(Btn::L1);
    d.tap(Btn::L1);
    CHECK(d.doc().project().sounds[1].octave == -1);
    CHECK(playAndMeasure(d, Btn::Down) == doctest::Approx(midiHz(48)).epsilon(0.01));
}

TEST_CASE("play: sustain holds notes until L2 is let go") {
    TempDir dir;
    Driver d(dir.path);
    cleanTrack2(d);
    d.slider(true);
    d.down(Btn::L2);
    d.frame();
    d.tap(Btn::Right);
    d.frames(60);
    const int64_t t = d.heardFrames();
    CHECK(rms(d.audio(), t - 4800, t) > 0.01);   // still sounding, though the key is up
    CHECK(d.core().desk().keys().sounding() == 1);
    d.up(Btn::L2);
    d.frames(90);
    const int64_t end = d.heardFrames();
    CHECK(peakAbs(d.audio(), end - 4800, end) < 1e-4);
}

TEST_CASE("play: L2 in EDIT borrows PLAY, without sustain") {
    TempDir dir;
    Driver d(dir.path);
    cleanTrack2(d);
    d.frames(5);
    const int64_t t0 = d.heardFrames();
    d.tap(Btn::Down);   // EDIT: no note
    d.frames(20);
    CHECK(peakAbs(d.audio(), t0, d.heardFrames()) < 1e-6);

    d.down(Btn::L2);
    d.frame();
    CHECK(d.studio().play);
    const int64_t t1 = d.heardFrames();
    d.down(Btn::Down);
    d.frames(30);
    CHECK(rms(d.audio(), t1 + 2400, d.heardFrames()) > 0.02);
    d.up(Btn::Down);
    d.frames(90);
    const int64_t end = d.heardFrames();
    CHECK(peakAbs(d.audio(), end - 4800, end) < 1e-4);   // let go: no sustain while borrowing
    d.up(Btn::L2);
    d.frame();
    CHECK_FALSE(d.studio().play);
}

TEST_CASE("play: notes are released when the mode changes") {
    TempDir dir;
    Driver d(dir.path);
    cleanTrack2(d);
    d.slider(true);
    d.frame();
    d.down(Btn::Left);
    d.frames(20);
    CHECK(d.core().desk().keys().sounding() == 1);
    d.slider(false);   // to EDIT with the key still down
    d.frames(90);
    CHECK(d.core().desk().keys().sounding() == 0);
    const int64_t end = d.heardFrames();
    CHECK(peakAbs(d.audio(), end - 4800, end) < 1e-4);
    d.up(Btn::Left);
    d.frame();
}

TEST_CASE("transport: Start plays and stops the tape") {
    TempDir dir;
    Driver d(dir.path);
    d.frames(3);
    CHECK_FALSE(d.studio().live.playing);
    d.tap(Btn::Start);
    d.frames(30);
    CHECK(d.studio().live.playing);
    const int64_t at = d.studio().live.tapeFrame;
    CHECK(at > kSampleRate / 2);
    d.tap(Btn::Start);
    d.frames(3);
    CHECK_FALSE(d.studio().live.playing);
    const int64_t stopped = d.studio().live.tapeFrame;
    d.frames(10);
    CHECK(d.studio().live.tapeFrame == stopped);
}

TEST_CASE("determinism: the same input twice gives the same sound, byte for byte") {
    std::vector<float> runs[2];
    for (int r = 0; r < 2; ++r) {
        TempDir dir;
        Driver d(dir.path);
        d.tap(Btn::Start);
        d.slider(true);
        d.frames(10);
        d.down(Btn::Down);
        d.stick(false, 0.6f, 0.4f);
        d.frames(20);
        d.down(Btn::X);
        d.up(Btn::Down);
        d.stick(true, -0.5f, 0.8f);
        d.frames(25);
        d.up(Btn::X);
        d.stick(false, 0.f, 0.f);
        d.stick(true, 0.f, 0.f);
        d.frames(10);
        d.tap(Btn::R1);
        d.tap(Btn::A, 12);
        d.frames(60);
        runs[r] = d.audio();
    }
    REQUIRE(runs[0].size() == runs[1].size());
    CHECK(std::memcmp(runs[0].data(), runs[1].data(), runs[0].size() * sizeof(float)) == 0);
    CHECK(rms(runs[0], 0, int64_t(runs[0].size() / 2)) > 0.005);
}
