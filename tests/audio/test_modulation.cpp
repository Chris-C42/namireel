// SPDX-License-Identifier: GPL-3.0-or-later
// Modulation in the renderer (audio/modulation.h): parameters with a depth follow the track's
// source, nothing changes without one, selectors are left alone, the follower hears the track,
// a synced LFO keeps to the tape, and the realtime rules still hold. Plus what a source costs.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "engines/mod/buoy.h"
#include "engines/mod/gull.h"
#include "engines/mod/wake.h"
#include "fakes.h"

namespace nr {
void registerModulators(ModuleRegistry& registry);   // engines/mod/register.cpp
}

using namespace nr;
using namespace nrtest;

namespace {

// ---- fakes of our own ----

// "test.mod": a source that says what it was given and returns what it is told to.
//   value (0): mode "hold" returns 2 * value - 1;
//   mode (1): hold, ramp (-1 to 1 over 200 blocks, again and again), or wave (a slow sine).
const char* const kFakeModModes[3] = {"hold", "ramp", "wave"};
const PageInfo kFakeModPages[] = {
    {"fake",
     {param("value", "value", 0.5f), selector("mode", "mode", 3, 0, kFakeModModes), kNoParam, kNoParam},
     {kNoParam, kNoParam, kNoParam, kNoParam}},
};
const ModuleInfo kFakeModInfo = {"test.mod", "Test Mod", ModuleKind::Mod, 1, kFakeModPages, "Whatever it is told."};

class FakeMod : public Modulator {
public:
    static constexpr int kKeep = 20000;
    FakeMod() { instances().push_back(this); }
    ~FakeMod() override { instances().erase(std::remove(instances().begin(), instances().end(), this), instances().end()); }
    static Modulator* make() { return new FakeMod; }
    static std::vector<FakeMod*>& instances() {
        static std::vector<FakeMod*> list;
        return list;
    }
    const ModuleInfo& info() const override { return kFakeModInfo; }
    void prepare(double) override {}
    void reset() override { ++resets; }
    void setParam(int index, float value) override {
        if (index == 0) value_ = value;
        if (index == 1) mode_ = stepOf(value, 3);
    }
    bool wantsLevel() const override { return listens; }
    float tick(const ModInput& in) override {
        float v = 2.f * value_ - 1.f;
        if (mode_ == 1) v = float(ticks % 200) / 100.f - 1.f;
        if (mode_ == 2) v = std::sin(0.03f * float(ticks));
        if (ticks < kKeep) {
            out[ticks] = v;
            keys[ticks] = in.keys;
            pre[ticks] = in.levelPre;
            post[ticks] = in.levelPost;
            beat[ticks] = in.clock.beat;
        }
        ++ticks;
        return v;
    }
    bool listens = false;
    int ticks = 0, resets = 0;
    float out[kKeep], pre[kKeep], post[kKeep];
    int keys[kKeep];
    double beat[kKeep];

private:
    float value_ = 0.5f;
    int mode_ = 0;
};

// "test.step": an effect with a continuous parameter (0) and a selector (1) that logs both.
const char* const kStepLabels[3] = {"a", "b", "c"};
const PageInfo kStepPages[] = {
    {"step",
     {param("amount", "amount", 0.5f), selector("mode", "mode", 3, 1, kStepLabels), kNoParam, kNoParam},
     {kNoParam, kNoParam, kNoParam, kNoParam}},
};
const ModuleInfo kStepInfo = {"test.step", "Test Step", ModuleKind::Effect, 1, kStepPages, "Two kinds of knob."};

class FakeStep : public Effect {
public:
    static Effect* make() { return new FakeStep; }
    const ModuleInfo& info() const override { return kStepInfo; }
    void prepare(double) override {}
    void reset() override {}
    void setParam(int index, float value) override { log.add(Logged::Param, index, value, blocks); }
    void process(float*, float*, int, const HostClock&) override { ++blocks; }
    CallLog log;
    long blocks = 0;
};
FakeStep* gLastStep = nullptr;
Effect* makeStep() {
    gLastStep = new FakeStep;
    return gLastStep;
}

const ModuleRegistry& registry() {
    static ModuleRegistry* r = nullptr;
    if (!r) {
        r = new ModuleRegistry;
        r->addInstrument(FakeSine::moduleInfo(), FakeSine::make);
        r->addEffect(FakeGain::moduleInfo(), FakeGain::make);
        r->addEffect(&kStepInfo, makeStep);
        r->addModulator(&kFakeModInfo, FakeMod::make);
        registerModulators(*r);
    }
    return *r;
}

// ---- helpers ----

void giveMod(Project& p, int track, const char* id) {
    ModuleState& m = p.sounds[(size_t)track].mod;
    m.id = id;
    const ModuleInfo* info = registry().find(id);
    REQUIRE(info);
    defaultParams(*info, m.params.data());
}

// One block, as the audio thread; returns the live view after it.
LiveView block(AudioEngine& e) {
    runEngine(e, kBlock, kBlock);
    LiveView live;
    e.readLive(live);
    return live;
}

double beatAt(double frame, double bpm) { return frame / (framesPerTick(bpm) * (double)kPPQ); }

// A few tracks of clips, a loop, automation on track 0's level, and effects.
struct Busy {
    TakeStore takes;
    Project p = emptyProject();
    Busy() {
        Arrangement& a = arrangementOf(p);
        a.bpm = 113.0;
        a.machine = "nami.clean";
        a.loop = true;
        a.loopIn = 960;
        a.loopOut = 6100;
        for (int t = 0; t < 4; ++t) {
            giveSine(p, t);
            Clip& c = addClip(p, t, 0, 7680);
            for (int i = 0; i < 24; ++i) c.notes.push_back(note(i * 320 + t * 40, 250, 50 + t * 5 + (i % 4) * 3, 70 + i));
            if (t == 0) {
                AutoLane lane;
                lane.slot = 0;
                lane.param = 0;
                lane.points = {{0, 0.3f}, {3000, 0.8f}, {7000, 0.4f}};
                c.lanes.push_back(lane);
            }
            giveGain(p.sounds[(size_t)t].fx[0], 0.4f + 0.05f * (float)t);
        }
        giveGain(p.sounds[2].fx[1], 0.6f);
        addRegion(p, 3, sineTake(takes, 220.0, 96000, 0.3f), 0, 96000);
    }
    // Sources on three tracks, each moving something.
    void modulate() {
        giveMod(p, 0, "nami.buoy");
        p.sounds[0].mod.params[Buoy::kRate] = 0.7f;
        p.sounds[0].instrument.depth[0] = 0.6f;        // the level, under automation too
        giveMod(p, 1, "nami.gull");
        p.sounds[1].mod.params[Gull::kSync] = 10.f / 12.f;   // 1/16, locked to the tape
        p.sounds[1].mod.params[Gull::kGlide] = 0.5f;
        p.sounds[1].fx[0].depth[0] = -0.8f;
        giveMod(p, 2, "nami.wake");
        p.sounds[2].fx[1].depth[0] = 0.5f;
        p.sounds[2].instrument.depth[1] = 0.3f;       // "tone": the fake ignores it, the host still sends it
    }
};

// Plays the busy project in the given callback sizes (cycled): a locate, a rate change, a loop,
// and a stop and start on the way.
std::vector<float> perform(const Project& p, const TakeStore& takes, const std::vector<int>& sizes) {
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.locate(500);
    e.play();
    std::vector<float> out;
    size_t turn = 0;
    auto run = [&](int64_t frames) {
        const size_t at = out.size();
        out.resize(at + (size_t)frames * 2);
        int64_t done = 0;
        while (done < frames) {
            const int n = (int)std::min<int64_t>(sizes[turn++ % sizes.size()], frames - done);
            AudioThreadScope audio;
            e.render(out.data() + at + (size_t)done * 2, n, nullptr);
            done += n;
        }
    };
    const int64_t part = 25600;
    run(2 * part);
    e.noteOn(1, 64, 0.9f);
    e.setTapeRate(0.9f);
    run(2 * part);
    e.noteOff(1, 64);
    e.stop();
    e.locate(41000);
    e.setTapeRate(1.f);
    e.play();
    run(2 * part);
    return out;
}

bool same(const std::vector<float>& a, const std::vector<float>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
}

}  // namespace

