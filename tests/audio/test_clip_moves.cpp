// SPDX-License-Identifier: GPL-3.0-or-later
// A clip's moves in the renderer (audio/clip_moves.cpp): where each value lands, loops and
// patterns, locks over moves, selectors, the modulation sources' own parameters, modules swapped
// under a move, knobs turned meanwhile, the hand that records, and the same output however the
// callback is sliced and on however many threads.
#include <cmath>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "audio/tape_render.h"
#include "fakes.h"
#include "model/automation.h"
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

// At 120 BPM a tick is 25 frames, a step (240 ticks) 6000 frames, and a bar 96000: 1500 blocks.
constexpr int64_t kFramesPerTick = 25;
constexpr int32_t kStep = kPatternStepTicks;
constexpr int64_t kBar = 4 * kPPQ;
constexpr int kBarBlocks = int(kBar * kFramesPerTick / kBlock);

AutoLane curve(int slot, std::vector<AutoPoint> points, bool hold = false) {
    AutoLane l = newCurve(slot, 0, hold, "");
    l.points = std::move(points);
    return l;
}

// Track 0: the sine and a gain on FX 1, with a bar of one long note at the start of the tape.
Project tape(const std::vector<AutoLane>& lanes) {
    Project p = emptyProject();
    giveSine(p, 0);
    giveGain(p.sounds[0].fx[0], 0.5f);
    Clip& c = addClip(p, 0, 0, kBar);
    c.notes = {note(0, int32_t(kBar) - 10)};
    c.lanes = lanes;
    return p;
}

void giveHold(ModuleState& m, float value) {
    m.id = "test.hold";
    defaultParams(kHoldInfo, m.params.data());
    m.params[0] = value;
}

struct Running {
    explicit Running(const Project& p) : e(registry()) {
        e.setSnapshot(makeSnapshot(p, takes));
        e.play();
    }
    void to(int64_t tick) {
        const int64_t block = tick * kFramesPerTick / kBlock;
        if (block > done) runEngine(e, (block - done) * kBlock);
        done = block;
    }
    FakeSine& sine() { return *FakeSine::instances().back(); }
    FakeGain& gain() { return *FakeGain::instances().back(); }
    TakeStore takes;
    AudioEngine e;
    int64_t done = 0;
};

std::vector<float> perform(const Project& p, int64_t frames, int callback, int threads = 1) {
    TakeStore takes;
    AudioEngine e(registry());
    e.setThreads(threads, ThreadUse::Always);
    e.setSnapshot(makeSnapshot(p, takes));
    e.play();
    return runEngine(e, frames, callback);
}

}  // namespace

TEST_CASE("moves: a curve is followed block by block, and the sound's own value is back after the clip") {
    const Project p = tape({curve(kSlotInstrument, {{0, 0.f}, {int32_t(kBar), 1.f}}), curve(kSlotFx1, {{0, 1.f}, {int32_t(kBar), 0.f}})});
    Running r(p);
    for (int q = 1; q < 8; ++q) {
        r.to(q * kBar / 8);
        CHECK(r.sine().level == doctest::Approx(q / 8.0).epsilon(0.002));
        CHECK(r.gain().gain == doctest::Approx(2.0 - q / 4.0).epsilon(0.002));
    }
    // The steps from block to block are as small as the curve makes them.
    float before = 0.f, worst = 0.f;
    for (int i = 0; i < r.sine().log.count; ++i) {
        const Logged& l = r.sine().log.e[i];
        if (l.kind != Logged::Param || l.block < 2) continue;
        if (before > 0.f) worst = std::max(worst, std::fabs(l.value - before));
        before = l.value;
    }
    CHECK(worst < 1.5f / float(kBarBlocks));
    r.to(kBar + 100);
    CHECK(r.sine().level == 0.5f);
    CHECK(r.gain().gain == 1.f);
}

TEST_CASE("moves: a jump lands on the block edge of the note there, before it") {
    // The note and the jump sit at tick 1450, frame 36250, inside block 566.
    Project p = tape({curve(kSlotInstrument, {{0, 0.2f}, {1450, 0.2f}, {1450, 0.9f}})});
    const_cast<Clip&>(*laneOf(p, 0).clips[0]).notes = {note(1450, 500)};
    Running r(p);
    r.to(kBar / 2);
    const CallLog& log = r.sine().log;
    int at = -1, on = -1;
    for (int i = 0; i < log.count; ++i) {
        if (log.e[i].kind == Logged::Param && log.e[i].value == 0.9f) at = i;
        if (log.e[i].kind == Logged::On) on = i;
    }
    REQUIRE(at >= 0);
    REQUIRE(on > at);
    CHECK(log.e[at].block == 566);
    CHECK(log.e[on].block == 566);
}

