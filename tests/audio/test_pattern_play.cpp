// SPDX-License-Identifier: GPL-3.0-or-later
// A pattern step's chance and ratchet in the renderer (model/pattern.h, wave 7): the steps that
// play are the same every time and agree with the model's bake, a tape loop plays them the same
// way on every pass, a ratchet spreads across the step, and the output is the same at any
// callback size and thread count, offline, and in a print.
#include <algorithm>
#include <cmath>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "audio/tape_render.h"
#include "fakes.h"
#include "model/pattern.h"

using namespace nr;
using namespace nrtest;

namespace {

// At 120 BPM a tick is 25 frames, a step (240 ticks) 6000 frames, and a bar 96000.
constexpr int64_t kFramesPerTick = 25;
constexpr int32_t kStep = kPatternStepTicks;
constexpr int64_t kBar = 4 * kPPQ;

// Track `track`: the sine, and a 16-step pattern of four passes from the tape's start with a
// note on every step (pitch 60 + step), each at chance `chance`; step 3 ratcheted `ratchet` times.
Project chancePattern(int track, int chance, int ratchet = 1) {
    Project p = emptyProject();
    giveSine(p, track);
    Clip& c = addClip(p, track, 0, 4 * kBar);
    c.loopLength = int32_t(kBar);
    c.steps = 16;
    for (int i = 0; i < 16; ++i) {
        Note n = note(i * kStep, kStep - 40, 60 + i);
        n.chance = uint8_t(chance);
        if (i == 2) n.ratchet = uint8_t(ratchet);
        c.notes.push_back(n);
    }
    return p;
}

// The note-ons a sine was told, as (pitch, block).
std::vector<std::pair<int, long>> onsOf(const FakeSine& sine) {
    std::vector<std::pair<int, long>> out;
    for (int i = 0; i < sine.log.count; ++i)
        if (sine.log.e[i].kind == Logged::On) out.push_back({sine.log.e[i].note, sine.log.e[i].block});
    return out;
}

}  // namespace

TEST_CASE("pattern play: chance picks the same steps every run, the ones the model's bake writes out") {
    Project p = chancePattern(0, 50);
    TakeStore takes;
    std::vector<std::pair<int, long>> runs[2];
    for (int run = 0; run < 2; ++run) {
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        e.play();
        runEngine(e, 4 * kBar * kFramesPerTick, run == 0 ? 64 : 333);
        runs[run] = onsOf(*FakeSine::instances().back());
    }
    CHECK(runs[0] == runs[1]);
    // About half of the 64 play, and not the same steps in every pass.
    CHECK(runs[0].size() > 16u);
    CHECK(runs[0].size() < 48u);
    // Exactly those the bake keeps, at their blocks.
    std::vector<Note> heard;
    REQUIRE(heardPatternNotes(*laneOf(p, 0).clips[0], 0, heard));
    REQUIRE(heard.size() == runs[0].size());
    for (size_t i = 0; i < heard.size(); ++i) {
        CAPTURE(i);
        CHECK(runs[0][i].first == heard[i].pitch);
        CHECK(runs[0][i].second == long(int64_t(heard[i].start) * kFramesPerTick / kBlock));
    }
    bool passesDiffer = false;
    for (const Note& n : heard)
        passesDiffer = passesDiffer || std::none_of(heard.begin(), heard.end(), [&](const Note& m) {
                           return m.pitch == n.pitch && m.start == (n.start + kBar) % (4 * kBar);
                       });
    CHECK(passesDiffer);
    // The same pattern on another track throws other dice.
    Project q = chancePattern(3, 50);
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(q, takes));
    e.play();
    runEngine(e, 4 * kBar * kFramesPerTick);
    CHECK(onsOf(*FakeSine::instances().back()) != runs[0]);
}

TEST_CASE("pattern play: a tape loop over a pattern plays its steps the same way every time round") {
    Project p = chancePattern(0, 40);
    Arrangement& a = arrangementOf(p);
    a.loop = true;
    a.loopIn = 0;
    a.loopOut = 2 * kBar;
    TakeStore takes;
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    const long loopBlocks = long(2 * kBar * kFramesPerTick / kBlock);
    runEngine(e, 3 * 2 * kBar * kFramesPerTick);   // three times round
    const auto ons = onsOf(*FakeSine::instances().back());
    std::vector<std::pair<int, long>> pass[3];
    for (const auto& o : ons) {
        const long k = o.second / loopBlocks;
        if (k < 3) pass[k].push_back({o.first, o.second - k * loopBlocks});
    }
    CHECK_FALSE(pass[0].empty());
    CHECK(pass[1] == pass[0]);
    CHECK(pass[2] == pass[0]);
}