TEST_CASE("modulation: a parameter with a depth follows the source, base + depth x value, kept within 0..1") {
    Project p = emptyProject();
    giveSine(p, 0);
    giveGain(p.sounds[0].fx[0], 0.4f);
    p.sounds[0].fx[0].depth[0] = 0.5f;
    p.sounds[0].instrument.depth[0] = -1.f;   // the level: 0.5 - value, which leaves 0..1 at the ends
    giveMod(p, 0, "test.mod");
    p.sounds[0].mod.params[1] = 1.f;          // wave
    TakeStore takes;
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    block(e);
    FakeMod* src = FakeMod::instances().back();
    FakeGain* gain = FakeGain::instances().back();
    FakeSine* sine = FakeSine::instances().back();
    REQUIRE(src->ticks == 1);
    bool clampedLow = false, clampedHigh = false;
    for (int k = 1; k < 600; ++k) {
        const LiveView live = block(e);
        REQUIRE(src->ticks == k + 1);
        const float v = src->out[k];
        CAPTURE(k);
        REQUIRE(live.modValue[0] == v);
        REQUIRE(gain->gain == 2.f * modulatedValue(0.4f, 0.5f, v));
        REQUIRE(sine->level == modulatedValue(0.5f, -1.f, v));
        clampedLow = clampedLow || sine->level == 0.f;
        clampedHigh = clampedHigh || sine->level == 1.f;
    }
    CHECK(clampedLow);    // 0.5 - 1 and 0.5 + 1 were held to the ends
    CHECK(clampedHigh);

    // The source's own parameters reach it through snapshots and through setParam.
    p.sounds[0].mod.params[1] = 0.f;   // hold
    p.sounds[0].mod.params[0] = 0.75f;
    e.setSnapshot(makeSnapshot(p, takes));
    block(e);
    CHECK(src->out[src->ticks - 1] == 0.5f);
    CHECK(gain->gain == 2.f * modulatedValue(0.4f, 0.5f, 0.5f));
    e.setParam(0, kSlotMod, 0, 1.f);
    block(e);
    CHECK(src->out[src->ticks - 1] == 1.f);
    CHECK(gain->gain == doctest::Approx(2.f * 0.9f));
    // The base moved by hand (as a knob, or the play surface's offset) is modulated too.
    e.setParam(0, kSlotFx1, 0, 0.2f);
    block(e);
    CHECK(gain->gain == doctest::Approx(2.f * 0.7f));
}

