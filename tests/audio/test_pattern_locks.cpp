// SPDX-License-Identifier: GPL-3.0-or-later
// A pattern clip's step locks in the renderer (audio/pattern_locks.cpp): each lock holds for its
// step, arrives on the block edge where the step's notes start and before them, falls back to
// the sound's own value, lets modulation act on top, stops with the clip and the tape, comes
// out the same however the callback is sliced, and goes into a print and a bounce.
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

// "test.hold": a modulation source that returns 2 * value - 1, whatever happens.
const PageInfo kHoldPages[] = {
    {"hold", {param("value", "value", 0.5f), kNoParam, kNoParam, kNoParam}, {kNoParam, kNoParam, kNoParam, kNoParam}},
};
const ModuleInfo kHoldInfo = {"test.hold", "Test Hold", ModuleKind::Mod, 1, kHoldPages, "Says one thing."};

class Hold : public Modulator {
public:
    static Modulator* make() { return new Hold; }
    const ModuleInfo& info() const override { return kHoldInfo; }
    void prepare(double) override {}
    void reset() override {}
    void setParam(int index, float value) override {
        if (index == 0) value_ = value;
    }
    float tick(const ModInput&) override { return 2.f * value_ - 1.f; }

private:
    float value_ = 0.5f;
};

const ModuleRegistry& registry() {
    static ModuleRegistry* r = nullptr;
    if (!r) {
        r = new ModuleRegistry;
        r->addInstrument(FakeSine::moduleInfo(), FakeSine::make);
        r->addEffect(FakeGain::moduleInfo(), FakeGain::make);
        r->addModulator(&kHoldInfo, Hold::make);
    }
    return *r;
}

// At 120 BPM a tick is 25 frames, a step (240 ticks) 6000 frames, and a bar 96000.
constexpr int64_t kFramesPerTick = 25;
constexpr int32_t kStep = kPatternStepTicks;
constexpr int64_t kBar = 4 * kPPQ;

// Track 0: the sine, a gain on FX 1, and a 16-step pattern starting `start` ticks in, two
// passes long, with a note on steps 1, 5, and 9 and a lock on step 5's level (0.9) and on
// step 9's gain (0.25).
Project patternProject(int64_t start) {
    Project p = emptyProject();
    giveSine(p, 0);
    giveGain(p.sounds[0].fx[0], 0.5f);
    Clip& c = addClip(p, 0, start, 2 * kBar);
    c.loopLength = int32_t(kBar);
    c.steps = 16;
    c.notes = {note(0, kStep - 40), note(4 * kStep, kStep - 40), note(8 * kStep, kStep - 40)};
    c = withLock(c, 4, kSlotInstrument, 0, 0.9f);
    c = withLock(c, 8, kSlotFx1, 0, 0.25f);
    return p;
}

// The block a tape frame falls in, playing from frame 0.
long blockOf(int64_t frame) { return long(frame / kBlock); }

// Index in the log of the first entry of a kind at or after `from` that matches.
int find(const CallLog& log, Logged::Kind kind, int from, float value = -100.f) {
    for (int i = from; i < log.count; ++i)
        if (log.e[i].kind == kind && (value < -10.f || log.e[i].value == value)) return i;
    return -1;
}

std::vector<float> perform(const Project& p, const TakeStore& takes, int64_t frames, int callback) {
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    return runEngine(e, frames, callback);
}

}  // namespace