TEST_CASE("moves: a selector goes from choice to choice and never between") {
    const Project p = tape({curve(kSlotInstrument, {{0, 0.f}, {960, 1.f}, {1920, 0.25f}}, true)});
    Running r(p);
    r.to(kBar - 10);
    const CallLog& log = r.sine().log;
    for (int i = 0; i < log.count; ++i) {
        if (log.e[i].kind != Logged::Param || log.e[i].block == 0) continue;
        CHECK((log.e[i].value == 0.f || log.e[i].value == 1.f || log.e[i].value == 0.25f));
    }
    CHECK(r.sine().level == 0.25f);
}

TEST_CASE("moves: on a pattern they go round with the loop, and a step's lock wins for its step") {
    Project p = emptyProject();
    giveSine(p, 0);
    Clip& c = addClip(p, 0, 0, 3 * kBar);
    c.loopLength = int32_t(kBar);
    c.steps = 16;
    c.lanes = {curve(kSlotInstrument, {{0, 0.f}, {int32_t(kBar), 1.f}})};
    c = withLock(c, 4, kSlotInstrument, 0, 0.07f);
    Running r(p);
    for (int pass = 0; pass < 3; ++pass) {
        r.to(pass * kBar + 2 * kStep);
        CHECK(r.sine().level == doctest::Approx(2.0 / 16.0).epsilon(0.01));
        r.to(pass * kBar + 4 * kStep + kStep / 2);
        CHECK(r.sine().level == 0.07f);
        r.to(pass * kBar + 8 * kStep);
        CHECK(r.sine().level == doctest::Approx(0.5).epsilon(0.01));
    }
}

TEST_CASE("moves: a knob turned under a move waits for its end, and a stopped tape gives it back") {
    Project p = tape({curve(kSlotInstrument, {{0, 0.8f}})});
    Running r(p);
    r.to(500);
    CHECK(r.sine().level == 0.8f);
    p.sounds[0].instrument.params[0] = 0.3f;
    r.e.setSnapshot(makeSnapshot(p, r.takes));
    r.to(600);
    CHECK(r.sine().level == 0.8f);
    r.e.stop();
    runEngine(r.e, kBlock);
    CHECK(r.sine().level == 0.3f);
}

TEST_CASE("moves: they sleep while another module is in the slot") {
    Project p = tape({});
    AutoLane l = curve(kSlotFx1, {{0, 0.9f}});
    l.module = "test.other";
    const_cast<Clip&>(*laneOf(p, 0).clips[0]).lanes = {l};
    {
        Running r(p);
        r.to(500);
        CHECK(r.gain().gain == 1.f);
    }
    l.module = "test.gain";
    const_cast<Clip&>(*laneOf(p, 0).clips[0]).lanes = {l};
    Running r(p);
    r.to(500);
    CHECK(r.gain().gain == doctest::Approx(1.8f));
}

TEST_CASE("moves: modulation acts on top, and the sources' own parameters move too") {
    // A says 2 x 0.75 - 1 = 0.5 and moves the level by 0.2 of it: 0.1 on top of the curve.
    Project p = tape({curve(kSlotInstrument, {{0, 0.4f}})});
    p.sounds[0].instrument.depth[0] = 0.2f;
    giveHold(p.sounds[0].mod, 0.75f);
    {
        Running r(p);
        r.to(500);
        CHECK(r.sine().level == doctest::Approx(0.5f));
    }
    // A move of A's own value: it says -1 at the start and 1 at the end of the bar.
    const_cast<Clip&>(*laneOf(p, 0).clips[0]).lanes = {curve(kSlotMod, {{0, 0.f}, {int32_t(kBar), 1.f}})};
    {
        Running r(p);
        r.to(kBar / 4);
        CHECK(r.sine().level == doctest::Approx(0.5 - 0.1).epsilon(0.005));
        r.to(kBar * 3 / 4);
        CHECK(r.sine().level == doctest::Approx(0.5 + 0.1).epsilon(0.005));
        r.to(kBar + 100);   // after the clip: A's own 0.75 again
        CHECK(r.sine().level == doctest::Approx(0.6).epsilon(0.005));
    }
    // B's value moved, B moving A: A is 0.5 + 0.5 x B, and the level follows A.
    giveHold(p.sounds[0].mod, 0.5f);
    giveHold(p.sounds[0].modB, 0.5f);
    p.sounds[0].mod.depthB[0] = 0.5f;
    const_cast<Clip&>(*laneOf(p, 0).clips[0]).lanes = {curve(kSlotModB, {{0, 1.f}})};
    {
        Running r(p);
        r.to(500);
        CHECK(r.sine().level == doctest::Approx(0.5 + 0.2 * 1.0));
        r.to(kBar + 100);
        CHECK(r.sine().level == doctest::Approx(0.5));
    }
    // And a move of A under B's hand: the middle of the swing.
    const_cast<Clip&>(*laneOf(p, 0).clips[0]).lanes = {curve(kSlotMod, {{0, 0.25f}})};
    p.sounds[0].modB.params[0] = 0.75f;   // B says 0.5: A's value is 0.25 + 0.25
    Running r(p);
    r.to(500);
    CHECK(r.sine().level == doctest::Approx(0.5));
}