TEST_CASE("modulation: without a source, or with every depth 0, the sound is bit for bit what it was") {
    Busy plain;
    const std::vector<float> base = perform(plain.p, plain.takes, {64});
    float peak = 0.f;
    for (float v : base) peak = std::max(peak, std::fabs(v));
    REQUIRE(peak > 0.1f);

    // Sources everywhere, no depths.
    Busy sources;
    for (int t = 0; t < kTracks; ++t) giveMod(sources.p, t, t % 3 == 0 ? "nami.buoy" : (t % 3 == 1 ? "nami.gull" : "nami.wake"));
    CHECK(same(perform(sources.p, sources.takes, {64}), base));

    // Depths, but no source.
    Busy depths;
    depths.modulate();
    for (int t = 0; t < kTracks; ++t) depths.p.sounds[(size_t)t].mod = ModuleState();
    CHECK(same(perform(depths.p, depths.takes, {64}), base));

    // Depths, and the sources switched off.
    Busy off;
    off.modulate();
    for (int t = 0; t < kTracks; ++t) off.p.sounds[(size_t)t].mod.on = false;
    CHECK(same(perform(off.p, off.takes, {64}), base));

    // And with them on, it really is different.
    Busy on;
    on.modulate();
    CHECK_FALSE(same(perform(on.p, on.takes, {64}), base));
}

