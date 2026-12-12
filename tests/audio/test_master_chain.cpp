// SPDX-License-Identifier: GPL-3.0-or-later
// The master's EQ and compressor, measured against their settings; what the Master's values
// mean; old and new project files; and what the new stages cost.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "doctest.h"
#include "nlohmann/json.hpp"

#include "audio/engine.h"
#include "audio/master_chain.h"
#include "dsp/denormal.h"
#include "fakes.h"
#include "model/compare.h"
#include "model/project_io.h"

using namespace nr;
using namespace nrtest;

namespace {

constexpr double kPiD = 3.14159265358979323846;
constexpr double kBlockNs = 1e9 * (double)kBlock / (double)kSampleRate;   // 1.333 ms

// The normalised value that gives `x` on an exponential scale lo..hi.
float expNorm(float lo, float hi, float x) { return std::log(x / lo) / std::log(hi / lo); }

Master eqMaster(float lowDb, float midDb, float midHz, float highDb) {
    Master m;
    m.eq[0] = 0.5f + lowDb / (2.f * kEqRangeDb);
    m.eq[1] = 0.5f + midDb / (2.f * kEqRangeDb);
    m.eq[2] = 0.5f + highDb / (2.f * kEqRangeDb);
    m.eq[3] = expNorm(100.f, 10000.f, midHz);
    return m;
}

// The gain in dB the chain gives a steady sine at `hz`, measured over its last half second.
double sineGainDb(const Master& m, double hz) {
    MasterChain chain;
    chain.configure(m, true);
    const int blocks = 1500;   // 2 s
    double in2 = 0.0, out2 = 0.0;
    float l[kBlock], r[kBlock];
    int64_t n = 0;
    for (int b = 0; b < blocks; ++b) {
        for (int i = 0; i < kBlock; ++i, ++n) l[i] = r[i] = (float)(0.1 * std::sin(2.0 * kPiD * hz * (double)n / kSampleRate));
        float x[kBlock];
        std::memcpy(x, l, sizeof x);
        chain.process(l, r);
        if (b >= blocks - 375) {
            for (int i = 0; i < kBlock; ++i) {
                in2 += (double)x[i] * x[i];
                out2 += (double)l[i] * l[i];
            }
        }
    }
    return 10.0 * std::log10(out2 / in2);
}

Master compMaster(float thresholdDb, float ratio, float attackMs, float releaseMs, float makeupDb) {
    Master m;
    m.comp[0] = (thresholdDb + 48.f) / 48.f;
    m.comp[1] = ratio <= 1.f ? 0.f : expNorm(1.f, 20.f, ratio);
    m.comp[2] = expNorm(1.f, 100.f, attackMs);
    m.comp[3] = expNorm(20.f, 2000.f, releaseMs);
    m.comp[4] = makeupDb / 24.f;
    return m;
}

// A square wave of amplitude `a` (so its level is steady), `blocks` blocks of it through the
// chain; returns the output gain in dB on the last frame.
double steadyGainDb(MasterChain& chain, float a, int blocks, std::vector<float>* gains = nullptr) {
    float l[kBlock], r[kBlock];
    double g = 0.0;
    for (int b = 0; b < blocks; ++b) {
        for (int i = 0; i < kBlock; ++i) l[i] = r[i] = (i / 24) % 2 ? -a : a;
        chain.process(l, r);
        for (int i = 0; i < kBlock; ++i) {
            g = std::fabs((double)l[i]) / (double)a;
            if (gains) gains->push_back((float)g);
        }
    }
    return 20.0 * std::log10(g);
}

std::string oldStyleProject() {
    // A tape as wave 3 wrote it: no "eqFreq", "comp" a single number, no "return".
    return R"({
 "format": 1,
 "app": "NamiReel",
 "name": "old",
 "nextId": 1,
 "focusTrack": 0,
 "tapeRate": 1,
 "metronome": 0,
 "arrangement": {"bpm": 120, "sig": [4, 4], "root": 0, "scale": 0, "swing": 0, "machine": "nami.clean",
  "loop": {"on": false, "in": 0, "out": 0}, "tracks": [], "chords": [], "progression": []},
 "sounds": [],
 "strips": [{"level": 0.75, "pan": 0.5, "send": [0.6, 0.3], "mute": false, "solo": false}],
 "master": {
  "fx": {"id": "", "on": true, "params": []},
  "sendFx": [{"id": "", "on": true, "params": []}, {"id": "", "on": true, "params": []}],
  "eq": [0.5, 0.5, 0.5, 0],
  "drive": 0,
  "comp": 0,
  "level": 0.8
 }
})";
}

}  // namespace

