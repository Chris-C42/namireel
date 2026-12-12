// SPDX-License-Identifier: GPL-3.0-or-later
// Two modulation sources per track (audio/modulation.h): A and B sum on a parameter, B moves
// A's own parameters and A follows, nothing can loop, tracks with one source or none sound
// exactly as before (a render hash taken from the wave 4 renderer), the output does not depend
// on how the callbacks cut the stream, print and mixdown carry B, nothing is allocated, and what
// a second source costs.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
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
#include "model/project_io.h"

namespace nr {
void registerModulators(ModuleRegistry& registry);   // engines/mod/register.cpp
}

using namespace nr;
using namespace nrtest;

namespace {

// "test.src": a source that holds the value it is told (parameter 0 is 2 * value - 1), or
// ramps, and logs every parameter it is sent, so B's moves on it can be seen.
const char* const kSrcModes[2] = {"hold", "ramp"};
const PageInfo kSrcPages[] = {
    {"src",
     {param("value", "value", 0.5f), selector("mode", "mode", 2, 0, kSrcModes), param("speed", "speed", 0.5f), kNoParam},
     {kNoParam, kNoParam, kNoParam, kNoParam}},
};
const ModuleInfo kSrcInfo = {"test.src", "Test Source", ModuleKind::Mod, 1, kSrcPages, "Holds what it is told."};

class FakeSrc : public Modulator {
public:
    FakeSrc() { instances().push_back(this); }
    ~FakeSrc() override { instances().erase(std::remove(instances().begin(), instances().end(), this), instances().end()); }
    static Modulator* make() { return new FakeSrc; }
    static std::vector<FakeSrc*>& instances() {
        static std::vector<FakeSrc*> list;
        return list;
    }
    const ModuleInfo& info() const override { return kSrcInfo; }
    void prepare(double) override {}
    void reset() override {}
    void setParam(int index, float value) override {
        if (index == 0) value_ = value;
        if (index == 1) mode_ = stepOf(value, 2);
        if (index == 2) speed_ = value;
        log.add(Logged::Param, index, value, ticks);
    }
    float tick(const ModInput&) override {
        float v = 2.f * value_ - 1.f;
        if (mode_ == 1) v = float(ticks % 100) / 50.f - 1.f;
        ++ticks;
        last = v;
        return v;
    }
    CallLog log;
    long ticks = 0;
    float last = 0.f;
    float speed_ = 0.5f;

private:
    float value_ = 0.5f;
    int mode_ = 0;
};

const ModuleRegistry& registry() {
    static ModuleRegistry* r = nullptr;
    if (!r) {
        r = new ModuleRegistry;
        r->addInstrument(FakeSine::moduleInfo(), FakeSine::make);
        r->addEffect(FakeGain::moduleInfo(), FakeGain::make);
        r->addModulator(&kSrcInfo, FakeSrc::make);
        registerModulators(*r);
    }
    return *r;
}

void giveSource(ModuleState& m, const char* id) {
    m.id = id;
    defaultParams(*registry().find(id), m.params.data());
}

LiveView block(AudioEngine& e) {
    runEngine(e, kBlock, kBlock);
    LiveView live;
    e.readLive(live);
    return live;
}

bool same(const std::vector<float>& a, const std::vector<float>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
}

uint64_t fnv(const std::vector<float>& v) {
    uint64_t h = 1469598103934665603ull;
    const unsigned char* b = reinterpret_cast<const unsigned char*>(v.data());
    for (size_t i = 0; i < v.size() * sizeof(float); ++i) {
        h ^= b[i];
        h *= 1099511628211ull;
    }
    return h;
}

// ---- the tape the hash was taken from: one source on four tracks, no clips ----

Project oneSourceProject(TakeStore& takes) {
    Project p = emptyProject();
    Arrangement& a = arrangementOf(p);
    a.bpm = 117.0;
    for (int t = 0; t < 4; ++t) {
        giveSine(p, t);
        giveGain(p.sounds[(size_t)t].fx[0], 0.45f + 0.05f * (float)t);
        giveGain(p.sounds[(size_t)t].fx[1], 0.5f);
    }
    giveSource(p.sounds[0].mod, "nami.buoy");
    p.sounds[0].mod.params[Buoy::kRate] = 0.7f;
    p.sounds[0].mod.params[Buoy::kShape] = 0.25f;
    p.sounds[0].instrument.depth[0] = 0.6f;
    p.sounds[0].fx[0].depth[0] = -0.4f;
    giveSource(p.sounds[1].mod, "nami.gull");
    p.sounds[1].mod.params[Gull::kSync] = 10.f / 12.f;
    p.sounds[1].fx[0].depth[0] = -0.8f;
    giveSource(p.sounds[2].mod, "nami.wake");
    p.sounds[2].fx[1].depth[0] = 0.5f;
    p.sounds[2].instrument.depth[0] = 0.3f;
    giveSource(p.sounds[3].mod, "nami.buoy");
    p.sounds[3].mod.params[Buoy::kSync] = 4.f / 12.f;
    p.sounds[3].mod.params[Buoy::kShape] = 0.5f;
    p.sounds[3].fx[0].depth[0] = 0.5f;
    addRegion(p, 3, sineTake(takes, 330.0, 120000, 0.3f), 2000, 120000);
    return p;
}

std::vector<float> renderTape(const Project& p, const TakeStore& takes, int callback = 480) {
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.locate(500);
    e.play();
    for (int t = 0; t < 3; ++t) e.noteOn(t, 57 + 4 * t, 0.8f);
    std::vector<float> out = runEngine(e, 72000, callback);
    e.noteOff(1, 61);
    e.noteOn(2, 70, 0.4f);
    std::vector<float> more = runEngine(e, 72000, callback);
    out.insert(out.end(), more.begin(), more.end());
    return out;
}

// The same tape with a second source on three tracks: summing with A, moving A, and on its own.
void addSecondSources(Project& p) {
    giveSource(p.sounds[0].modB, "nami.gull");
    p.sounds[0].modB.params[Gull::kRate] = 0.5f;
    p.sounds[0].modB.params[Gull::kGlide] = 0.6f;
    p.sounds[0].fx[0].depthB[0] = 0.3f;                 // sums with A's -0.4 on the same gain
    p.sounds[0].mod.depthB[Buoy::kRate] = 0.35f;        // and moves A's rate
    giveSource(p.sounds[1].modB, "nami.buoy");
    p.sounds[1].modB.params[Buoy::kSmooth] = 0.6f;
    p.sounds[1].modB.params[Buoy::kShape] = 1.f;        // a smoothed square
    p.sounds[1].instrument.depthB[0] = 0.25f;
    giveSource(p.sounds[5].modB, "nami.wake");          // B with no A, on a track of its own
    giveSine(p, 5);
    giveGain(p.sounds[5].fx[0], 0.5f);
    p.sounds[5].fx[0].depthB[0] = 0.4f;
}

}  // namespace

