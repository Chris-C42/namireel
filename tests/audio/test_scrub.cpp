// SPDX-License-Identifier: GPL-3.0-or-later
// The scrub transport (the stopped tape pulled across the head by hand) and the count-in.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "fakes.h"

using namespace nr;
using namespace nrtest;

namespace {

std::vector<EngineEvent> drain(AudioEngine& e) {
    std::vector<EngineEvent> out;
    EngineEvent ev;
    while (e.pollEvent(ev)) out.push_back(ev);
    return out;
}

int count(const std::vector<EngineEvent>& events, EngineEventType type) {
    int n = 0;
    for (const EngineEvent& e : events)
        if (e.type == type) ++n;
    return n;
}

LiveView liveOf(AudioEngine& e) {
    LiveView v;
    e.readLive(v);
    return v;
}

// One track holding a long 440 Hz tone as a region from the start of the tape.
struct ToneTape {
    Project p = emptyProject();
    TakeStore takes;
    explicit ToneTape(int64_t frames = 10 * kSampleRate) {
        const TakeId tone = sineTake(takes, 440.0, frames, 0.4f);
        addRegion(p, 0, tone, 0, frames);
    }
};

std::vector<int> pitchesOf(const FakeSine& s, Logged::Kind kind) {
    std::vector<int> out;
    for (int i = 0; i < s.log.count; ++i)
        if (s.log.e[i].kind == kind) out.push_back(s.log.e[i].note);
    return out;
}

}  // namespace

TEST_CASE("scrub: the stopped tape sounds at the speed and in the direction it is pulled") {
    ToneTape tape;
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(tape.p, tape.takes));
    e.locate(2 * kSampleRate);

    // Nothing moves and nothing sounds until it is pulled.
    std::vector<float> out = runEngine(e, 4800);
    CHECK(peakOf(out, 0, 4800) == 0.f);
    CHECK(liveOf(e).tapeFrame == 2 * kSampleRate);

    // Forwards at normal speed: the tone at its own pitch, the tape moving, and still "stopped".
    e.scrub(1.f);
    out = runEngine(e, 24000);
    CHECK(measureHz(out, 0, 12000, 24000) == doctest::Approx(440.0).epsilon(0.005));
    CHECK(peakOf(out, 12000, 24000) == doctest::Approx(0.4f).epsilon(0.02));
    LiveView live = liveOf(e);
    CHECK_FALSE(live.playing);
    CHECK(live.scrubbing);
    CHECK(live.rate == doctest::Approx(1.f));
    CHECK(live.tapePos > 2.0 * kSampleRate + 22000.0);
    CHECK(live.tapePos <= 2.0 * kSampleRate + 24000.0);

    // Twice as fast: an octave up. Half speed: an octave down.
    e.scrub(2.f);
    out = runEngine(e, 24000);
    CHECK(measureHz(out, 0, 12000, 24000) == doctest::Approx(880.0).epsilon(0.005));
    e.scrub(0.5f);
    out = runEngine(e, 24000);
    CHECK(measureHz(out, 0, 12000, 24000) == doctest::Approx(220.0).epsilon(0.005));

    // Backwards: the tape runs the other way and is heard.
    const double before = liveOf(e).tapePos;
    e.scrub(-1.f);
    out = runEngine(e, 24000);
    CHECK(measureHz(out, 0, 12000, 24000) == doctest::Approx(440.0).epsilon(0.005));
    live = liveOf(e);
    CHECK(live.rate == doctest::Approx(-1.f));
    CHECK(live.tapePos < before - 20000.0);

    // Let go: it coasts to a stop within a tenth of a second, then silence, and it stays put.
    e.scrub(0.f);
    runEngine(e, 4800);
    const double rest = liveOf(e).tapePos;
    out = runEngine(e, 9600);
    CHECK(peakOf(out, 0, 9600) == 0.f);
    live = liveOf(e);
    CHECK(live.tapePos == rest);
    CHECK_FALSE(live.scrubbing);
    CHECK(live.rate == 0.f);

    // None of it was "playing": no events at all.
    CHECK(drain(e).empty());
}