TEST_CASE("master chain: the scales of the Master's values") {
    CHECK(eqGainDb(0.5f) == 0.f);
    CHECK(eqGainDb(0.f) == -12.f);
    CHECK(eqGainDb(1.f) == 12.f);
    CHECK(eqMidHz(0.5f) == doctest::Approx(1000.f));
    CHECK(eqMidHz(0.f) == doctest::Approx(100.f));
    CHECK(eqMidHz(1.f) == doctest::Approx(10000.f));
    CHECK(compThresholdDb(0.75f) == -12.f);
    CHECK(compRatio(0.f) == 1.f);
    CHECK(compRatio(1.f) == doctest::Approx(20.f));
    CHECK(compAttackMs(0.5f) == doctest::Approx(10.f));
    CHECK(compReleaseMs(0.5f) == doctest::Approx(200.f));
    CHECK(compMakeupDb(0.f) == 0.f);
    CHECK(compMakeupDb(1.f) == 24.f);
    CHECK(sendReturnToGain(0.75f) == 1.f);
    CHECK(sendReturnToGain(0.f) == 0.f);
    CHECK(sendReturnToGain(NAN) == 0.f);

    // The defaults in project.h are the transparent settings these scales describe.
    const Master m;
    for (int i = 0; i < 3; ++i) CHECK(eqGainDb(m.eq[i]) == 0.f);
    CHECK(eqMidHz(m.eq[3]) == doctest::Approx(1000.f));
    CHECK(compRatio(m.comp[1]) == 1.f);
    CHECK(compMakeupDb(m.comp[4]) == 0.f);
    CHECK(compThresholdDb(m.comp[0]) == -12.f);
    CHECK(compAttackMs(m.comp[2]) == doctest::Approx(10.f));
    CHECK(compReleaseMs(m.comp[3]) == doctest::Approx(200.f));
    CHECK(sendReturnToGain(m.sendReturn[0]) == 1.f);
    CHECK(sendReturnToGain(m.sendReturn[1]) == 1.f);
}

TEST_CASE("master chain: at its defaults it leaves the audio alone, bit for bit") {
    MasterChain chain;
    chain.configure(Master(), true);
    CHECK_FALSE(chain.eqActive());
    CHECK_FALSE(chain.compActive());
    float l[kBlock], r[kBlock], l0[kBlock], r0[kBlock];
    uint32_t s = 7;
    for (int b = 0; b < 100; ++b) {
        for (int i = 0; i < kBlock; ++i) {
            s = s * 1664525u + 1013904223u;
            l[i] = l0[i] = (float)(int32_t)s * (1.f / 2147483648.f);
            r[i] = r0[i] = -l[i] * 0.5f;
        }
        chain.process(l, r);
        REQUIRE(std::memcmp(l, l0, sizeof l) == 0);
        REQUIRE(std::memcmp(r, r0, sizeof r) == 0);
    }

    // A bell frequency moved while every gain is flat changes nothing either.
    Master m;
    m.eq[3] = 0.9f;
    chain.configure(m, false);
    CHECK_FALSE(chain.eqActive());

    // And once a boost has gone back to flat, the EQ empties and drops out again.
    m.eq[1] = 0.8f;
    chain.configure(m, false);
    CHECK(chain.eqActive());
    for (int b = 0; b < 50; ++b) {
        for (int i = 0; i < kBlock; ++i) l[i] = r[i] = 0.2f * std::sin(0.05f * (float)(b * kBlock + i));
        chain.process(l, r);
    }
    m.eq[1] = 0.5f;
    chain.configure(m, false);
    int blocks = 0;
    while (chain.eqActive() && blocks < 2000) {
        for (int i = 0; i < kBlock; ++i) l[i] = r[i] = 0.2f * std::sin(0.05f * (float)(blocks * kBlock + i));
        chain.process(l, r);
        ++blocks;
    }
    CHECK_FALSE(chain.eqActive());
    CHECK(blocks < 200);   // well under a quarter of a second
}