// ---- summing and B on A ----

TEST_CASE("two sources: a parameter both move is sent base + depthA x A + depthB x B, held to 0..1 once") {
    Project p = emptyProject();
    giveSine(p, 0);
    giveGain(p.sounds[0].fx[0], 0.4f);
    giveSource(p.sounds[0].mod, "test.src");
    giveSource(p.sounds[0].modB, "test.src");
    p.sounds[0].mod.params[1] = 1.f;    // A ramps -1..1
    p.sounds[0].modB.params[0] = 0.9f;  // B holds 0.8
    p.sounds[0].fx[0].depth[0] = 0.5f;
    p.sounds[0].fx[0].depthB[0] = -0.25f;
    p.sounds[0].instrument.depthB[0] = 0.5f;   // the level: B alone
    TakeStore takes;
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    block(e);
    REQUIRE(FakeSrc::instances().size() >= 2);
    FakeSrc* a = FakeSrc::instances()[FakeSrc::instances().size() - 2];
    FakeSrc* b = FakeSrc::instances().back();
    FakeGain* gain = FakeGain::instances().back();
    FakeSine* sine = FakeSine::instances().back();
    bool clampedLow = false;
    for (int k = 0; k < 300; ++k) {
        const LiveView live = block(e);
        CAPTURE(k);
        REQUIRE(live.modValue[0] == a->last);
        REQUIRE(live.modValueB[0] == b->last);
        REQUIRE(b->last == doctest::Approx(0.8f));
        REQUIRE(gain->gain == 2.f * modulatedValue2(0.4f, 0.5f, a->last, -0.25f, b->last));
        REQUIRE(sine->level == modulatedValue(0.5f, 0.5f, b->last));
        clampedLow = clampedLow || gain->gain == 0.f;
    }
    // 0.4 - 0.5 - 0.2 is below 0: held at 0 once, after the sum (not after each source).
    CHECK(clampedLow);
    CHECK(modulatedValue2(0.4f, 0.5f, -1.f, -0.25f, 0.8f) == 0.f);
    CHECK(modulatedValue2(0.9f, 0.5f, 1.f, -0.5f, 1.f) == doctest::Approx(0.9f));   // 1.4 - 0.5: not 1 - 0.5
}