TEST_CASE("scrub: slow is quiet, fast winding fades, and the level follows the rule") {
    CHECK(scrubLevel(0.0) == 0.f);
    CHECK(scrubLevel(0.125) == doctest::Approx(0.5f));
    CHECK(scrubLevel(-0.125) == doctest::Approx(0.5f));
    CHECK(scrubLevel(0.25) == doctest::Approx(1.f));
    CHECK(scrubLevel(1.0) == 1.f);
    CHECK(scrubLevel(4.0) == 1.f);
    CHECK(scrubLevel(8.0) == doctest::Approx(0.25f));
    CHECK(scrubLevel(-64.0) == doctest::Approx(1.f / 256.f));

    ToneTape tape(60 * kSampleRate);
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(tape.p, tape.takes));
    e.locate(kSampleRate);
    e.scrub(0.125f);
    std::vector<float> out = runEngine(e, 24000);
    CHECK(peakOf(out, 12000, 24000) == doctest::Approx(0.2f).epsilon(0.05));
    e.scrub(16.f);
    out = runEngine(e, 24000);
    CHECK(peakOf(out, 12000, 24000) < 0.4f / 16.f * 1.3f);   // (4 / 16) squared, with room for the interpolator
    CHECK(peakOf(out, 12000, 24000) > 0.f);
    // The rate asked for is limited.
    e.scrub(100000.f);
    runEngine(e, 4800);
    CHECK(liveOf(e).rate <= kMaxScrubRate);
}

TEST_CASE("scrub: it stops at the ends of the tape, ignores the loop, and never clicks") {
    Project p = emptyProject();
    TakeStore takes;
    Arrangement& a = arrangementOf(p);
    a.loop = true;
    a.loopIn = 0;
    a.loopOut = 3840;   // one bar at 120 bpm: frames 0..96000
    const TakeId tone = sineTake(takes, 440.0, 4 * kSampleRate, 0.4f);
    addRegion(p, 0, tone, 0, 4 * kSampleRate);

    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.setMetronome(0.8f);
    e.locate(90000);
    e.scrub(1.f);
    runEngine(e, 24000);   // across the loop's end
    LiveView live = liveOf(e);
    CHECK(live.tapePos > 110000.0);   // it did not wrap
    CHECK(live.loopPass == 0);

    // The metronome stays out of it: pull an empty stretch of tape and hear nothing.
    e.scrub(0.f);
    runEngine(e, 9600);
    e.locate(6 * kSampleRate);
    e.scrub(1.f);
    std::vector<float> out = runEngine(e, kSampleRate);
    CHECK(peakOf(out, 0, kSampleRate) == 0.f);

    // Into the start of the tape, backwards and fast.
    e.locate(48000);
    e.scrub(-8.f);
    runEngine(e, 24000);
    live = liveOf(e);
    CHECK(live.tapeFrame == 0);
    CHECK_FALSE(live.playing);
    // And into its end.
    e.locate(kTapeFrames - 48000);
    e.scrub(8.f);
    out = runEngine(e, 24000);
    live = liveOf(e);
    CHECK(live.tapeFrame == kTapeFrames);
    CHECK_FALSE(live.playing);
    for (float v : out) REQUIRE(std::isfinite(v));
    // Coming back off the end works.
    e.scrub(-1.f);
    runEngine(e, 24000);
    CHECK(liveOf(e).tapeFrame < kTapeFrames - 20000);

    const std::vector<EngineEvent> events = drain(e);
    CHECK(count(events, EngineEventType::LoopWrapped) == 0);
    CHECK(count(events, EngineEventType::ReachedEnd) == 0);
    CHECK(count(events, EngineEventType::Started) == 0);
    CHECK(count(events, EngineEventType::Stopped) == 0);
}

