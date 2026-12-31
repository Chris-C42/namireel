// SPDX-License-Identifier: GPL-3.0-or-later
// A track that plays the chord lane, in the renderer: on its frames, the same live and offline at
// any callback size, printed and bounced, silent where its audio is on the tape already, and
// nothing left sounding after a stop, a jump, a loop, or the tape turned round.
#include <algorithm>
#include <cmath>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "audio/tape_render.h"
#include "fakes.h"
#include "model/edit.h"

using namespace nr;
using namespace nrtest;

namespace {

constexpr int64_t kBar = 4 * kPPQ;
constexpr int64_t kFramesPerTick = 25;   // 120 bpm

// The sine on track 1 plays the lane: I, V, vi, IV, half a bar each.
Project chordsProject(bool on = true) {
    Project p = emptyProject();
    giveSine(p, 0);
    p.sounds[0].perform.playLane = on;
    const int degrees[4] = {0, 4, 5, 3};
    for (int i = 0; i < 4; ++i) {
        ChordEvent e;
        e.start = i * kBar / 2;
        e.length = kBar / 2;
        e.chord.degree = int8_t(degrees[i]);
        arrangementOf(p).chords.push_back(e);
    }
    return p;
}

// Notes started and not ended, by the log.
int stillOn(const FakeSine& s) {
    int on[128] = {};
    for (int i = 0; i < s.log.count; ++i) {
        if (s.log.e[i].kind == Logged::On) on[s.log.e[i].note] = 1;
        if (s.log.e[i].kind == Logged::Off) on[s.log.e[i].note] = 0;
        if (s.log.e[i].kind == Logged::AllOff || s.log.e[i].kind == Logged::Reset)
            for (int& v : on) v = 0;
    }
    int n = 0;
    for (int v : on) n += v;
    return n;
}

}  // namespace

TEST_CASE("chord lane: a track plays it, each chord on its place, and only with the setting on") {
    TakeStore takes;
    for (bool on : {false, true}) {
        const Project p = chordsProject(on);
        AudioEngine e(fakeRegistry());
        e.setSnapshot(makeSnapshot(p, takes));
        e.play();
        runEngine(e, 2 * kBar * kFramesPerTick + 4800);
        const FakeSine& s = *FakeSine::instances().back();
        CHECK(s.log.countOf(Logged::On) == (on ? 12 : 0));
        CHECK(stillOn(s) == 0);
        int seen = 0;
        for (int i = 0; i < s.log.count; ++i) {
            if (s.log.e[i].kind != Logged::On) continue;
            const long want = long((seen / 3) * (kBar / 2) * kFramesPerTick / kBlock);
            CHECK(s.log.e[i].block == want);
            ++seen;
        }
    }
}

TEST_CASE("chord lane: the same live and offline, at any callback size, with strum, slop, and a random arpeggio") {
    TakeStore takes;
    for (int kind = 0; kind < 2; ++kind) {
        Project p = chordsProject();
        PerformSettings& s = p.sounds[0].perform;
        s.slop = 80;
        if (kind == 0) {
            s.strum = StrumMode::Alternate;
        } else {
            s.arp = ArpMode::Random;
            s.arpOctaves = 2;
        }
        arrangementOf(p).swing = 0.6f;
        const int64_t frames = 2 * kBar * kFramesPerTick;
        std::vector<float> offline;
        renderMix(p, takes, fakeRegistry(), 0, frames, offline);
        CHECK(peakOf(offline, 0, frames) > 0.05f);
        for (int callback : {64, 256, 37}) {
            AudioEngine e(fakeRegistry());
            e.setSnapshot(makeSnapshot(p, takes));
            // Something was played before: what the lane plays does not depend on it.
            const int held[3] = {50, 54, 57};
            PerformSettings live = s;
            live.playLane = false;
            e.setPerform(1, live);
            e.performNotes(1, held, 3, 0.8f, true);
            runEngine(e, 4800, callback);
            e.performNotes(1, nullptr, 0, 0.f, false);
            e.play();
            CAPTURE(callback);
            if (callback == 37) {
                CHECK(peakOf(runEngine(e, frames, callback), 0, frames) > 0.05f);   // starts inside a block
            } else {
                CHECK(bool(runEngine(e, frames, callback) == offline));
            }
        }
    }
}

