// SPDX-License-Identifier: GPL-3.0-or-later
// Moving the playhead while the tape runs (Renderer::locate on a moving tape): the tape audio
// crossfades over one block instead of cutting, however often and however far the playhead is
// moved; the machine's hiss and wobble carry on instead of starting over; the output is the
// same at any callback size; and a locate on a tape that stands still is the fresh start it
// always was.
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

const double kHz = 220.0;
const float kAmp = 0.4f;

// A long printed take on track 1: a steady tone, so any cut in it shows as a step.
struct Printed {
    TakeStore takes;
    Project p = emptyProject();
    explicit Printed(const char* machine = "nami.clean") {
        arrangementOf(p).machine = machine;
        const TakeId tone = sineTake(takes, kHz, 20 * kSampleRate, kAmp);
        addRegion(p, 0, tone, 0, 20 * kSampleRate);
    }
};

// The biggest step from one sample to the next, either channel.
float biggestStep(const std::vector<float>& a, size_t fromFrame = 1) {
    float worst = 0.f;
    for (size_t i = fromFrame; i < a.size() / 2; ++i) {
        worst = std::max(worst, std::fabs(a[2 * i] - a[2 * i - 2]));
        worst = std::max(worst, std::fabs(a[2 * i + 1] - a[2 * i - 1]));
    }
    return worst;
}

void renderInto(AudioEngine& e, std::vector<float>& out, int64_t frames, const std::vector<int>& sizes, size_t& turn) {
    const size_t at = out.size();
    out.resize(at + (size_t)frames * 2);
    int64_t done = 0;
    while (done < frames) {
        const int n = (int)std::min<int64_t>(sizes[turn++ % sizes.size()], frames - done);
        AudioThreadScope audio;
        e.render(out.data() + at + (size_t)done * 2, n, nullptr);
        done += n;
    }
}

// The playhead swept through the take while it plays, a move every 800 frames (a screen frame)
// as the TAPE room's stick used to send them: forwards fast, then back slowly, by amounts that
// never land on a whole cycle of the tone.
std::vector<float> sweep(const Printed& tape, const std::vector<int>& sizes, int everyFrames = 800) {
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(tape.p, tape.takes));
    e.locate(1000);
    e.play();
    std::vector<float> out;
    size_t turn = 0;
    renderInto(e, out, 4800, sizes, turn);
    int64_t at = 5800;
    for (int i = 0; i < 120; ++i) {
        at += i < 60 ? 7 * 800 + 137 : -(3 * 800 + 77);
        e.locate(at);
        renderInto(e, out, everyFrames, sizes, turn);
    }
    renderInto(e, out, 4800, sizes, turn);
    return out;
}

}  // namespace

TEST_CASE("locate: sweeping the playhead across a printed take while it plays never clicks") {
    const Printed tape;
    const std::vector<float> out = sweep(tape, {256});

    // The tone itself climbs at most this much a sample; a cut in it can step by up to twice
    // its height. A crossfade over a block adds its own slope, never more than the fade's
    // steepest point times the distance between the two stretches.
    const float own = kAmp * (float)(2.0 * 3.141592653589793 * kHz / kSampleRate);
    const float fade = 2.f * kAmp * 3.14159265f / (2.f * (float)kBlock);
    CHECK(own < 0.012f);
    const float worst = biggestStep(out);
    MESSAGE("biggest step " << worst << " (the tone's own " << own << ", a hard cut up to " << 2.f * kAmp << ")");
    CHECK(worst < own + fade + 0.002f);
    CHECK(worst < 0.05f);

    // It kept sounding all the way: every stretch between two moves is the tone at its level.
    for (int i = 0; i < 120; ++i) {
        const int64_t from = 4800 + (int64_t)i * 800 + 100, to = from + 600;
        CHECK(peakOf(out, from, to) == doctest::Approx(kAmp).epsilon(0.02));
    }
}

TEST_CASE("locate: moves every block, every other block, and several at once are as clean") {
    const Printed tape;
    for (int every : {64, 128, 192, 1000}) {
        CAPTURE(every);
        CHECK(biggestStep(sweep(tape, {64}, every)) < 0.05f);
    }
    // Several moves before one block: the fade runs from where the tape really was.
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(tape.p, tape.takes));
    e.play();
    std::vector<float> out;
    size_t turn = 0;
    renderInto(e, out, 6400, {256}, turn);
    for (int i = 0; i < 50; ++i) e.locate(100000 + i * 911);
    renderInto(e, out, 6400, {256}, turn);
    CHECK(biggestStep(out) < 0.05f);
    CHECK(e.tapeFrame() == 100000 + 49 * 911 + 6400);
}

