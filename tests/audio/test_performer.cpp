// SPDX-License-Identifier: GPL-3.0-or-later
// The performer (audio/performer.h) inside the engine: strums block by block, arpeggio steps
// on the tape's grid and echoed with their exact ticks, wraps, locates, and the tape's speed,
// changes of settings while notes are held, no allocation on the audio thread, and its cost.
#include <chrono>
#include <cstdio>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "audio/performer.h"
#include "fakes.h"

using namespace nr;
using namespace nrtest;

namespace {

// An engine playing an empty tape at 120 BPM (25 frames a tick) with the sine on track 1.
struct Rig {
    TakeStore takes;
    Project p = emptyProject();
    AudioEngine e{fakeRegistry()};
    FakeSine* sine = nullptr;

    explicit Rig(bool loop = false, int64_t loopOut = 0) {
        giveSine(p, 0);
        if (loop) {
            Arrangement& a = arrangementOf(p);
            a.loop = true;
            a.loopIn = 0;
            a.loopOut = loopOut;
        }
        e.setSnapshot(makeSnapshot(p, takes));
        runEngine(e, kBlock * 4);
        sine = FakeSine::instances().back();
        drain();
    }
    std::vector<EngineEvent> drain() {
        std::vector<EngineEvent> out;
        EngineEvent ev;
        while (e.pollEvent(ev)) out.push_back(ev);
        return out;
    }
    void hold(std::initializer_list<int> notes, bool strike = true) {
        std::vector<int> v(notes);
        e.performNotes(0, v.data(), int(v.size()), 0.8f, strike);
    }
    void letGo() { e.performNotes(0, nullptr, 0, 0.f, false); }
};

std::vector<Logged> onsOf(const FakeSine& s, int from = 0) {
    std::vector<Logged> out;
    for (int i = from; i < s.log.count; ++i)
        if (s.log.e[i].kind == Logged::On) out.push_back(s.log.e[i]);
    return out;
}

std::vector<EngineEvent> noteOns(const std::vector<EngineEvent>& events) {
    std::vector<EngineEvent> out;
    for (const EngineEvent& e : events)
        if (e.type == EngineEventType::NoteOn) out.push_back(e);
    return out;
}

}  // namespace

TEST_CASE("performer: a strum starts its notes the set time apart, to the block") {
    Rig rig;
    PerformSettings s;
    s.strum = StrumMode::Up;
    s.strumMs = 20;   // 960 frames: fifteen blocks
    rig.e.setPerform(0, s);
    const int mark = rig.sine->log.count;
    rig.hold({67, 60, 64});
    runEngine(rig.e, kSampleRate / 2);
    const std::vector<Logged> ons = onsOf(*rig.sine, mark);
    REQUIRE(ons.size() == 3);
    CHECK(ons[0].note == 60);
    CHECK(ons[1].note == 64);
    CHECK(ons[2].note == 67);
    CHECK(ons[1].block - ons[0].block == 15);
    CHECK(ons[2].block - ons[1].block == 15);
    // The echoes the recorder hears are the player's, not the grid's.
    for (const EngineEvent& ev : noteOns(rig.drain())) CHECK_FALSE(ev.onGrid);
    // A change to the held set that is not a strike: what left ends, what came starts, at once.
    const int before = rig.sine->log.count;
    rig.hold({60, 64, 67, 70}, false);
    runEngine(rig.e, kBlock * 2);
    const std::vector<Logged> added = onsOf(*rig.sine, before);
    REQUIRE(added.size() == 1);
    CHECK(added[0].note == 70);
    rig.letGo();
    runEngine(rig.e, kBlock * 2);
    CHECK(rig.sine->log.countOf(Logged::Off) >= 4);
}