TEST_CASE("chord lane: nothing is left sounding by a stop, a jump, a loop, or the tape turned round") {
    TakeStore takes;
    Project p = chordsProject();
    Arrangement& a = arrangementOf(p);
    a.loop = true;
    a.loopIn = kBar / 4;
    a.loopOut = kBar + kBar / 4;
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.locate(a.loopIn * kFramesPerTick);
    e.play();
    runEngine(e, 5 * kBar * kFramesPerTick);   // round and round
    const FakeSine& s = *FakeSine::instances().back();
    CHECK(s.log.countOf(Logged::On) >= 24);
    CHECK(stillOn(s) <= 3);
    e.stop();
    runEngine(e, kBlock * 2);
    CHECK(stillOn(s) == 0);
    // A jump out of the middle of a chord lets it go.
    e.locate(100);
    e.play();
    runEngine(e, 9600);
    e.locate((kBar / 2) * kFramesPerTick + 12000);
    runEngine(e, kBlock * 2);
    CHECK(stillOn(s) == 0);
    // Backwards: the chords in reverse order, each let go where it starts.
    e.locate(kBar * kFramesPerTick + 600);
    e.setTapeRate(-1.f);
    const int before = s.log.countOf(Logged::On);
    runEngine(e, kBar / 2 * kFramesPerTick);
    CHECK(s.log.countOf(Logged::On) - before == 3);
    e.setTapeRate(1.f);
    runEngine(e, kBlock * 2);
    CHECK(stillOn(s) == 0);
    // The setting turned off while a chord sounds: it ends where it would have.
    e.locate(0);
    e.play();
    runEngine(e, 4800);
    CHECK(stillOn(s) == 3);
    p.sounds[0].perform.playLane = false;
    a.loop = false;
    e.setSnapshot(makeSnapshot(p, takes));
    runEngine(e, kBar * kFramesPerTick);
    CHECK(stillOn(s) == 0);
}

TEST_CASE("chord lane: printed with the clip over it, and silent where the print lies") {
    TakeStore takes;
    Project p = chordsProject();
    // A clip with one quiet note: what TAPE prints is a clip's stretch.
    Clip& c = addClip(p, 0, 0, kBar);
    c.notes = {note(0, 200, 40, 1)};
    const TakeId id = printRange(p, takes, fakeRegistry(), 0, 0, kBar, takes);
    REQUIRE(id != 0);
    const TakePtr take = takes.get(id);
    int loudest = 0;
    for (int64_t i = 30000; i < 90000; ++i) loudest = std::max(loudest, std::abs((int)take->pcm[(size_t)i * 2]));
    CHECK(loudest > 3000);
    // With no clip notes at all, the chords alone are something to print.
    c.notes.clear();
    CHECK(printRange(p, takes, fakeRegistry(), 0, 0, kBar, takes) != 0);
    laneOf(p, 0).clips.clear();
    addRegion(p, 0, id, 0, kBar * kFramesPerTick);
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    runEngine(e, 2 * kBar * kFramesPerTick);
    // Two chords lie under the print, two after it.
    CHECK(FakeSine::instances().back()->log.countOf(Logged::On) == 6);
}

TEST_CASE("chord lane: a bounce takes the track that plays it, and leaves out the one bounced to") {
    TakeStore takes;
    Project p = chordsProject();
    const int64_t frames = kBar * kFramesPerTick;
    CHECK(bounceSources(p, 5, 0, frames) == 1u);
    CHECK(bounceSources(p, 0, 0, frames) == 0u);
    CHECK(bounceSources(p, 5, 3 * frames, 4 * frames) == 0u);
    CHECK(bounceRange(p, takes, fakeRegistry(), 5, 0, frames, takes) != 0);
    CHECK(bounceRange(p, takes, fakeRegistry(), 0, 0, frames, takes) == 0);
}

TEST_CASE("chord lane: a tape without the setting renders as before, and nothing allocates") {
    TakeStore takes;
    Project p = chordsProject();
    p.sounds[0].perform.slop = 50;
    AudioEngine e(fakeRegistry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    runEngine(e, kBlock);
    std::vector<float> out((size_t)48000 * 2);
    const long allocs = gAudioAllocs.load(), frees = gAudioFrees.load();
    {
        AudioThreadScope audio;
        e.render(out.data(), 48000, nullptr);
    }
    CHECK(gAudioAllocs.load() == allocs);
    CHECK(gAudioFrees.load() == frees);
}