TEST_CASE("modulation: the same output whatever the callback size, and offline the same as realtime") {
    Busy busy;
    busy.modulate();
    const std::vector<float> base = perform(busy.p, busy.takes, {64});
    for (const std::vector<int>& sizes : std::vector<std::vector<int>>{{100}, {512}, {1, 37, 64, 255, 480, 1024, 3}}) {
        CAPTURE(sizes[0]);
        CHECK(same(perform(busy.p, busy.takes, sizes), base));
    }
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(busy.p, busy.takes));
    e.locate(3000);
    e.play();
    const std::vector<float> realtime = runEngine(e, 96000, 480);
    std::vector<float> offline;
    renderMix(busy.p, busy.takes, registry(), 3000, 3000 + 96000, offline);
    CHECK(same(offline, realtime));
}

TEST_CASE("modulation: selectors are never modulated") {
    Project p = emptyProject();
    giveSine(p, 0);
    ModuleState& fx = p.sounds[0].fx[0];
    fx.id = "test.step";
    defaultParams(kStepInfo, fx.params.data());
    fx.depth[0] = 0.5f;
    fx.depth[1] = 1.f;   // a depth on the selector: ignored
    giveMod(p, 0, "test.mod");
    p.sounds[0].mod.params[1] = 1.f;   // ramp
    TakeStore takes;
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    runEngine(e, 300 * kBlock, kBlock);
    REQUIRE(gLastStep);
    int amount = 0, mode = 0;
    for (int i = 0; i < gLastStep->log.count; ++i) {
        const Logged& l = gLastStep->log.e[i];
        if (l.kind != Logged::Param) continue;
        if (l.note == 0) ++amount;
        if (l.note == 1) {
            ++mode;
            CHECK(l.value == 0.5f);   // only ever its own value, from when it was loaded
        }
    }
    CHECK(amount > 250);
    CHECK(mode == 1);
}

TEST_CASE("modulation: a parameter whose depth goes back to 0, or whose source goes, gets its own value back") {
    Project p = emptyProject();
    giveSine(p, 0);
    giveGain(p.sounds[0].fx[0], 0.3f);
    p.sounds[0].fx[0].depth[0] = 0.5f;
    giveMod(p, 0, "test.mod");
    p.sounds[0].mod.params[0] = 1.f;   // holds +1
    TakeStore takes;
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    block(e);
    FakeGain* gain = FakeGain::instances().back();
    CHECK(gain->gain == doctest::Approx(2.f * 0.8f));
    p.sounds[0].fx[0].depth[0] = 0.f;
    e.setSnapshot(makeSnapshot(p, takes));
    block(e);
    CHECK(gain->gain == 2.f * 0.3f);   // exactly its own value
    p.sounds[0].fx[0].depth[0] = -0.25f;
    e.setSnapshot(makeSnapshot(p, takes));
    block(e);
    CHECK(gain->gain == doctest::Approx(2.f * 0.05f));
    p.sounds[0].mod = ModuleState();
    e.setSnapshot(makeSnapshot(p, takes));
    const LiveView live = block(e);
    CHECK(gain->gain == 2.f * 0.3f);
    CHECK(live.modValue[0] == 0.f);
    // A new instance of the effect (swapped in) is modulated from its first block.
    giveMod(p, 0, "test.mod");
    p.sounds[0].mod.params[0] = 1.f;
    p.sounds[0].fx[0].id = "test.step";
    defaultParams(kStepInfo, p.sounds[0].fx[0].params.data());
    p.sounds[0].fx[0].depth[0] = 0.25f;
    e.setSnapshot(makeSnapshot(p, takes));
    block(e);
    REQUIRE(gLastStep);
    const Logged* last = gLastStep->log.last(Logged::Param);
    REQUIRE(last);
    CHECK(last->note == 0);
    CHECK(last->value == doctest::Approx(0.75f));
}