TEST_CASE("pattern play: a ratchet plays the step's notes evenly across the step") {
    Project p = chancePattern(0, 100, 4);
    TakeStore takes;
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    runEngine(e, kBar * kFramesPerTick);
    std::vector<long> blocks;
    for (const auto& o : onsOf(*FakeSine::instances().back()))
        if (o.first == 62) blocks.push_back(o.second);
    // Step 3 starts at tick 480; its four repeats at 480, 540, 600, 660.
    REQUIRE(blocks.size() == 4u);
    for (int j = 0; j < 4; ++j) CHECK(blocks[size_t(j)] == long((480 + 60 * j) * kFramesPerTick / kBlock));
    // The others play once.
    CHECK(onsOf(*FakeSine::instances().back()).size() == 19u);
}

TEST_CASE("pattern play: the same output at any callback size and thread count, offline, and in a print") {
    Project p = chancePattern(0, 55, 3);
    // A second pattern with chance on another track, and a plain clip with a chance of its own.
    {
        Project two = chancePattern(1, 70, 2);
        giveSine(p, 1);
        laneOf(p, 1).clips = laneOf(two, 1).clips;
        giveSine(p, 2);
        Clip& plain = addClip(p, 2, 0, 2 * kBar);
        Note n = note(100, 2000, 64);
        n.chance = 50;
        plain.notes = {n, note(3000, 900, 67)};
    }
    TakeStore takes;
    const int64_t frames = 4 * kBar * kFramesPerTick;
    const long allocs = gAudioAllocs.load(), frees = gAudioFrees.load();
    std::vector<float> base;
    {
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        e.play();
        base = runEngine(e, frames, 64);
    }
    CHECK(gAudioAllocs.load() == allocs);   // nothing allocated or freed while rendering
    CHECK(gAudioFrees.load() == frees);
    for (int cb : {1, 37, 480, 1024}) {
        CAPTURE(cb);
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        e.play();
        CHECK(runEngine(e, frames, cb) == base);
    }
    for (int threads : {2, 3, 4}) {
        CAPTURE(threads);
        AudioEngine e(fakeRegistry());
        REQUIRE(e.setThreads(threads, ThreadUse::Always) == threads);
        e.setSnapshot(makeSnapshot(p, takes));
        e.play();
        CHECK(runEngine(e, frames, 256) == base);
    }
    std::vector<float> offline;
    renderMix(p, takes, fakeRegistry(), 0, frames, offline);
    CHECK(offline == base);

    // The print of track 0, and a bounce of it onto track 5, hold what was heard of it: compare
    // with track 0 alone.
    Project alone = chancePattern(0, 55, 3);
    const TakeId printed = printRange(alone, takes, fakeRegistry(), 0, 0, 4 * kBar, takes);
    REQUIRE(printed != 0);
    const TakePtr t = takes.get(printed);
    const TakeId bounced = bounceRange(alone, takes, fakeRegistry(), 5, 0, frames, takes);
    REQUIRE(bounced != 0);
    const TakePtr b = takes.get(bounced);
    std::vector<float> heardAlone;
    renderMix(alone, takes, fakeRegistry(), 0, frames, heardAlone);
    // Where the live mix has a note starting, the print and the bounce do too: compare where
    // sound begins after each step's start.
    int rests = 0;
    for (int step = 0; step < 64; ++step) {
        CAPTURE(step);
        const int64_t f = int64_t(step) * kStep * kFramesPerTick;
        float live = 0.f, print = 0.f, bounce = 0.f;
        for (int64_t i = f + 100; i < f + 2000 && i < frames; ++i) {
            live = std::max(live, std::fabs(heardAlone[size_t(i) * 2]));
            if (i < t->frames()) print = std::max(print, std::fabs(float(t->pcm[size_t(i) * 2])));
            if (i < b->frames()) bounce = std::max(bounce, std::fabs(float(b->pcm[size_t(i) * 2])));
        }
        CHECK((live > 0.01f) == (print > 100.f));
        CHECK((live > 0.01f) == (bounce > 100.f));
        if (live <= 0.01f) ++rests;
    }
    CHECK(rests > 10);   // the dice left some steps silent: the comparison means something
}