TEST_CASE("pattern locks: a lock holds for its step, set on the edge its notes start on and before them") {
    // The pattern starts 10 ticks in, so step 5 starts at frame 24250, inside block 378.
    const int64_t start = 10;
    Project p = patternProject(start);
    TakeStore takes;
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    runEngine(e, 4 * kBar * kFramesPerTick);
    FakeSine* sine = FakeSine::instances().back();
    FakeGain* gain = FakeGain::instances().back();
    const CallLog& log = sine->log;

    const int64_t step5 = (start + 4 * kStep) * kFramesPerTick, step6 = (start + 5 * kStep) * kFramesPerTick;
    REQUIRE(blockOf(step5) == 378);
    const int lock = find(log, Logged::Param, 0, 0.9f);
    REQUIRE(lock >= 0);
    CHECK(log.e[lock].block == blockOf(step5));
    // The note of that step starts on the same edge, after the lock.
    const int on = find(log, Logged::On, find(log, Logged::On, 0) + 1);
    REQUIRE(on > lock);
    CHECK(log.e[on].block == blockOf(step5));
    // The next step has no lock: the sound's own value comes back on its edge.
    const int back = find(log, Logged::Param, lock + 1);
    REQUIRE(back > lock);
    CHECK(log.e[back].value == 0.5f);
    CHECK(log.e[back].block == blockOf(step6));
    // The second pass does it again, a bar later.
    const int again = find(log, Logged::Param, back + 1, 0.9f);
    REQUIRE(again > back);
    CHECK(log.e[again].block == blockOf(step5 + kBar * kFramesPerTick));
    // The effect's lock on step 9: the gain is told 0.25 on its edge and 0.5 after.
    const int64_t step9 = (start + 8 * kStep) * kFramesPerTick;
    const int g = find(gain->log, Logged::Param, 0, 0.25f);
    REQUIRE(g >= 0);
    CHECK(gain->log.e[g].block == blockOf(step9));
    const int gBack = find(gain->log, Logged::Param, g + 1, 0.5f);
    REQUIRE(gBack > g);
    CHECK(gain->log.e[gBack].block == blockOf(step9 + kStep * kFramesPerTick));
    // After the clip, nothing is held.
    CHECK(sine->level == 0.5f);
    CHECK(gain->gain == 1.f);
}

TEST_CASE("pattern locks: a step on a block edge, and the sound in a locked step") {
    // Starting at tick 0, step 5 starts exactly on the edge of block 375.
    Project p = patternProject(0);
    TakeStore takes;
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    runEngine(e, 374 * kBlock);
    FakeSine* sine = FakeSine::instances().back();
    CHECK(sine->level == 0.5f);
    runEngine(e, kBlock);   // block 374: still step 4
    CHECK(sine->level == 0.5f);
    runEngine(e, kBlock);   // block 375: step 5
    CHECK(sine->level == 0.9f);

    // Louder in the locked step than in the first: 0.9 against 0.5, the same note and velocity.
    const std::vector<float> out = perform(p, takes, kBar * kFramesPerTick, 64);
    const float first = peakOf(out, 200, 4000), fifth = peakOf(out, 4 * kStep * kFramesPerTick + 200, 4 * kStep * kFramesPerTick + 4000);
    CHECK(fifth / first == doctest::Approx(0.9 / 0.5).epsilon(0.01));
}

TEST_CASE("pattern locks: a knob turned in a locked step is kept for after it; stopping lets go") {
    Project p = patternProject(0);
    TakeStore takes;
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.locate(4 * kStep * kFramesPerTick + 10 * kBlock);   // a step is 93.75 blocks
    e.play();
    runEngine(e, 4 * kBlock);
    FakeSine* sine = FakeSine::instances().back();
    CHECK(sine->level == 0.9f);
    e.setParam(0, kSlotInstrument, 0, 0.3f);
    runEngine(e, 4 * kBlock);
    CHECK(sine->level == 0.9f);   // the lock holds
    runEngine(e, 90 * kBlock);    // into step 6
    CHECK(sine->level == 0.3f);   // the knob, kept for afterwards

    // Stopping inside a locked step gives the sound's own value back.
    e.locate(4 * kStep * kFramesPerTick + 10 * kBlock);
    runEngine(e, 2 * kBlock);
    CHECK(sine->level == 0.9f);
    e.stop();
    runEngine(e, kBlock);
    CHECK(sine->level == 0.3f);
}

TEST_CASE("pattern locks: modulation moves a locked value as it moves the sound's own") {
    Project p = patternProject(0);
    ModuleState& m = p.sounds[0].mod;
    m.id = "test.hold";
    defaultParams(kHoldInfo, m.params.data());
    m.params[0] = 0.75f;                       // the source says +0.5
    p.sounds[0].instrument.depth[0] = 0.2f;    // the level moves by 0.2 x 0.5
    TakeStore takes;
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    runEngine(e, 2 * kBlock);
    FakeSine* sine = FakeSine::instances().back();
    CHECK(sine->level == doctest::Approx(0.6f));   // 0.5 + 0.1
    e.locate(4 * kStep * kFramesPerTick + 10 * kBlock);
    runEngine(e, 2 * kBlock);
    CHECK(sine->level == doctest::Approx(1.f));    // 0.9 + 0.1
    p.sounds[0].instrument.depth[0] = -0.4f;
    e.setSnapshot(makeSnapshot(p, takes));
    runEngine(e, 2 * kBlock);
    CHECK(sine->level == doctest::Approx(0.7f));   // 0.9 - 0.2
}