TEST_CASE("two sources: B moves A's own parameters before A ticks, and A's output follows") {
    Project p = emptyProject();
    giveSine(p, 0);
    giveGain(p.sounds[0].fx[0], 0.5f);
    giveSource(p.sounds[0].mod, "test.src");
    giveSource(p.sounds[0].modB, "test.src");
    p.sounds[0].mod.params[0] = 0.5f;            // A holds 2 * value - 1: 0 until B moves it
    p.sounds[0].modB.params[1] = 1.f;            // B ramps
    p.sounds[0].mod.depthB[0] = 0.5f;            // B moves A's value
    p.sounds[0].mod.depthB[1] = 1.f;             // ... but not its mode, a selector
    p.sounds[0].fx[0].depth[0] = 0.5f;           // A moves the gain
    TakeStore takes;
    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    block(e);
    FakeSrc* a = FakeSrc::instances()[FakeSrc::instances().size() - 2];
    FakeSrc* b = FakeSrc::instances().back();
    FakeGain* gain = FakeGain::instances().back();
    for (int k = 0; k < 250; ++k) {
        block(e);
        CAPTURE(k);
        // A's value this block is 0.5 moved by B's value this block: B ticked first.
        const float want = 2.f * modulatedValue(0.5f, 0.5f, b->last) - 1.f;
        REQUIRE(a->last == doctest::Approx(want).epsilon(1e-6));
        REQUIRE(gain->gain == 2.f * modulatedValue(0.5f, 0.5f, a->last));
    }
    for (int i = 0; i < a->log.count; ++i) {
        const Logged& l = a->log.e[i];
        if (l.kind == Logged::Param && l.note == 1) CHECK(l.value == 0.f);   // the mode only ever its own
    }

    // A real pair: Gull moving Buoy's rate. Held at one value, Buoy runs at the rate it says.
    Project q = emptyProject();
    giveSine(q, 0);
    giveSource(q.sounds[0].mod, "nami.buoy");
    giveSource(q.sounds[0].modB, "test.src");
    q.sounds[0].modB.params[0] = 1.f;            // B holds +1
    q.sounds[0].mod.depthB[Buoy::kRate] = 0.2f;  // rate 0.5663 + 0.2: about 4 Hz instead of 1
    AudioEngine f(registry());
    f.setSnapshot(makeSnapshot(q, takes));
    std::vector<float> outA;
    for (int k = 0; k < 3 * 750; ++k) outA.push_back(block(f).modValue[0]);
    int crossings = 0;
    for (size_t i = 1; i < outA.size(); ++i)
        if (outA[i - 1] < 0.f && outA[i] >= 0.f) ++crossings;
    const double hz = 0.02 * std::pow(1000.0, 0.5663 + 0.2);   // Buoy's rate scale
    CHECK(std::abs(crossings - hz * 3.0) <= 1.0);
    // Taken away again, A runs at its own rate and is told its own value.
    q.sounds[0].mod.depthB[Buoy::kRate] = 0.f;
    f.setSnapshot(makeSnapshot(q, takes));
    outA.clear();
    for (int k = 0; k < 4 * 750; ++k) outA.push_back(block(f).modValue[0]);
    crossings = 0;
    for (size_t i = 1; i < outA.size(); ++i)
        if (outA[i - 1] < 0.f && outA[i] >= 0.f) ++crossings;
    CHECK(std::abs(crossings - 4) <= 1);
}