TEST_CASE("performer: arpeggio steps fall on the tape's grid, and their echoes carry the grid's ticks") {
    Rig rig;
    PerformSettings s;
    s.arp = ArpMode::Up;
    s.arpRate = 3;    // 1/16: 240 ticks, 6000 frames at 120 BPM
    s.arpGate = 50;
    rig.e.setPerform(0, s);
    rig.e.play();
    runEngine(rig.e, 5000);   // the tape is between grid lines when the chord is struck
    rig.drain();
    rig.hold({60, 64, 67});
    runEngine(rig.e, kSampleRate * 2);
    const std::vector<EngineEvent> events = rig.drain();
    std::vector<EngineEvent> ons = noteOns(events);
    REQUIRE(ons.size() >= 7);
    CHECK_FALSE(ons[0].onGrid);   // the strike: the player's
    const int cycle[3] = {60, 64, 67};
    for (size_t i = 0; i < ons.size(); ++i) {
        CAPTURE(i);
        CHECK(ons[i].note == cycle[i % 3]);
        if (i == 0) continue;
        CHECK(ons[i].onGrid);
        CHECK(ons[i].tick % 240 == 0);
        if (i >= 2) CHECK(ons[i].tick - ons[i - 1].tick == 240);
    }
    // The first step comes at least half a step after the strike.
    CHECK(ons[1].tick - ons[0].tick >= 120);
    // Each step's end is on the grid too: half a step after its start.
    for (const EngineEvent& ev : events) {
        if (ev.type != EngineEventType::NoteOff || !ev.onGrid) continue;
        CHECK(ev.tick % 120 == 0);
    }
    // Played at half speed the steps are twice as far apart, and still on the grid.
    rig.e.setTapeRate(0.5f);
    runEngine(rig.e, kSampleRate);
    rig.drain();
    const int mark = rig.sine->log.count;
    runEngine(rig.e, kSampleRate * 2);
    const std::vector<Logged> slow = onsOf(*rig.sine, mark);
    REQUIRE(slow.size() >= 4);
    for (size_t i = 1; i < slow.size(); ++i) CHECK(std::labs(slow[i].block - slow[i - 1].block - 188) <= 1);
    for (const EngineEvent& ev : noteOns(rig.drain())) CHECK(ev.tick % 240 == 0);
}

TEST_CASE("performer: round a loop the first line is played, and a locate moves the steps to the new place") {
    Rig rig(true, 1920);   // a loop of one second: steps of an eighth at 0, 480, 960, 1440
    PerformSettings s;
    s.arp = ArpMode::Up;
    s.arpRate = 1;   // 1/8
    rig.e.setPerform(0, s);
    rig.e.play();
    runEngine(rig.e, 1000);
    rig.hold({60, 64});
    runEngine(rig.e, kSampleRate * 3);
    std::vector<EngineEvent> events = rig.drain();
    int atStart = 0, wraps = 0;
    for (const EngineEvent& ev : events) {
        if (ev.type == EngineEventType::LoopWrapped) ++wraps;
        if (ev.type != EngineEventType::NoteOn || !ev.onGrid) continue;
        CHECK(ev.tick % 480 == 0);
        CHECK(ev.tick < 1920);
        if (ev.tick == 0) ++atStart;
    }
    CHECK(wraps >= 2);
    CHECK(atStart >= wraps - 1);   // each pass starts with a step on the loop's first line

    // A locate in the middle of a step: the next one is on the next line after the new place.
    rig.e.locate(1234 * 25);
    runEngine(rig.e, kSampleRate / 4);
    events = rig.drain();
    std::vector<EngineEvent> ons;
    for (const EngineEvent& ev : noteOns(events))
        if (ev.onGrid) ons.push_back(ev);
    REQUIRE(!ons.empty());
    CHECK(ons[0].tick == 1440);
}