TEST_CASE("locate: a jump off the tape's audio fades it out, and a jump onto it fades it in") {
    Project p = emptyProject();
    TakeStore takes;
    const TakeId tone = sineTake(takes, kHz, 4 * kSampleRate, kAmp);
    addRegion(p, 0, tone, 48000, 4 * kSampleRate);   // audio from 1 s to 5 s
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.locate(96000);
    e.play();
    std::vector<float> out;
    size_t turn = 0;
    renderInto(e, out, 6400, {64}, turn);
    e.locate(10 * kSampleRate);   // off the end: silence
    renderInto(e, out, 6400, {64}, turn);
    e.locate(96000 + 333);        // and back onto it
    renderInto(e, out, 6400, {64}, turn);
    CHECK(biggestStep(out) < 0.05f);
    CHECK(peakOf(out, 6400 + 64, 12800) == 0.f);   // one block of fade, then nothing
    CHECK(peakOf(out, 12800 + 64, 19200) == doctest::Approx(kAmp).epsilon(0.02));
}

TEST_CASE("locate: on a moving tape the machine's hiss carries on; on a still one it starts over") {
    // The cassette hisses. A jump every screen frame used to restart the hiss from its seed
    // each time, so it repeated sixty times a second: a buzz. Now each stretch has new hiss.
    Project p = emptyProject();
    arrangementOf(p).machine = "nami.pocket";
    TakeStore takes;
    const int kStretch = 13 * kBlock;   // whole blocks, so every stretch starts on a block edge
    auto run = [&](bool playing) {
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        if (playing) e.play();
        std::vector<float> out;
        size_t turn = 0;
        renderInto(e, out, kStretch, {64}, turn);
        for (int i = 0; i < 4; ++i) {
            e.locate(20000 + i * 5000);
            if (!playing) {
                e.play();
                renderInto(e, out, kStretch, {64}, turn);
                e.stop();
                // Let the hiss fade and the transport settle before the next start.
                std::vector<float> rest;
                size_t t2 = 0;
                renderInto(e, rest, 2 * kStretch, {64}, t2);
            } else {
                renderInto(e, out, kStretch, {64}, turn);
            }
        }
        return out;
    };
    const std::vector<float> moving = run(true);
    REQUIRE(peakOf(moving, 0, 5 * kStretch) > 0.f);   // there is hiss
    // Moving: the stretch after each jump differs from the one after the jump before.
    for (int i = 1; i < 4; ++i)
        CHECK(std::memcmp(moving.data() + (size_t)(i * kStretch) * 2, moving.data() + (size_t)((i + 1) * kStretch) * 2,
                          (size_t)kStretch * 2 * sizeof(float)) != 0);
    // Still: each start from a locate gives the same hiss again, as a render must.
    const std::vector<float> still = run(false);
    REQUIRE(peakOf(still, kStretch, 5 * kStretch) > 0.f);
    for (int i = 1; i < 4; ++i)
        CHECK(std::memcmp(still.data() + (size_t)(i * kStretch) * 2, still.data() + (size_t)((i + 1) * kStretch) * 2,
                          (size_t)kStretch * 2 * sizeof(float)) == 0);
}

TEST_CASE("locate: jumps on a moving tape give the same output at any callback size, with nothing allocated") {
    const Printed tape("nami.worn");
    const long allocs = gAudioAllocs.load(), frees = gAudioFrees.load();
    const std::vector<float> base = sweep(tape, {64});
    for (const std::vector<int>& sizes : std::vector<std::vector<int>>{{256}, {100}, {1, 37, 64, 255, 480, 3}}) {
        CAPTURE(sizes[0]);
        const std::vector<float> other = sweep(tape, sizes);
        REQUIRE(other.size() == base.size());
        CHECK(std::memcmp(other.data(), base.data(), base.size() * sizeof(float)) == 0);
    }
    CHECK(gAudioAllocs.load() == allocs);
    CHECK(gAudioFrees.load() == frees);
}

TEST_CASE("locate: clip notes are let go at a jump and the next ones start from the new place") {
    Project p = emptyProject();
    giveSine(p, 0);
    Clip& c = addClip(p, 0, 0, 16 * 960);
    for (int i = 0; i < 16; ++i) c.notes.push_back(note(i * 960, 900, 60 + i));
    TakeStore takes;
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    runEngine(e, 4800, 64);
    FakeSine* sine = FakeSine::instances().back();
    REQUIRE(sine->log.countOf(Logged::On) == 1);
    const int offsBefore = sine->log.countOf(Logged::Off);
    e.locate(ticksToFrames(5 * 960, 120.0) - 100);   // just before the sixth note
    runEngine(e, 4800, 64);
    CHECK(sine->log.countOf(Logged::Off) == offsBefore + 1);   // the first note was let go
    REQUIRE(sine->log.countOf(Logged::On) == 2);
    CHECK(sine->log.last(Logged::On)->note == 65);
}