TEST_CASE("two sources: no loop: depths on B, and A's depths on itself, move nothing") {
    // The model refuses them (tests/model/test_mod_io.cpp); a hand-made project that has them
    // anyway plays as if they were 0.
    Project p = emptyProject();
    giveSine(p, 0);
    giveGain(p.sounds[0].fx[0], 0.5f);
    giveSource(p.sounds[0].mod, "test.src");
    giveSource(p.sounds[0].modB, "test.src");
    p.sounds[0].mod.params[1] = 1.f;           // A ramps
    p.sounds[0].modB.params[1] = 1.f;          // B ramps
    p.sounds[0].fx[0].depth[0] = 0.3f;
    Project loops = p;
    loops.sounds[0].modB.depth[0] = 1.f;       // A on B
    loops.sounds[0].modB.depthB[0] = 1.f;      // B on B
    loops.sounds[0].mod.depth[0] = 1.f;        // A on A
    TakeStore takes;
    auto play = [&](const Project& pr, std::vector<float>* paramsToB) {
        AudioEngine e(registry());
        e.setSnapshot(makeSnapshot(pr, takes));
        e.noteOn(0, 60, 0.7f);
        std::vector<float> out = runEngine(e, 300 * kBlock, 256);
        FakeSrc* b = FakeSrc::instances().back();
        for (int i = 0; i < b->log.count; ++i)
            if (b->log.e[i].kind == Logged::Param) paramsToB->push_back(b->log.e[i].value);
        return out;
    };
    std::vector<float> toB1, toB2;
    const std::vector<float> plain = play(p, &toB1);
    CHECK(same(play(loops, &toB2), plain));
    CHECK(toB1 == toB2);   // B was told only its own values, when it was loaded
}

// ---- nothing changes without them ----

TEST_CASE("two sources: depth zero everywhere, or both slots empty, is bit for bit no modulation") {
    TakeStore takes;
    Project full = oneSourceProject(takes);
    addSecondSources(full);
    // The same tape with no sources and no depths at all.
    Project none = full;
    for (Sound& s : none.sounds) {
        s.mod = ModuleState();
        s.modB = ModuleState();
        for (ModuleState* m : {&s.instrument, &s.fx[0], &s.fx[1]}) {
            m->depth.fill(0.f);
            m->depthB.fill(0.f);
        }
    }
    const std::vector<float> base = renderTape(none, takes);
    float peak = 0.f;
    for (float v : base) peak = std::max(peak, std::fabs(v));
    REQUIRE(peak > 0.05f);

    // Two sources everywhere, no depths.
    Project sources = none;
    const char* ids[3] = {"nami.buoy", "nami.gull", "nami.wake"};
    for (int t = 0; t < kTracks; ++t) {
        giveSource(sources.sounds[(size_t)t].mod, ids[t % 3]);
        giveSource(sources.sounds[(size_t)t].modB, ids[(t + 1) % 3]);
    }
    CHECK(same(renderTape(sources, takes), base));

    // Depths of both, but both slots empty.
    Project depths = full;
    for (Sound& s : depths.sounds) {
        s.mod = ModuleState();
        s.modB = ModuleState();
    }
    CHECK(same(renderTape(depths, takes), base));

    // Depths, and both switched off.
    Project off = full;
    for (Sound& s : off.sounds) {
        s.mod.on = false;
        s.modB.on = false;
    }
    CHECK(same(renderTape(off, takes), base));

    // And with them on, it really is different.
    CHECK_FALSE(same(renderTape(full, takes), base));
}