TEST_CASE("master chain: EQ gains and frequencies as set") {
    SUBCASE("the bell gives its gain at its frequency, wherever that is put") {
        for (float hz : {150.f, 1000.f, 4000.f}) {
            for (float db : {-9.f, 6.f, 12.f}) {
                CAPTURE(hz);
                CAPTURE(db);
                const Master m = eqMaster(0.f, db, hz, 0.f);
                CHECK(sineGainDb(m, hz) == doctest::Approx(db).epsilon(0.01));
                // Two octaves away the bell has mostly let go.
                CHECK(std::fabs(sineGainDb(m, hz * 4.0)) < std::fabs(db) * 0.35);
            }
        }
    }
    SUBCASE("the shelves reach their gains well past their corners and leave the middle") {
        for (float db : {-12.f, 6.f, 12.f}) {
            CAPTURE(db);
            const Master low = eqMaster(db, 0.f, 1000.f, 0.f);
            CHECK(sineGainDb(low, 25.0) == doctest::Approx(db).epsilon(0.03));
            CHECK(std::fabs(sineGainDb(low, 1000.0)) < 0.3);
            const Master high = eqMaster(0.f, 0.f, 1000.f, db);
            CHECK(sineGainDb(high, 20000.0) == doctest::Approx(db).epsilon(0.05));
            CHECK(std::fabs(sineGainDb(high, 1000.0)) < 0.3);
        }
    }
    SUBCASE("the whole curve matches the drawing's") {
        const Master m = eqMaster(4.f, -7.f, 700.f, 9.f);
        for (double hz : {40.0, 120.0, 400.0, 700.0, 2000.0, 6000.0, 12000.0}) {
            CAPTURE(hz);
            const double want = BusEq::responseDb(4.f, -7.f, eqMidHz(m.eq[3]), 9.f, (float)hz, (float)kSampleRate);
            CHECK(sineGainDb(m, hz) == doctest::Approx(want).epsilon(0.002).scale(1.0));
        }
    }
}

TEST_CASE("master chain: compressor threshold, ratio, make-up, attack, and release as set") {
    SUBCASE("below the knee nothing changes; above it the ratio holds") {
        MasterChain chain;
        chain.configure(compMaster(-24.f, 4.f, 5.f, 100.f, 0.f), true);
        CHECK(chain.compActive());
        CHECK(steadyGainDb(chain, 0.025f, 400) == doctest::Approx(0.0).epsilon(1e-6).scale(1.0));   // -32 dB
        // -6 dB in, 18 dB over: 18 * (1 - 1/4) = 13.5 dB of reduction.
        CHECK(steadyGainDb(chain, 0.5f, 400) == doctest::Approx(-13.5).epsilon(0.002));
        CHECK(chain.compReductionDb() == doctest::Approx(13.5f).epsilon(0.002));
        // -12 dB in, 12 over, at 2:1: 6 dB. (Long enough for the 100 ms release to settle.)
        chain.configure(compMaster(-24.f, 2.f, 5.f, 100.f, 0.f), true);
        CHECK(steadyGainDb(chain, 0.25119f, 2000) == doctest::Approx(-6.0).epsilon(0.002));
        // Inside the knee the reduction eases in: at the threshold itself, a quarter of the knee.
        chain.configure(compMaster(-24.f, 4.f, 5.f, 100.f, 0.f), true);
        CHECK(steadyGainDb(chain, 0.063096f, 2000) == doctest::Approx(-0.75 * 3.0 * 3.0 / 12.0).epsilon(0.01));
    }
    SUBCASE("make-up raises everything, compressing or not") {
        MasterChain chain;
        chain.configure(compMaster(-24.f, 1.f, 5.f, 100.f, 6.f), true);
        CHECK(chain.compActive());
        CHECK(steadyGainDb(chain, 0.025f, 50) == doctest::Approx(6.0).epsilon(0.001));
        chain.configure(compMaster(-24.f, 4.f, 5.f, 100.f, 6.f), true);
        CHECK(steadyGainDb(chain, 0.5f, 400) == doctest::Approx(6.0 - 13.5).epsilon(0.003));
    }
    SUBCASE("attack and release are the times to cover 63% of a change") {
        for (float attack : {2.f, 10.f, 40.f}) {
            for (float release : {50.f, 200.f, 800.f}) {
                CAPTURE(attack);
                CAPTURE(release);
                MasterChain chain;
                chain.configure(compMaster(-24.f, 4.f, attack, release, 0.f), true);
                steadyGainDb(chain, 0.01f, 100);   // quiet: no reduction
                std::vector<float> g;
                const double full = -steadyGainDb(chain, 0.5f, 3000, &g);   // settled: 13.5 dB
                CHECK(full == doctest::Approx(13.5).epsilon(0.002));
                const double e1 = std::exp(-1.0);
                int at = -1;
                for (size_t i = 0; i < g.size() && at < 0; ++i)
                    if (-20.0 * std::log10((double)g[i]) >= (1.0 - e1) * full) at = (int)i;
                REQUIRE(at > 0);
                const double ms = 1000.0 * at / kSampleRate;
                CHECK(ms > attack - 0.1);
                CHECK(ms < attack + 1.0);   // the gain follows the level a step late
                g.clear();
                steadyGainDb(chain, 0.01f, 3000, &g);
                at = -1;
                for (size_t i = 0; i < g.size() && at < 0; ++i)
                    if (-20.0 * std::log10((double)g[i]) <= e1 * full) at = (int)i;
                REQUIRE(at > 0);
                const double rms = 1000.0 * at / kSampleRate;
                CHECK(rms > release - 0.1);
                CHECK(rms < release + 1.0);
            }
        }
    }
    SUBCASE("back at 1:1 with no make-up it recovers and drops out") {
        MasterChain chain;
        chain.configure(compMaster(-24.f, 4.f, 5.f, 30.f, 0.f), true);
        steadyGainDb(chain, 0.5f, 100);
        chain.configure(compMaster(-24.f, 1.f, 5.f, 30.f, 0.f), false);
        int blocks = 0;
        while (chain.compActive() && blocks < 5000) {
            steadyGainDb(chain, 0.5f, 1);
            ++blocks;
        }
        CHECK_FALSE(chain.compActive());
        CHECK(blocks < 600);   // 30 ms release: out of the way in well under a second
        CHECK(steadyGainDb(chain, 0.5f, 1) == 0.0);
    }
}