TEST_CASE("scrub: clips play under the head, backwards too, within two octaves, and not when winding fast") {
    Project p = emptyProject();
    TakeStore takes;
    giveSine(p, 0);
    Clip& clip = addClip(p, 0, 0, 4 * 3840);
    for (int i = 0; i < 8; ++i) clip.notes.push_back(note(i * 960, 400, 60 + i));   // one a beat: 24000 frames apart

    {
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        const FakeSine& s = *FakeSine::instances().back();
        e.scrub(2.f);
        const std::vector<float> out = runEngine(e, 60000);   // about 120000 frames of tape: notes 60..64
        CHECK(pitchesOf(s, Logged::On) == std::vector<int>{60, 61, 62, 63, 64});
        CHECK(peakOf(out, 0, 60000) > 0.05f);
        const Logged* tr = s.log.last(Logged::Transpose);
        REQUIRE(tr);
        CHECK(tr->value == doctest::Approx(12.f));   // an octave up at twice the speed

        // Back the way it came: the same notes, the later ones first.
        e.scrub(-2.f);
        runEngine(e, 60000);
        const std::vector<int> all = pitchesOf(s, Logged::On);
        REQUIRE(all.size() >= 9);
        std::vector<int> back(all.begin() + 5, all.end());
        CHECK(std::is_sorted(back.rbegin(), back.rend()));
        CHECK(back.front() == 64);
        CHECK(back.back() == 60);

        // Let go: every note is let go too.
        e.scrub(0.f);
        runEngine(e, 9600);
        CHECK(s.log.countOf(Logged::On) == s.log.countOf(Logged::Off));
    }
    {
        // Six times the speed is still played, held to two octaves up.
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        const FakeSine& s = *FakeSine::instances().back();
        e.scrub(6.f);
        runEngine(e, 24000);
        CHECK(s.log.countOf(Logged::On) >= 5);
        const Logged* tr = s.log.last(Logged::Transpose);
        REQUIRE(tr);
        CHECK(tr->value == doctest::Approx(24.f));
    }
    {
        // Winding: nothing is struck.
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        const FakeSine& s = *FakeSine::instances().back();
        e.scrub(40.f);
        runEngine(e, 4800);
        // On the way up to speed it passes through the playable rates; after that, nothing more.
        const int early = s.log.countOf(Logged::On);
        e.locate(0);
        runEngine(e, 9600);
        CHECK(s.log.countOf(Logged::On) == early);
        CHECK(s.log.countOf(Logged::On) == s.log.countOf(Logged::Off));
    }
}

TEST_CASE("scrub: playing takes over, and a scrub asked for while playing is ignored") {
    ToneTape tape;
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(tape.p, tape.takes));
    e.scrub(-3.f);
    e.locate(kSampleRate);
    runEngine(e, 4800);
    CHECK(liveOf(e).tapePos < (double)kSampleRate);
    e.play();
    runEngine(e, 64);
    const double at = liveOf(e).tapePos;
    e.scrub(-3.f);
    const std::vector<float> out = runEngine(e, 24000);
    LiveView live = liveOf(e);
    CHECK(live.playing);
    CHECK_FALSE(live.scrubbing);
    CHECK(live.tapePos == at + 24000.0);
    CHECK(measureHz(out, 0, 0, 24000) == doctest::Approx(440.0).epsilon(0.005));
    // After stop the tape stands still: the scrub did not carry over.
    e.stop();
    runEngine(e, 4800);
    const double rest = liveOf(e).tapePos;
    runEngine(e, 4800);
    CHECK(liveOf(e).tapePos == rest);
}