TEST_CASE("two sources: a one-source tape renders exactly as wave 4 did, and loads as source A") {
    TakeStore takes;
    const Project p = oneSourceProject(takes);
    const std::vector<float> out = renderTape(p, takes);
    const uint64_t h = fnv(out);
    std::printf("[two sources] one-source render hash %016llx (wave 4: 4b53ef223daf8077)\n", (unsigned long long)h);
#if defined(__x86_64__) && defined(__linux__)
    // Taken from the wave 4 renderer before the second source was added (Linux, x86-64). The
    // tape uses no clips and no Buoy smooth or Gull glide, which wave 5 changed on purpose.
    CHECK(h == 0x4b53ef223daf8077ull);
#endif
    // B present but empty, or present with no depths and switched off, changes nothing.
    Project emptyB = p;
    for (Sound& s : emptyB.sounds) s.modB = ModuleState();
    CHECK(same(renderTape(emptyB, takes), out));

    // Saved and loaded: the one source comes back as A, B is empty, and it plays the same.
    const std::string text = projectToJson(p);
    CHECK(text.find("modB") == std::string::npos);
    CHECK(text.find("depthB") == std::string::npos);
    Project back;
    REQUIRE(projectFromJson(text, &back));
    for (const Sound& s : back.sounds) CHECK(s.modB.id.empty());
    CHECK(back.sounds[0].mod.id == "nami.buoy");
    // projectFromJson gives the arrangement its own lanes; the takes are the same ids.
    CHECK(same(renderTape(back, takes), out));
}

// ---- timing, offline, realtime rules ----

TEST_CASE("two sources: the same output whatever the callback size, and offline the same as realtime") {
    TakeStore takes;
    Project p = oneSourceProject(takes);
    addSecondSources(p);
    const std::vector<float> base = renderTape(p, takes, 64);
    for (int size : {100, 512, 37}) {
        CAPTURE(size);
        CHECK(same(renderTape(p, takes, size), base));
    }
    // And it really is different from one source.
    CHECK_FALSE(same(base, renderTape(oneSourceProject(takes), takes, 64)));

    AudioEngine e(registry());
    e.setSnapshot(makeSnapshot(p, takes));
    e.locate(3000);
    e.play();
    const std::vector<float> realtime = runEngine(e, 96000, 480);
    std::vector<float> offline;
    renderMix(p, takes, registry(), 3000, 3000 + 96000, offline);
    CHECK(same(offline, realtime));
}

TEST_CASE("two sources: a print carries B, alone and moving A") {
    Project p = emptyProject();
    giveSine(p, 0);
    p.sounds[0].instrument.params[0] = 0.5f;
    Clip& c = addClip(p, 0, 0, 7680);
    c.notes.push_back(note(0, 7680, 57, 127));
    TakeStore takes;
    const TakeId flat = printRange(p, takes, registry(), 0, 0, 7680, takes);
    // B alone on the level: a 2 Hz Buoy.
    giveSource(p.sounds[0].modB, "nami.buoy");
    p.sounds[0].modB.params[Buoy::kRate] = 2.f / 3.f;
    p.sounds[0].instrument.depthB[0] = 0.5f;
    const TakeId moving = printRange(p, takes, registry(), 0, 0, 7680, takes);
    REQUIRE(flat != 0);
    REQUIRE(moving != 0);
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
    CHECK(swing(moving) > 2.5f);
    // A on the level, its depth swung to nothing by B: the print follows that too, so it differs.
    giveSource(p.sounds[0].mod, "nami.buoy");
    p.sounds[0].mod.params[Buoy::kRate] = 0.9f;
    p.sounds[0].instrument.depth[0] = 0.3f;
    p.sounds[0].mod.depthB[Buoy::kRate] = -0.4f;
    const TakeId both = printRange(p, takes, registry(), 0, 0, 7680, takes);
    REQUIRE(both != 0);
    CHECK(takes.get(both)->pcm != takes.get(moving)->pcm);
}