TEST_CASE("master chain: old project files load as before, and the new fields go round the file") {
    SUBCASE("a wave 3 file") {
        Project p;
        std::string error;
        REQUIRE(projectFromJson(oldStyleProject(), &p, &error));
        CHECK(equal(p.master, Master()));
        CHECK(p.strips[0].send[0] == 0.6f);
        // It renders exactly as a project built with no buses and the master untouched.
        TakeStore takes;
        Project q = emptyProject();
        addRegion(q, 0, steadyTake(takes, 8192, 48000), 0, 48000);
        q.strips[0].send[0] = 0.6f;
        q.strips[0].send[1] = 0.3f;
        Project loaded = q;
        loaded.master = p.master;
        std::vector<float> a, b;
        renderMix(q, takes, fakeRegistry(), 0, 24000, a);
        renderMix(loaded, takes, fakeRegistry(), 0, 24000, b);
        REQUIRE(a.size() == b.size());
        CHECK(std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
        CHECK(a[2 * 12000] == 0.25f);
    }
    SUBCASE("every new field round trips, and old builds find what they know where it was") {
        Project p;
        p.master.eq[0] = 0.1f;
        p.master.eq[1] = 0.65f;
        p.master.eq[2] = 0.95f;
        p.master.eq[3] = 0.3f;
        for (int i = 0; i < 5; ++i) p.master.comp[i] = 0.1f + 0.17f * (float)i;
        p.master.sendReturn[0] = 0.2f;
        p.master.sendReturn[1] = 1.f;
        p.master.sendFx[0].id = "nami.grotto";
        p.master.sendFx[1].id = "nami.cove";
        const std::string text = projectToJson(p);
        Project back;
        REQUIRE(projectFromJson(text, &back));
        CHECK(equal(back.master, p.master));

        const nlohmann::json root = nlohmann::json::parse(text);
        const nlohmann::json& m = root["master"];
        CHECK(m["eq"].size() == 3);   // the three gains where they were
        CHECK(m["eqFreq"].get<double>() == doctest::Approx(0.3));
        CHECK(m["comp"].size() == 5);
        CHECK(m["return"].size() == 2);
        CHECK(root["format"].get<int>() == 1);
    }
    SUBCASE("values out of range are held to 0..1") {
        std::string text = oldStyleProject();
        const std::string from = "\"comp\": 0,";
        text.replace(text.find(from), from.size(), "\"comp\": [2, -1, 0.5, 9, 0.25], \"return\": [-3, 7], \"eqFreq\": 4,");
        Project p;
        REQUIRE(projectFromJson(text, &p));
        CHECK(p.master.comp[0] == 1.f);
        CHECK(p.master.comp[1] == 0.f);
        CHECK(p.master.comp[3] == 1.f);
        CHECK(p.master.comp[4] == 0.25f);
        CHECK(p.master.sendReturn[0] == 0.f);
        CHECK(p.master.sendReturn[1] == 1.f);
        CHECK(p.master.eq[3] == 1.f);
    }
}

TEST_CASE("benchmark: the send buses and the master chain, nanoseconds per 64-frame block") {
    enableFlushToZero();
    auto best = [](auto&& block, int blocks) {
        for (int i = 0; i < blocks / 4; ++i) block();
        double out = 1e30;
        for (int run = 0; run < 5; ++run) {
            const auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < blocks; ++i) block();
            const auto t1 = std::chrono::steady_clock::now();
            const double ns = (double)std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count() / blocks;
            out = ns < out ? ns : out;
        }
        return out;
    };
    float l[kBlock], r[kBlock], sink = 0.f;
    uint32_t s = 99;
    auto noise = [&] {
        for (int i = 0; i < kBlock; ++i) {
            s = s * 1664525u + 1013904223u;
            l[i] = (float)(int32_t)s * (0.3f / 2147483648.f);
            r[i] = -l[i];
        }
    };
    struct Row {
        const char* label;
        double ns;
    };
    std::vector<Row> rows;
    // The test's own noise loop, taken off every row that runs it.
    const double own = best([&] { noise(); sink += l[5]; }, 20000);
    {
        MasterChain chain;
        chain.configure(Master(), true);
        rows.push_back({"master chain at its defaults (skipped)", best([&] { noise(); chain.process(l, r); sink += l[5]; }, 20000) - own});
    }
    {
        MasterChain chain;
        chain.configure(eqMaster(4.f, -6.f, 900.f, 3.f), true);
        rows.push_back({"EQ, all three bands", best([&] { noise(); chain.process(l, r); sink += l[5]; }, 20000) - own});
    }
    {
        MasterChain chain;
        chain.configure(eqMaster(4.f, 0.f, 900.f, 0.f), true);
        rows.push_back({"EQ, one band", best([&] { noise(); chain.process(l, r); sink += l[5]; }, 20000) - own});
    }
    {
        MasterChain chain;
        chain.configure(compMaster(-30.f, 4.f, 10.f, 200.f, 6.f), true);
        rows.push_back({"compressor, compressing", best([&] { noise(); chain.process(l, r); sink += l[5]; }, 20000) - own});
    }
    {
        MasterChain chain;
        Master m = compMaster(-30.f, 4.f, 10.f, 200.f, 6.f);
        const Master e = eqMaster(4.f, -6.f, 900.f, 3.f);
        for (int i = 0; i < 4; ++i) m.eq[i] = e.eq[i];
        chain.configure(m, true);
        rows.push_back({"EQ (three bands) and compressor", best([&] { noise(); chain.process(l, r); sink += l[5]; }, 20000) - own});
    }
    {
        SendBus bus;
        bus.setReturn(1.f, true);
        float ml[kBlock] = {}, mr[kBlock] = {};
        ModuleRegistry reg;
        registerBuiltinModules(reg);
        Effect* fx = reg.makeEffect("nami.grotto");
        REQUIRE(fx);
        fx->prepare(kSampleRate);
        HostClock clock;
        rows.push_back({"send bus asleep (nothing sent)", best([&] { bus.run(fx, l, r, false, clock, ml, mr); }, 20000)});
        delete fx;
    }

    std::printf("\n-- send buses and master chain, %d-frame blocks (%.0f ns of audio each), best of 5 --\n", kBlock, kBlockNs);
    for (const Row& row : rows) {
        std::printf("%-44s %8.0f ns/block  %6.3f%% of real time\n", row.label, row.ns, 100.0 * row.ns / kBlockNs);
        CHECK(row.ns < kBlockNs);
    }
    std::printf("\n");
    CHECK(sink == sink);
}