TEST_CASE("moves: a hand holds a parameter over the clip's move, and says where on the tape") {
    Project p = tape({curve(kSlotInstrument, {{0, 0.f}, {int32_t(kBar), 1.f}})});
    giveHold(p.sounds[0].mod, 0.5f);
    Running r(p);
    r.to(960);
    EngineEvent e;
    while (r.e.pollEvent(e)) {}
    r.e.holdParam(0, kSlotInstrument, 0, 0.9f);
    r.e.holdParam(0, kSlotMod, 0, 0.6f);
    r.to(1200);
    CHECK(r.sine().level == 0.9f);
    REQUIRE(r.e.pollEvent(e));
    CHECK(e.type == EngineEventType::ParamHeld);
    CHECK(e.track == 0);
    CHECK(e.slot == kSlotInstrument);
    CHECK(e.note == 0);
    CHECK(e.velocity == 0.9f);
    CHECK(e.frame == 960 * kFramesPerTick);
    REQUIRE(r.e.pollEvent(e));
    CHECK(e.slot == kSlotMod);
    r.e.letParam(0, kSlotInstrument, 0);
    r.to(1920);
    CHECK(r.sine().level == doctest::Approx(0.5).epsilon(0.01));
    REQUIRE(r.e.pollEvent(e));
    CHECK(e.type == EngineEventType::ParamLet);
    CHECK(e.frame == 1200 * kFramesPerTick / kBlock * kBlock);   // the start of that block
    CHECK_FALSE(r.e.pollEvent(e));
    r.e.letParam(0, kSlotInstrument, 0);   // nothing held: nothing said
    r.to(1930);
    CHECK_FALSE(r.e.pollEvent(e));
    // Stopped, a hand still holds.
    r.e.holdParam(0, kSlotInstrument, 0, 0.7f);
    r.e.stop();
    runEngine(r.e, 2 * kBlock);
    CHECK(r.sine().level == 0.7f);
    r.e.letParam(0, kSlotInstrument, 0);
    runEngine(r.e, kBlock);
    CHECK(r.sine().level == 0.5f);
}

TEST_CASE("moves: the same output at any callback size and thread count, offline as live, without a heap") {
    Project p = tape({curve(kSlotInstrument, {{0, 0.1f}, {700, 0.9f}, {900, 0.2f}, {int32_t(kBar), 0.8f}}),
                      curve(kSlotFx1, {{0, 0.9f}, {1111, 0.1f}, {int32_t(kBar), 0.6f}}), curve(kSlotMod, {{0, 0.f}, {int32_t(kBar), 1.f}}),
                      curve(kSlotModB, {{0, 1.f}, {int32_t(kBar), 0.f}})});
    giveHold(p.sounds[0].mod, 0.5f);
    giveHold(p.sounds[0].modB, 0.5f);
    p.sounds[0].instrument.depth[0] = 0.1f;
    p.sounds[0].mod.depthB[0] = 0.3f;
    for (int t = 1; t < 4; ++t) {
        p.sounds[size_t(t)] = p.sounds[0];
        arrangementOf(p).tracks[size_t(t)] = arrangementOf(p).tracks[0];
    }
    const int64_t frames = (kBar + kBar / 4) * kFramesPerTick;
    const long allocs = gAudioAllocs.load(), frees = gAudioFrees.load();
    const std::vector<float> base = perform(p, frames, 64);
    CHECK(gAudioAllocs.load() == allocs);
    CHECK(gAudioFrees.load() == frees);
    for (int cb : {1, 100, 480, 1024}) {
        CAPTURE(cb);
        CHECK(perform(p, frames, cb) == base);
    }
    CHECK(perform(p, frames, 480, 3) == base);
    TakeStore takes;
    std::vector<float> offline;
    renderMix(p, takes, registry(), 0, frames, offline);
    CHECK(offline == base);

    // A print has the instrument's move in it.
    const TakeId printed = printRange(tape({curve(kSlotInstrument, {{0, 0.f}, {int32_t(kBar), 1.f}})}), takes, registry(), 0, 0, kBar, takes);
    REQUIRE(printed != 0);
    const TakePtr t = takes.get(printed);
    int early = 0, late = 0;
    for (int64_t i = 20000; i < 24000; ++i) early = std::max(early, std::abs(int(t->pcm[size_t(i) * 2])));
    for (int64_t i = 68000; i < 72000; ++i) late = std::max(late, std::abs(int(t->pcm[size_t(i) * 2])));
    CHECK(double(late) / early == doctest::Approx(3.0).epsilon(0.05));
}