TEST_CASE("modulation: the source hears the track's notes and its level, before and after the effects") {
    Project p = emptyProject();
    giveSine(p, 0);
    giveGain(p.sounds[0].fx[0], 0.125f);   // x 0.25 after the effects
    giveMod(p, 0, "test.mod");
    Clip& c = addClip(p, 0, 0, 3840);
    c.notes.push_back(note(960, 960, 69, 127));
    TakeStore takes;
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    block(e);
    FakeMod* src = FakeMod::instances().back();
    src->listens = true;   // as a follower would
    e.setSnapshot(makeSnapshot(p, takes));   // the renderer asks again when the sound changes
    e.noteOn(0, 72, 1.f);                    // live
    block(e);
    const int liveAt = src->ticks - 1;
    CHECK(src->keys[liveAt] == 1);
    for (int k = 0; k < 20; ++k) block(e);
    // One block late: the peak of the block before, 0.5 x 1 x 0.5 = 0.25 (a block may miss the crest).
    const int k = src->ticks - 1;
    CHECK(src->pre[k] <= 0.25f);
    CHECK(src->pre[k] > 0.2f);
    CHECK(src->post[k] == doctest::Approx(0.25f * src->pre[k]));
    e.noteOff(0, 72);
    block(e);
    block(e);
    block(e);
    CHECK(src->pre[src->ticks - 1] == 0.f);   // a silent track is heard as silence
    // A clip's note counts as a key in the block it starts.
    e.play();
    int keyed = -1;
    for (int b = 0; b < 600 && keyed < 0; ++b) {
        block(e);
        if (src->keys[src->ticks - 1] > 0) keyed = src->ticks - 1;
    }
    REQUIRE(keyed >= 0);
    const double fpt = framesPerTick(120.0);
    CHECK(src->beat[keyed] * kPPQ * fpt <= 960.0 * fpt);
    CHECK(src->beat[keyed] * kPPQ * fpt > 960.0 * fpt - 2.0 * kBlock);
}

TEST_CASE("modulation: Wake follows the track's level, and lets go when it stops") {
    Project p = emptyProject();
    giveSine(p, 0);
    giveGain(p.sounds[0].fx[0], 0.125f);
    giveMod(p, 0, "nami.wake");
    TakeStore takes;
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.noteOn(0, 45, 1.f);   // 110 Hz: a crest every 3.4 blocks, which the release rides over
    LiveView live;
    for (int k = 0; k < 600; ++k) live = block(e);
    // A level of 0.25 is -12 dBFS: on the -48 .. 0 scale, 0.75.
    CHECK(live.modValue[0] == doctest::Approx((48.0 - 12.04) / 48.0).epsilon(0.02));
    // After the effects (x 0.25, another -12 dB): 0.5.
    p.sounds[0].mod.params[Wake::kListen] = 1.f;
    e.setSnapshot(makeSnapshot(p, takes));
    for (int k = 0; k < 600; ++k) live = block(e);
    CHECK(live.modValue[0] == doctest::Approx((48.0 - 24.08) / 48.0).epsilon(0.03));
    e.noteOff(0, 45);
    for (int k = 0; k < 1500; ++k) live = block(e);
    CHECK(live.modValue[0] < 0.01f);
}

TEST_CASE("modulation: a synced Buoy is where the tape says, across loops and a locate") {
    Project p = emptyProject();
    Arrangement& a = arrangementOf(p);
    a.bpm = 132.0;
    a.loop = true;
    a.loopIn = 1000;     // not on a bar line, nor on the block grid: 1.4 s
    a.loopOut = 4001;
    giveSine(p, 0);
    giveGain(p.sounds[0].fx[0], 0.5f);
    p.sounds[0].fx[0].depth[0] = 0.5f;
    giveMod(p, 0, "nami.buoy");
    p.sounds[0].mod.params[Buoy::kSync] = 4.f / 12.f;   // 1 bar
    TakeStore takes;
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.locate(1234);
    e.play();
    double pos = 1234.0;
    int wraps = 0;
    FakeGain* gain = nullptr;
    auto check = [&](int blocks) {
        for (int k = 0; k < blocks; ++k) {
            const LiveView live = block(e);
            if (!gain) gain = FakeGain::instances().back();
            const float want = Buoy::shapeAt(Buoy::kSine, float(std::fmod(beatAt(pos, 132.0) / 4.0, 1.0)));
            CAPTURE(pos);
            REQUIRE(live.modValue[0] == doctest::Approx(want).epsilon(1e-5));
            REQUIRE(gain->gain == doctest::Approx(2.f * modulatedValue(0.5f, 0.5f, want)).epsilon(1e-5));
            if (live.tapePos < pos) ++wraps;
            pos = live.tapePos;
        }
    };
    check(3000);   // 4 s: in to the loop's end at 1.9 s, then round it
    CHECK(wraps >= 2);
    e.locate(500000);
    pos = 500000.0;
    check(500);
}