TEST_CASE("scrub: the output is the same whatever the callback size, with nothing allocated") {
    Project p = emptyProject();
    TakeStore takes;
    arrangementOf(p).machine = "nami.pocket";
    giveSine(p, 0);
    Clip& clip = addClip(p, 0, 0, 8 * 3840);
    for (int i = 0; i < 64; ++i) clip.notes.push_back(note(i * 480 + 7, 300, 50 + (i * 5) % 19, 70 + i % 40));
    const TakeId noise = noiseTake(takes, 8 * kSampleRate, 6000);
    addRegion(p, 1, noise, 1000, 8 * kSampleRate - 2000);

    const long allocs = gAudioAllocs.load(), frees = gAudioFrees.load();
    auto perform = [&](int callback) {
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        std::vector<float> all;
        auto run = [&](int64_t frames) {
            const std::vector<float> part = runEngine(e, frames, callback);
            all.insert(all.end(), part.begin(), part.end());
        };
        e.locate(30000);
        e.scrub(0.7f);
        run(25600);
        e.scrub(3.2f);
        run(25600);
        e.scrub(-1.f);
        run(25600);
        e.scrub(0.f);
        run(12800);
        e.countIn(0.6f);
        run(25600);
        e.stop();
        e.scrub(-12.f);
        run(12800);
        return all;
    };
    const std::vector<float> base = perform(64);
    float peak = 0.f;
    for (float v : base) {
        REQUIRE(std::isfinite(v));
        peak = std::max(peak, std::fabs(v));
    }
    CHECK(peak > 0.05f);
    for (int callback : {100, 256, 1024, 37}) {
        CAPTURE(callback);
        const std::vector<float> other = perform(callback);
        REQUIRE(other.size() == base.size());
        CHECK(std::memcmp(other.data(), base.data(), base.size() * sizeof(float)) == 0);
    }
    CHECK(gAudioAllocs.load() == allocs);
    CHECK(gAudioFrees.load() == frees);
}

TEST_CASE("count-in: one bar of clicks with the tape still, then the tape starts on the downbeat") {
    Project p = emptyProject();
    TakeStore takes;
    arrangementOf(p).bpm = 100.0;   // a beat is 28800 frames, a bar 115200: both whole blocks
    giveSine(p, 0);
    Clip& clip = addClip(p, 0, 0, 3840);
    clip.notes.push_back(note(0, 480, 69));

    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.locate(0);
    e.countIn(0.5f);
    const int64_t bar = 115200, beat = 28800;
    const std::vector<float> out = runEngine(e, bar + 9600);

    // Four clicks, the first one higher, and nothing between them.
    for (int k = 0; k < 4; ++k) {
        CAPTURE(k);
        CHECK(peakOf(out, k * beat, k * beat + 480) > 0.05f);
        CHECK(peakOf(out, k * beat + 2400, (k + 1) * beat) == 0.f);
    }
    CHECK(measureHz(out, 0, 0, 480) > 1.5 * measureHz(out, 0, beat, beat + 480));
    // The clip's first note sounds exactly a bar after the count began.
    CHECK(firstSound(out, bar - 100) == bar);

    const std::vector<EngineEvent> events = drain(e);
    REQUIRE(count(events, EngineEventType::Started) == 1);
    LiveView live = liveOf(e);
    CHECK(live.playing);
    CHECK_FALSE(live.counting);
    CHECK(live.tapeFrame == 9600);

    // While counting the engine says so, and which beat.
    AudioEngine e2(fakeRegistry());
    e2.setSnapshot(makeSnapshot(p, takes));
    e2.countIn(0.5f);
    runEngine(e2, beat + 6400);
    live = liveOf(e2);
    CHECK(live.counting);
    CHECK(live.countBeat == 2);
    CHECK_FALSE(live.playing);
    CHECK(live.tapeFrame == 0);
    // Live notes are heard during the count.
    e2.noteOn(0, 60, 0.8f);
    const std::vector<float> during = runEngine(e2, 6400);
    CHECK(peakOf(during, 0, 6400) > 0.05f);
    e2.noteOff(0, 60);
    // stop() calls the count off: no start, no more clicks.
    e2.stop();
    const std::vector<float> after = runEngine(e2, bar);
    CHECK(peakOf(after, 2400, bar) == 0.f);
    live = liveOf(e2);
    CHECK_FALSE(live.playing);
    CHECK_FALSE(live.counting);
    CHECK(count(drain(e2), EngineEventType::Started) == 0);

    // With no click level set, the count still uses the level it was given; a tape already
    // playing takes no count.
    AudioEngine e3(fakeRegistry());
    e3.setSnapshot(makeSnapshot(p, takes));
    e3.play();
    runEngine(e3, 6400);
    e3.countIn(0.5f);
    runEngine(e3, 6400);
    CHECK_FALSE(liveOf(e3).counting);
    CHECK(liveOf(e3).tapeFrame == 12800);
}

