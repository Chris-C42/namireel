// SPDX-License-Identifier: GPL-3.0-or-later
// Clips that follow the chord lane, in the renderer (model/chord_follow.h, wave 12): which notes the
// instrument is given, pass by pass, forwards and backwards, and the same output live, offline, at
// any callback size and thread count, and in a print.
#include <algorithm>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "audio/tape_render.h"
#include "fakes.h"
#include "model/chord_follow.h"
#include "model/pattern.h"

using namespace nr;
using namespace nrtest;

namespace {

using V = std::vector<int>;
constexpr int64_t kFramesPerTick = 25;   // at 120 BPM
constexpr int64_t kBar = 4 * kPPQ;

ChordEvent chordAt(int64_t start, int64_t length, int degree) {
    ChordEvent e;
    e.start = start;
    e.length = length;
    e.chord.degree = int8_t(degree);
    return e;
}

// Four bars: C, F, an empty bar, G. Track 0 a two-note clip of one bar, looping over them.
Project looped(FollowMode mode) {
    Project p = emptyProject();
    giveSine(p, 0);
    Clip& c = addClip(p, 0, 0, 4 * kBar);
    c.loopLength = int32_t(kBar);
    c.notes = {note(0, 900, 60), note(1920, 900, 65)};
    c.follow = mode;
    arrangementOf(p).chords = {chordAt(0, kBar, 0), chordAt(kBar, kBar, 3), chordAt(3 * kBar, kBar, 4)};
    return p;
}

V onsOf(const FakeSine& sine) {
    V out;
    for (int i = 0; i < sine.log.count; ++i)
        if (sine.log.e[i].kind == Logged::On) out.push_back(sine.log.e[i].note);
    return out;
}

V heard(const Project& p, int64_t ticks, int callback = kBlock, float rate = 1.f, int64_t from = 0) {
    TakeStore takes;
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.setTapeRate(rate);
    e.locate(from);
    e.play();
    runEngine(e, ticks * kFramesPerTick, callback);
    return onsOf(*FakeSine::instances().back());
}

}  // namespace

TEST_CASE("follow play: each pass of a loop is moved by the chord it falls under") {
    // The second note is the F of the key: over F a step above A, B natural; over G, C.
    CHECK(heard(looped(FollowMode::Off), 4 * kBar) == V{60, 65, 60, 65, 60, 65, 60, 65});
    CHECK(heard(looped(FollowMode::Root), 4 * kBar) == V{60, 65, 65, 71, 60, 65, 55, 60});
    CHECK(heard(looped(FollowMode::Close), 4 * kBar) == V{60, 65, 60, 67, 60, 65, 59, 64});
    CHECK(heard(looped(FollowMode::Root), 4 * kBar, 333) == V{60, 65, 65, 71, 60, 65, 55, 60});
}

TEST_CASE("follow play: backwards plays the same notes in reverse order") {
    V back = heard(looped(FollowMode::Root), 4 * kBar, kBlock, -1.f, 4 * kBar * kFramesPerTick);
    std::reverse(back.begin(), back.end());
    CHECK(back == V{60, 65, 65, 71, 60, 65, 55, 60});
}

TEST_CASE("follow play: a held note keeps sounding across a change, and is let go") {
    Project p = emptyProject();
    giveSine(p, 0);
    Clip& c = addClip(p, 0, 0, 2 * kBar);
    c.follow = FollowMode::Root;
    c.notes = {note(1920, int32_t(kBar), 60)};
    arrangementOf(p).chords = {chordAt(0, kBar, 3), chordAt(kBar, kBar, 4)};
    TakeStore takes;
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    runEngine(e, 2 * kBar * kFramesPerTick);
    const CallLog& log = FakeSine::instances().back()->log;
    int ons = 0, offs = 0;
    for (int i = 0; i < log.count; ++i) {
        if (log.e[i].kind == Logged::On) {
            ++ons;
            CHECK(log.e[i].note == 65);
        } else if (log.e[i].kind == Logged::Off) {
            ++offs;
            CHECK(log.e[i].note == 65);
        }
    }
    CHECK(ons == 1);
    CHECK(offs == 1);
}

TEST_CASE("follow play: pads and notes that stand still do not move") {
    Project p = looped(FollowMode::Root);
    Clip& c = const_cast<Clip&>(*laneOf(p, 0).clips[0]);
    c.notes[1].fixed = true;
    CHECK(heard(p, 4 * kBar) == V{60, 65, 65, 65, 60, 65, 55, 65});
    c.drum = true;
    CHECK(heard(p, 4 * kBar) == V{60, 65, 60, 65, 60, 65, 60, 65});
}

TEST_CASE("follow play: a pattern written out plays the same notes") {
    Project p = looped(FollowMode::Close);
    Clip& c = const_cast<Clip&>(*laneOf(p, 0).clips[0]);
    c.steps = 16;
    c.notes = {note(0, 200, 60), note(960, 240, 64), note(3600, 200, 67)};
    c.notes[1].ratchet = 4;
    c.notes[2].chance = 60;
    const V live = heard(p, 4 * kBar);
    struct Ids : IdSource {
        uint32_t next = 900;
        uint32_t newId() override { return next++; }
    } ids;
    Project written = p;
    written.arrangement = unmakePattern(*p.arrangement, c.id, ids);
    CHECK(heard(written, 4 * kBar) == live);
    // ... and as the notes that sound, following nothing.
    written.arrangement = replaceClip(*p.arrangement, c.id, writtenOut(*p.arrangement, 0, c), ids);
    CHECK(laneOf(written, 0).clips[0]->follow == FollowMode::Off);
    CHECK(heard(written, 4 * kBar) == live);
}

TEST_CASE("follow play: the same output at any callback size and thread count, offline, and in a print") {
    Project p = looped(FollowMode::Close);
    giveSine(p, 1);
    {
        Clip& c = addClip(p, 1, 0, 4 * kBar);
        c.loopLength = int32_t(kBar);
        c.steps = 16;
        c.follow = FollowMode::Root;
        c.notes = {note(0, 200, 48), note(720, 200, 55), note(1440, 200, 58)};
    }
    TakeStore takes;
    const int64_t frames = 4 * kBar * kFramesPerTick;
    std::vector<float> offline;
    renderMix(p, takes, fakeRegistry(), 0, frames, offline);
    for (int callback : {64, 256, 1024, 333}) {
        for (int threads : {1, 3}) {
            AudioEngine e(fakeRegistry());
            REQUIRE(e.setThreads(threads, ThreadUse::Always) == threads);
            e.setSnapshot(makeSnapshot(p, takes));
            e.play();
            const long allocs = gAudioAllocs.load();
            CHECK(runEngine(e, frames, callback) == offline);
            CHECK(gAudioAllocs.load() == allocs);   // nothing allocated while rendering
        }
    }
    // A print of the following clip is a print of the notes it sounds.
    Project plain = p;
    struct Ids : IdSource {
        uint32_t next = 900;
        uint32_t newId() override { return next++; }
    } ids;
    const uint32_t id = laneOf(p, 0).clips[0]->id;
    plain.arrangement = replaceClip(*p.arrangement, id, writtenOut(*p.arrangement, 0, *laneOf(p, 0).clips[0]), ids);
    TakeStore one, two;
    const TakePtr a = one.get(printRange(p, takes, fakeRegistry(), 0, 0, 4 * kBar, one));
    const TakePtr b = two.get(printRange(plain, takes, fakeRegistry(), 0, 0, 4 * kBar, two));
    REQUIRE(bool(a));
    REQUIRE(bool(b));
    CHECK(a->pcm == b->pcm);
}