TEST_CASE("pattern locks: the same output however the callback is sliced, and offline the same as live") {
    Project p = patternProject(10);
    // Locks on most steps, of both slots, and a second track with a plain clip.
    Clip& c = const_cast<Clip&>(*laneOf(p, 0).clips[0]);
    for (int i = 0; i < 16; i += 3) c = withLock(c, i, kSlotInstrument, 0, 0.1f + 0.05f * float(i));
    for (int i = 1; i < 16; i += 4) c = withLock(c, i, kSlotFx1, 0, 0.2f + 0.04f * float(i));
    giveSine(p, 1);
    Clip& plain = addClip(p, 1, 0, 2 * kBar);
    plain.notes = {note(100, 2000, 64), note(3000, 900, 67)};
    TakeStore takes;
    const int64_t frames = 3 * kBar * kFramesPerTick;
    const long allocs = gAudioAllocs.load(), frees = gAudioFrees.load();
    const std::vector<float> base = perform(p, takes, frames, 64);
    CHECK(gAudioAllocs.load() == allocs);   // nothing allocated or freed while rendering
    CHECK(gAudioFrees.load() == frees);
    for (int cb : {100, 1, 37, 480, 1024}) {
        CAPTURE(cb);
        CHECK(perform(p, takes, frames, cb) == base);
    }
    std::vector<float> offline;
    renderMix(p, takes, registry(), 0, frames, offline);
    CHECK(offline == base);
}

TEST_CASE("pattern locks: a print carries the instrument's locks, and a bounce every lock") {
    Project p = patternProject(0);
    TakeStore takes;
    const TakeId printed = printRange(p, takes, registry(), 0, 0, 2 * kBar, takes);
    REQUIRE(printed != 0);
    const TakePtr t = takes.get(printed);
    auto peak = [](const TakePtr& take, int64_t from, int64_t to) {
        float pk = 0.f;
        for (int64_t i = from; i < to; ++i) pk = std::max(pk, std::fabs((float)take->pcm[(size_t)i * 2]));
        return pk;
    };
    const int64_t s = kStep * kFramesPerTick;
    const float one = peak(t, 200, 4000), five = peak(t, 4 * s + 200, 4 * s + 4000), nine = peak(t, 8 * s + 200, 8 * s + 4000);
    CHECK(five / one == doctest::Approx(0.9 / 0.5).epsilon(0.02));
    CHECK(nine / one == doctest::Approx(1.0).epsilon(0.02));   // the effect is not in a print
    // The second pass too.
    CHECK(peak(t, 4 * s + 96000 + 200, 4 * s + 96000 + 4000) / one == doctest::Approx(0.9 / 0.5).epsilon(0.02));

    const TakeId bounced = bounceRange(p, takes, registry(), 3, 0, 2 * kBar * kFramesPerTick, takes);
    REQUIRE(bounced != 0);
    const TakePtr b = takes.get(bounced);
    const float bOne = peak(b, 200, 4000), bFive = peak(b, 4 * s + 200, 4 * s + 4000), bNine = peak(b, 8 * s + 200, 8 * s + 4000);
    CHECK(bFive / bOne == doctest::Approx(0.9 / 0.5).epsilon(0.02));
    CHECK(bNine / bOne == doctest::Approx(0.5).epsilon(0.02));   // the gain at 0.25: half
}

TEST_CASE("pattern locks: an ordinary clip's lane with no value leaves the parameter alone") {
    Project p = emptyProject();
    giveSine(p, 0);
    Clip& c = addClip(p, 0, 0, kBar);
    c.notes = {note(0, int32_t(kBar) - 10)};
    AutoLane lane;
    lane.slot = 0;
    lane.param = 0;
    lane.points = {{0, kNoLock}, {int32_t(kBar / 2), kNoLock}, {int32_t(kBar / 2), 0.8f}, {int32_t(kBar), 0.8f}};
    c.lanes.push_back(lane);
    TakeStore takes;
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    runEngine(e, kBlock);
    FakeSine* sine = FakeSine::instances().back();
    const int told = sine->log.countOf(Logged::Param);   // what it was loaded with
    runEngine(e, 100 * kBlock);
    CHECK(sine->level == 0.5f);
    CHECK(sine->log.countOf(Logged::Param) == told);
    runEngine(e, (kBar / 2) * kFramesPerTick);
    CHECK(sine->level == 0.8f);
}