TEST_CASE("count-in: two bars are eight clicks, each bar's first one higher, and the tape starts after both") {
    Project p = emptyProject();
    TakeStore takes;
    arrangementOf(p).bpm = 100.0;
    giveSine(p, 0);
    Clip& clip = addClip(p, 0, 0, 3840);
    clip.notes.push_back(note(0, 480, 69));

    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.locate(0);
    e.countIn(0.5f, 2);
    const int64_t bar = 115200, beat = 28800;
    const std::vector<float> out = runEngine(e, 2 * bar + 9600);
    for (int k = 0; k < 8; ++k) {
        CAPTURE(k);
        CHECK(peakOf(out, k * beat, k * beat + 480) > 0.05f);
        CHECK(peakOf(out, k * beat + 2400, (k + 1) * beat) == 0.f);
    }
    // Beats 1 and 5 are the high ones.
    const double high = measureHz(out, 0, 0, 480), low = measureHz(out, 0, beat, beat + 480);
    CHECK(high > 1.5 * low);
    CHECK(measureHz(out, 0, 4 * beat, 4 * beat + 480) == doctest::Approx(high).epsilon(0.02));
    CHECK(measureHz(out, 0, 5 * beat, 5 * beat + 480) == doctest::Approx(low).epsilon(0.02));
    CHECK(firstSound(out, 2 * bar - 100) == 2 * bar);
    CHECK(count(drain(e), EngineEventType::Started) == 1);
    CHECK(liveOf(e).tapeFrame == 9600);

    // The beat it reports runs through both bars; more than two bars is taken as two.
    AudioEngine e2(fakeRegistry());
    e2.setSnapshot(makeSnapshot(p, takes));
    e2.countIn(0.5f, 9);
    runEngine(e2, bar + beat + 6400);
    CHECK(liveOf(e2).counting);
    CHECK(liveOf(e2).countBeat == 6);
    runEngine(e2, bar);
    CHECK_FALSE(liveOf(e2).counting);
    CHECK(liveOf(e2).playing);
}

TEST_CASE("backwards: a long clip plays the same notes whether or not the search is narrowed") {
    // Many short notes and one long one that starts far before the place the tape is at.
    Project p = emptyProject();
    TakeStore takes;
    giveSine(p, 0);
    Clip& clip = addClip(p, 0, 0, 64 * 3840);
    clip.notes.push_back(note(0, 40 * 3840, 30));   // forty bars long
    for (int i = 1; i < 2000; ++i) clip.notes.push_back(note(i * 120, 100, 40 + i % 40));

    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    const FakeSine& s = *FakeSine::instances().back();
    e.setTapeRate(-1.f);
    // Start just past the long note's end, so the tape runs back into it.
    e.locate(41 * 3840 * 25);
    e.play();
    runEngine(e, 4 * kSampleRate);
    // The long note was entered from its end...
    bool longOn = false;
    for (int i = 0; i < s.log.count; ++i) longOn = longOn || (s.log.e[i].kind == Logged::On && s.log.e[i].note == 30);
    CHECK(longOn);
    // ... and every short note the tape passed was struck once: 96000 frames a bar, 32 notes a
    // bar, four seconds are two bars.
    int shortOns = 0;
    for (int i = 0; i < s.log.count; ++i)
        if (s.log.e[i].kind == Logged::On && s.log.e[i].note != 30) ++shortOns;
    CHECK(shortOns >= 62);
    CHECK(shortOns <= 66);
}