TEST_CASE("performer: settings changed while notes are held") {
    Rig rig;
    rig.hold({60, 64, 67});
    runEngine(rig.e, kBlock * 4);
    CHECK(onsOf(*rig.sine).size() == 3);   // no strum, no arpeggio: a chord at once
    // The arpeggio switched on: the chord gives way to its first step.
    PerformSettings s;
    s.arp = ArpMode::Down;
    rig.e.setPerform(0, s);
    int mark = rig.sine->log.count;
    runEngine(rig.e, 6000 * 3);
    std::vector<Logged> ons = onsOf(*rig.sine, mark);
    REQUIRE(ons.size() >= 3);
    CHECK(ons[0].note == 67);
    CHECK(ons[1].note == 64);
    CHECK(ons[2].note == 60);
    // A faster rate takes effect on the next step without starting the pattern again.
    s.arpRate = 5;   // 1/32: 3000 frames
    rig.e.setPerform(0, s);
    runEngine(rig.e, kBlock);
    mark = rig.sine->log.count;
    runEngine(rig.e, 3000 * 4);
    ons = onsOf(*rig.sine, mark);
    REQUIRE(ons.size() >= 3);
    for (size_t i = 2; i < ons.size(); ++i) CHECK(std::labs(ons[i].block - ons[i - 1].block - 47) <= 1);
    // Switched off: the held notes sound together again.
    s.arp = ArpMode::Off;
    rig.e.setPerform(0, s);
    mark = rig.sine->log.count;
    runEngine(rig.e, kBlock * 4);
    CHECK(onsOf(*rig.sine, mark).size() == 3);
    // Notes held on another track end the first track's.
    Rig two;
    giveSine(two.p, 1);
    two.e.setSnapshot(makeSnapshot(two.p, two.takes));
    runEngine(two.e, kBlock * 2);
    FakeSine* second = FakeSine::instances().back();
    two.hold({60, 64});
    runEngine(two.e, kBlock * 2);
    int other[2] = {50, 53};
    two.e.performNotes(1, other, 2, 0.8f, true);
    runEngine(two.e, kBlock * 2);
    CHECK(two.sine->log.countOf(Logged::Off) >= 2);
    CHECK(second->log.countOf(Logged::On) == 2);
}

TEST_CASE("performer: nothing on the audio thread allocates") {
    Rig rig(true, 3840);
    const long before = gAudioAllocs.load();
    PerformSettings s;
    s.strum = StrumMode::Alternate;
    s.slop = 60;
    rig.e.setPerform(0, s);
    rig.e.play();
    for (int i = 0; i < 6; ++i) {
        rig.hold({60, 64, 67, 71, 74});
        runEngine(rig.e, 5000, 256);
        rig.hold({62, 65, 69}, false);
        runEngine(rig.e, 3000, 256);
    }
    s.arp = ArpMode::Random;
    s.arpOctaves = 4;
    s.arpRate = 5;
    rig.e.setPerform(0, s);
    for (int i = 0; i < 6; ++i) {
        rig.hold({60, 64, 67, 71, 74, 77, 81});
        runEngine(rig.e, 7000, 512);
        rig.e.locate(i * 9000);
        rig.letGo();
        runEngine(rig.e, 2000, 256);
    }
    rig.drain();
    CHECK(gAudioAllocs.load() == before);
}

TEST_CASE("benchmark: what the performer itself costs a block") {
    Renderer r;
    LivePerformer perf;
    PerformSettings s;
    s.arp = ArpMode::Random;
    s.arpRate = 5;   // 1/32, the busiest
    s.arpOctaves = 4;
    s.slop = 50;
    perf.configure(r, 0, s);
    const uint8_t notes[7] = {60, 64, 67, 71, 74, 77, 81};
    perf.hold(r, 0, notes, 7, 0.8f, true);
    auto block = [&] {
        perf.before(r);
        perf.after(r);
        r.clearEvents();
    };
    for (int i = 0; i < 2000; ++i) block();
    double best = 1e30;
    for (int run = 0; run < 5; ++run) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 20000; ++i) block();
        const double ns =
            double(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count()) /
            20000.0;
        if (ns < best) best = ns;
    }
    const double blockNs = 1e9 * double(kBlock) / double(kSampleRate);
    std::printf("\n%-50s %8.0f ns/block  %6.3f%% of real time\n\n", "performer, seven notes on a 1/32 arpeggio", best,
                100.0 * best / blockNs);
    CHECK(perf.arpRunning());
    CHECK(best < blockNs);
}