TEST_CASE("modulation: a print carries the instrument's modulation") {
    Project p = emptyProject();
    giveSine(p, 0);
    p.sounds[0].instrument.params[0] = 0.5f;
    Clip& c = addClip(p, 0, 0, 7680);
    c.notes.push_back(note(0, 7680, 57, 127));
    TakeStore takes;
    const TakeId flat = printRange(p, takes, registry(), 0, 0, 7680, takes);
    giveMod(p, 0, "nami.buoy");
    p.sounds[0].mod.params[Buoy::kRate] = 2.f / 3.f;   // 2 Hz
    p.sounds[0].instrument.depth[0] = 0.5f;
    const TakeId moving = printRange(p, takes, registry(), 0, 0, 7680, takes);
    REQUIRE(flat != 0);
    REQUIRE(moving != 0);
    // The level over 20 ms windows: steady without modulation, swinging with it.
    auto swing = [&](TakeId id) {
        const TakePtr t = takes.get(id);
        float lo = 1e9f, hi = 0.f;
        const int64_t win = 960;
        for (int64_t w = 1; w + 1 < t->frames() / win; ++w) {
            float pk = 0.f;
            for (int64_t i = w * win; i < (w + 1) * win; ++i) pk = std::max(pk, std::fabs((float)t->pcm[(size_t)i * 2]));
            lo = std::min(lo, pk);
            hi = std::max(hi, pk);
        }
        return hi / std::max(lo, 1.f);
    };
    CHECK(swing(flat) < 1.05f);
    CHECK(swing(moving) > 2.5f);   // level 0.5 +- 0.5: from nearly nothing to twice
}

TEST_CASE("modulation: nothing is allocated or freed on the audio thread") {
    const long allocs = gAudioAllocs.load(), frees = gAudioFrees.load();
    Busy busy;
    busy.modulate();
    perform(busy.p, busy.takes, {64});
    perform(busy.p, busy.takes, {1, 37, 64, 255, 480, 1024, 3});
    {
        AudioEngine e(registry());
        Project p = busy.p;
        e.setSnapshot(makeSnapshot(p, busy.takes));
        e.play();
        const char* ids[4] = {"nami.buoy", "", "nami.gull", "nami.wake"};
        for (int i = 0; i < 40; ++i) {
            giveMod(p, i % 8, ids[i % 4][0] ? ids[i % 4] : "test.mod");
            if (i % 4 == 1) p.sounds[(size_t)(i % 8)].mod = ModuleState();
            p.sounds[(size_t)(i % 8)].fx[0].depth[0] = 0.1f * (float)(i % 7) - 0.3f;
            p.sounds[(size_t)(i % 8)].instrument.depth[0] = i % 3 ? 0.f : 0.4f;
            e.setSnapshot(makeSnapshot(p, busy.takes));
            e.noteOn(i % 8, 50 + i, 0.6f);
            runEngine(e, 1000, i % 2 ? 100 : 512);
        }
        e.collectGarbage();
    }
    CHECK(gAudioAllocs.load() == allocs);
    CHECK(gAudioFrees.load() == frees);
}