TEST_CASE("two sources: nothing is allocated or freed on the audio thread") {
    const long allocs = gAudioAllocs.load(), frees = gAudioFrees.load();
    TakeStore takes;
    Project p = oneSourceProject(takes);
    addSecondSources(p);
    renderTape(p, takes, 64);
    renderTape(p, takes, 37);
    {
        AudioEngine e(registry());
        e.setSnapshot(makeSnapshot(p, takes));
        e.play();
        const char* ids[4] = {"nami.buoy", "", "nami.gull", "nami.wake"};
        for (int i = 0; i < 40; ++i) {
            Sound& s = p.sounds[(size_t)(i % 8)];
            if (ids[i % 4][0]) giveSource(s.modB, ids[i % 4]);
            else s.modB = ModuleState();
            if (i % 5 == 0) giveSource(s.mod, ids[(i + 2) % 4][0] ? ids[(i + 2) % 4] : "test.src");
            s.fx[0].depthB[0] = 0.1f * (float)(i % 7) - 0.3f;
            s.mod.depthB[0] = i % 3 ? 0.f : 0.4f;
            e.setSnapshot(makeSnapshot(p, takes));
            e.noteOn(i % 8, 50 + i, 0.6f);
            runEngine(e, 1000, i % 2 ? 100 : 512);
        }
        e.collectGarbage();
    }
    CHECK(gAudioAllocs.load() == allocs);
    CHECK(gAudioFrees.load() == frees);
}

TEST_CASE("benchmark: what a second source costs the renderer") {
    // As test_modulation's benchmark: eight tracks of the fake sine and gains, a synced Buoy as
    // A with three targets each; then a gliding Gull as B on top, on the same three targets (so
    // the two sum) and on A's phase. Best of five runs each way.
    const int seconds = 10;
    auto timeIt = [&](int sources) {
        double best = 1e9;
        for (int run = 0; run < 5; ++run) {
            Project p = emptyProject();
            for (int t = 0; t < kTracks; ++t) {
                Sound& s = p.sounds[(size_t)t];
                giveSine(p, t);
                giveGain(s.fx[0]);
                giveGain(s.fx[1]);
                if (sources >= 1) {
                    giveSource(s.mod, "nami.buoy");
                    s.mod.params[Buoy::kSync] = 6.f / 12.f;
                    s.instrument.depth[0] = 0.3f;
                    s.fx[0].depth[0] = 0.3f;
                    s.fx[1].depth[0] = -0.3f;
                }
                if (sources >= 2) {
                    giveSource(s.modB, "nami.gull");
                    s.modB.params[Gull::kGlide] = 0.5f;
                    s.instrument.depthB[0] = 0.2f;
                    s.fx[0].depthB[0] = -0.2f;
                    s.fx[1].depthB[0] = 0.2f;
                    s.mod.depthB[Buoy::kPhase] = 0.25f;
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
    const double none = timeIt(0), one = timeIt(1), two = timeIt(2);
    const double first = (one - none) / kTracks / seconds * 100.0;
    const double second = (two - one) / kTracks / seconds * 100.0;
    std::printf("[benchmark] two sources: 8 tracks %.4f s with none, %.4f s with A, %.4f s with A and B, for %d s "
                "of audio: %.4f%% of real time for A, %.4f%% more for B (a track)\n",
                none, one, two, seconds, first, second);
    CHECK(second < 0.05);
}