TEST_CASE("benchmark: what an active source costs the renderer") {
    // Eight tracks of the fake sine and gain, so the modules' own reaction to a moving value
    // costs next to nothing and what is measured is the host's side: the source's tick and the
    // targets it sends. Best of five runs each way.
    const int seconds = 10;
    auto timeIt = [&](bool withMod) {
        double best = 1e9;
        for (int run = 0; run < 5; ++run) {
            Project p = emptyProject();
            for (int t = 0; t < kTracks; ++t) {
                giveSine(p, t);
                giveGain(p.sounds[(size_t)t].fx[0]);
                giveGain(p.sounds[(size_t)t].fx[1]);
                if (withMod) {
                    giveMod(p, t, "nami.buoy");
                    p.sounds[(size_t)t].mod.params[Buoy::kSync] = 6.f / 12.f;
                    p.sounds[(size_t)t].instrument.depth[0] = 0.3f;
                    p.sounds[(size_t)t].fx[0].depth[0] = 0.3f;
                    p.sounds[(size_t)t].fx[1].depth[0] = -0.3f;
                }
            }
            TakeStore takes;
            AudioEngine e(registry());
            e.setSnapshot(makeSnapshot(p, takes));
            for (int t = 0; t < kTracks; ++t) e.noteOn(t, 48 + t, 0.5f);
            e.play();
            std::vector<float> buf(512 * 2);
            const auto began = std::chrono::steady_clock::now();
            for (int64_t done = 0; done < (int64_t)seconds * kSampleRate; done += 512) e.render(buf.data(), 512, nullptr);
            best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
        }
        return best;
    };
    const double without = timeIt(false), with = timeIt(true);
    const double perSource = (with - without) / kTracks / seconds * 100.0;
    std::printf("[benchmark] modulation: 8 tracks %.4f s without, %.4f s with a synced Buoy and 3 targets each, "
                "for %d s of audio: %.4f%% of real time a source\n",
                without, with, seconds, perSource);
    CHECK(perSource < 0.05);
}

TEST_CASE("benchmark: what a moving value costs real modules (Tide's cutoff, Sluice's cutoff)") {
    // Not the source's cost: what the modules spend following a value that changes every
    // block. Four voices of Tide into Sluice, a 2 Hz Buoy on both cutoffs, best of five.
    static ModuleRegistry real;
    if (real.count(ModuleKind::Synth) == 0) registerBuiltinModules(real);
    const int seconds = 10;
    auto timeIt = [&](bool withMod) {
        double best = 1e9;
        for (int run = 0; run < 5; ++run) {
            Project p = emptyProject();
            ModuleState& inst = p.sounds[0].instrument;
            inst.id = "nami.tide";
            defaultParams(*real.find("nami.tide"), inst.params.data());
            ModuleState& fx = p.sounds[0].fx[0];
            fx.id = "nami.sluice";
            defaultParams(*real.find("nami.sluice"), fx.params.data());
            if (withMod) {
                p.sounds[0].mod.id = "nami.buoy";
                defaultParams(Buoy::moduleInfo(), p.sounds[0].mod.params.data());
                p.sounds[0].mod.params[Buoy::kRate] = 2.f / 3.f;
                inst.depth[1] = 0.3f;   // Tide's cutoff
                fx.depth[0] = 0.3f;     // Sluice's cutoff
            }
            TakeStore takes;
            AudioEngine e(real);
            e.setSnapshot(makeSnapshot(p, takes));
            for (int n = 0; n < 4; ++n) e.noteOn(0, 48 + 4 * n, 0.7f);
            std::vector<float> buf(512 * 2);
            const auto began = std::chrono::steady_clock::now();
            for (int64_t done = 0; done < (int64_t)seconds * kSampleRate; done += 512) e.render(buf.data(), 512, nullptr);
            best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
        }
        return best;
    };
    const double without = timeIt(false), with = timeIt(true);
    std::printf("[benchmark] modulation, real modules: Tide x4 into Sluice %.3f%% of real time still, %.3f%% with "
                "both cutoffs swept: +%.3f%%\n",
                100.0 * without / seconds, 100.0 * with / seconds, 100.0 * (with - without) / seconds);
    CHECK(with < 2.0 * without + 0.01 * seconds);
}
