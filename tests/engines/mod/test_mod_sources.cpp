// SPDX-License-Identifier: GPL-3.0-or-later
// The modulation sources (engines/mod): every source's contract (finite, in range, repeatable,
// what it publishes), then each one's rate, shape, range, tempo lock, and triggers, measured.
// A source works once per 64-frame block, so a "block" here is one tick().
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "doctest.h"
#include "../engine_test_util.h"
#include "engines/mod/buoy.h"
#include "engines/mod/gull.h"
#include "engines/mod/tiller.h"
#include "engines/mod/wake.h"
#include "engines/registry.h"

using namespace nr;
using namespace nrtest;

namespace {

const ModuleRegistry& registry() {
    static ModuleRegistry reg;
    static bool done = false;
    if (!done) {
        registerBuiltinModules(reg);
        done = true;
    }
    return reg;
}

constexpr double kBlockSec = double(kBlock) / double(kSampleRate);
constexpr int kBlocksPerSecond = kSampleRate / kBlock;   // 750

// A selector's value for a step.
float stepValue(int step, int steps) { return float(step) / float(steps - 1); }

// The normalised value of an Exp parameter that shows `shown`.
float expValue(const ParamInfo& p, double shown) { return float(std::log(shown / p.lo) / std::log((double)p.hi / p.lo)); }

const ParamInfo& paramOf(const ModuleInfo& m, int index) {
    const ParamInfo* p = paramAt(m, index);
    REQUIRE(p);
    return *p;
}

template <typename T>
std::unique_ptr<T> fresh() {
    std::unique_ptr<T> m(new T);
    m->prepare(kSampleRate);
    return m;
}

ModInput stopped() {
    ModInput in;
    in.clock.bpm = 120.0;
    return in;
}

// Ticks n blocks with the tape stopped; returns the outputs.
std::vector<float> run(Modulator& m, int n, ModInput in = stopped()) {
    std::vector<float> out;
    out.reserve((size_t)n);
    for (int i = 0; i < n; ++i) out.push_back(m.tick(in));
    return out;
}

// Ticks n blocks with the tape playing from `beat` at the input's tempo.
std::vector<float> play(Modulator& m, int n, double& beat, ModInput in = stopped()) {
    std::vector<float> out;
    in.clock.playing = true;
    const double perBlock = kBlockSec * in.clock.bpm / 60.0;
    for (int i = 0; i < n; ++i) {
        in.clock.beat = beat;
        out.push_back(m.tick(in));
        beat += perBlock;
    }
    return out;
}

int risingZeroCrossings(const std::vector<float>& v) {
    int n = 0;
    for (size_t i = 1; i < v.size(); ++i)
        if (v[i - 1] < 0.f && v[i] >= 0.f) ++n;
    return n;
}

double frac(double x) { return x - std::floor(x); }

}  // namespace

// ---- every source ----

TEST_CASE("mod sources: registered, four of them, in pick-list order") {
    REQUIRE(registry().count(ModuleKind::Mod) == 4);
    CHECK(registry().at(ModuleKind::Mod, 0) == &Buoy::moduleInfo());
    CHECK(registry().at(ModuleKind::Mod, 1) == &Gull::moduleInfo());
    CHECK(registry().at(ModuleKind::Mod, 2) == &Wake::moduleInfo());
    CHECK(registry().at(ModuleKind::Mod, 3) == &Tiller::moduleInfo());   // wave 11: test_tiller.cpp
    for (int i = 0; i < 4; ++i) {
        const ModuleInfo* m = registry().at(ModuleKind::Mod, i);
        CAPTURE(m->id);
        CHECK(m->pageCount == 1);
        // A page of four and a second row.
        for (int h = 0; h < 4; ++h) {
            CHECK(m->pages[0].main[h].id != nullptr);
            CHECK(m->pages[0].alt[h].id != nullptr);
        }
        // Every one declares its polarity the way modUnipolar() reads it.
        bool polarity = false;
        for (int k = 0; k < kParamsPerModule; ++k) {
            const ParamInfo* p = paramAt(*m, k);
            if (p && std::string(p->id) == "polarity") polarity = p->curve == ParamCurve::Stepped && p->steps == 2;
        }
        CHECK(polarity);
    }
    // Defaults: Buoy and Gull bipolar, Wake unipolar.
    float d[kParamsPerModule];
    defaultParams(Buoy::moduleInfo(), d);
    CHECK_FALSE(modUnipolar(Buoy::moduleInfo(), d));
    defaultParams(Gull::moduleInfo(), d);
    CHECK_FALSE(modUnipolar(Gull::moduleInfo(), d));
    defaultParams(Wake::moduleInfo(), d);
    CHECK(modUnipolar(Wake::moduleInfo(), d));
    d[Wake::kPolarity] = 0.f;
    CHECK_FALSE(modUnipolar(Wake::moduleInfo(), d));
}

TEST_CASE("mod sources: finite and in range under random settings, inputs, and jumps of the tape") {
    for (int k = 0; k < registry().count(ModuleKind::Mod); ++k) {
        const ModuleInfo* info = registry().at(ModuleKind::Mod, k);
        CAPTURE(info->id);
        std::unique_ptr<Modulator> m(registry().makeModulator(info->id));
        REQUIRE(m);
        m->prepare(kSampleRate);
        float params[kParamsPerModule];
        defaultParams(*info, params);
        Rng rng(1234u + (uint32_t)k);
        double beat = 0.0;
        bool ok = true;
        for (int block = 0; block < 60000 && ok; ++block) {
            if (rng.below(40) == 0) {
                const int i = rng.below(kParamsPerModule);
                float v = rng.unit();
                if (rng.below(3) == 0) v = rng.below(2) ? 1.f : 0.f;
                params[i] = v;
                m->setParam(i, v);
            }
            ModInput in;
            in.clock.bpm = rng.below(50) == 0 ? (rng.below(2) ? 0.0 : 1e6) : 40.0 + 200.0 * rng.unit();
            in.clock.playing = rng.below(4) != 0;
            if (rng.below(300) == 0) beat = 1000.0 * rng.unit();   // a locate
            if (rng.below(500) == 0) beat = -3.0;                  // nonsense the host never sends
            in.clock.beat = beat;
            beat += 0.01;
            in.keys = rng.below(20) == 0 ? 1 + rng.below(3) : 0;
            const float level = rng.below(10) == 0 ? 0.f : (rng.below(30) == 0 ? 40.f : rng.unit());
            in.levelPre = level;
            in.levelPost = 0.5f * level;
            const float out = m->tick(in);
            const bool uni = modUnipolar(*info, params);
            if (!std::isfinite(out) || out > 1.f || out < (uni ? 0.f : -1.f)) {
                ok = false;
                CAPTURE(block);
                CAPTURE(out);
                CHECK(false);
            }
        }
        CHECK(ok);
        LiveState live;
        m->publish(live);
        for (float s : live.scope) CHECK(std::isfinite(s));
        CHECK(live.v[15] >= 0.f);
        CHECK(live.v[15] <= 1.f);
    }
}

TEST_CASE("mod sources: two fresh instances given the same calls give the same values, and publish the last") {
    for (int k = 0; k < registry().count(ModuleKind::Mod); ++k) {
        const ModuleInfo* info = registry().at(ModuleKind::Mod, k);
        CAPTURE(info->id);
        std::unique_ptr<Modulator> a(registry().makeModulator(info->id)), b(registry().makeModulator(info->id));
        a->prepare(kSampleRate);
        b->prepare(kSampleRate);
        Rng rng(77u);
        double beat = 0.0;
        for (int block = 0; block < 5000; ++block) {
            if (block % 500 == 0) {
                const int i = rng.below(8);
                const float v = rng.unit();
                a->setParam(i, v);
                b->setParam(i, v);
            }
            ModInput in;
            in.clock.bpm = 100.0;
            in.clock.playing = (block / 700) % 2 == 0;
            in.clock.beat = beat;
            beat += 0.0044;
            in.keys = block % 97 == 0 ? 1 : 0;
            in.levelPre = 0.5f + 0.5f * std::sin(0.01f * float(block));
            const float x = a->tick(in), y = b->tick(in);
            REQUIRE(x == y);
            LiveState la;
            a->publish(la);
            REQUIRE(la.v[0] == x);
        }
    }
}

TEST_CASE("mod sources: the scope is the output over the last 2.7 s, low and high per column") {
    std::unique_ptr<Buoy> m = fresh<Buoy>();
    m->setParam(Buoy::kRate, expValue(paramOf(Buoy::moduleInfo(), Buoy::kRate), 0.25));   // one cycle in 4 s
    const std::vector<float> out = run(*m, 3 * kBlocksPerSecond);
    LiveState live;
    m->publish(live);
    // The newest column ends with the newest value; every column holds what it covered.
    const int cols = 64, per = 32;
    const int total = (int)out.size();
    const int finished = total / per;
    for (int c = 0; c < cols - 1; ++c) {
        const int col = finished - (cols - 1) + c;   // column number since the start
        if (col < 0) continue;
        float lo = out[(size_t)(col * per)], hi = lo;
        for (int i = 0; i < per; ++i) {
            lo = std::min(lo, out[(size_t)(col * per + i)]);
            hi = std::max(hi, out[(size_t)(col * per + i)]);
        }
        CAPTURE(c);
        CHECK(live.scope[c] == lo);
        CHECK(live.scope[cols + c] == hi);
    }
    CHECK(live.v[0] == out.back());
    CHECK(live.v[15] == doctest::Approx(float(total % per) / float(per)));
}

// ---- Buoy, the LFO ----

TEST_CASE("buoy: the free rate, measured, across the range") {
    const ParamInfo& rate = paramOf(Buoy::moduleInfo(), Buoy::kRate);
    for (double hz : {0.1, 1.0, 2.0, 7.5}) {
        CAPTURE(hz);
        std::unique_ptr<Buoy> m = fresh<Buoy>();
        m->setParam(Buoy::kRate, expValue(rate, hz));
        const int seconds = hz < 0.5 ? 40 : 8;
        const std::vector<float> out = run(*m, seconds * kBlocksPerSecond);
        CHECK(m->rateHz() == doctest::Approx(hz).epsilon(0.002));
        CHECK(std::abs(risingZeroCrossings(out) - hz * seconds) <= 1.0);
    }
}

TEST_CASE("buoy: the five shapes, where they start, and their range") {
    const ParamInfo& rate = paramOf(Buoy::moduleInfo(), Buoy::kRate);
    struct Expect {
        int shape;
        float at0, atQuarter, atHalf;
    };
    const Expect shapes[5] = {{Buoy::kSine, 0.f, 1.f, 0.f},
                              {Buoy::kTriangle, 0.f, 1.f, 0.f},
                              {Buoy::kRampUp, -1.f, -0.5f, 0.f},
                              {Buoy::kRampDown, 1.f, 0.5f, 0.f},
                              {Buoy::kSquare, 1.f, 1.f, -1.f}};
    for (const Expect& e : shapes) {
        CAPTURE(e.shape);
        CHECK(Buoy::shapeAt(e.shape, 0.f) == doctest::Approx(e.at0).epsilon(1e-4));
        CHECK(Buoy::shapeAt(e.shape, 0.25f) == doctest::Approx(e.atQuarter).epsilon(1e-4));
        CHECK(Buoy::shapeAt(e.shape, 0.5f) == doctest::Approx(e.atHalf).epsilon(1e-4));
        // Through the source: 1.5 Hz for 4 s covers every part of the cycle many times.
        for (int uni = 0; uni < 2; ++uni) {
            std::unique_ptr<Buoy> m = fresh<Buoy>();
            m->setParam(Buoy::kRate, expValue(rate, 1.5));
            m->setParam(Buoy::kShape, stepValue(e.shape, 5));
            m->setParam(Buoy::kPolarity, float(uni));
            const std::vector<float> out = run(*m, 4 * kBlocksPerSecond);
            CHECK(out[0] == doctest::Approx(uni ? 0.5f * (e.at0 + 1.f) : e.at0).epsilon(1e-4));
            float lo = 9.f, hi = -9.f;
            for (float v : out) {
                lo = std::min(lo, v);
                hi = std::max(hi, v);
            }
            CHECK(hi <= 1.f);
            CHECK(hi > 0.99f);
            CHECK(lo >= (uni ? 0.f : -1.f));
            CHECK(lo < (uni ? 0.01f : -0.99f));
        }
    }
}

TEST_CASE("buoy: phase shifts the cycle") {
    std::unique_ptr<Buoy> m = fresh<Buoy>();
    m->setParam(Buoy::kPhase, 0.25f);   // 90 degrees: a sine starts at its top
    CHECK(m->tick(stopped()) == doctest::Approx(1.f).epsilon(1e-4));
    m->setParam(Buoy::kPhase, 0.75f);
    std::unique_ptr<Buoy> n = fresh<Buoy>();
    n->setParam(Buoy::kPhase, 0.75f);
    CHECK(n->tick(stopped()) == doctest::Approx(-1.f).epsilon(1e-4));
}

TEST_CASE("buoy: synced, the tape's beat sets the phase, through a loop and a locate") {
    std::unique_ptr<Buoy> m = fresh<Buoy>();
    m->setParam(Buoy::kSync, stepValue(4, modsrc::kSyncSteps));   // 1 bar: four beats a cycle
    REQUIRE(std::string(modsrc::kSyncLabels[4]) == "1 bar");
    ModInput in = stopped();
    in.clock.bpm = 97.0;
    in.clock.playing = true;
    // The tape plays a little, wraps a loop back, then is located somewhere else.
    std::vector<double> beats;
    for (double b = 3.0; b < 7.0; b += 97.0 / 60.0 * kBlockSec) beats.push_back(b);
    for (double b = 3.0; b < 5.0; b += 97.0 / 60.0 * kBlockSec) beats.push_back(b);   // the loop again
    for (double b = 123.37; b < 125.0; b += 97.0 / 60.0 * kBlockSec) beats.push_back(b);   // a locate
    for (double b : beats) {
        in.clock.beat = b;
        const float v = m->tick(in);
        CAPTURE(b);
        REQUIRE(v == doctest::Approx(Buoy::shapeAt(Buoy::kSine, float(frac(b / 4.0)))).epsilon(1e-5));
    }
    // Stopped, it runs on at the tempo's rate: one cycle in four beats.
    CHECK(m->rateHz() == doctest::Approx(97.0 / 60.0 / 4.0));
    in.clock.playing = false;
    const std::vector<float> out = run(*m, int(4.0 * 60.0 / 97.0 * kBlocksPerSecond * 5.0 + 0.5), in);
    CHECK(std::abs(risingZeroCrossings(out) - 5) <= 1);

    // A phase offset counts from the bar line.
    std::unique_ptr<Buoy> o = fresh<Buoy>();
    o->setParam(Buoy::kSync, stepValue(6, modsrc::kSyncSteps));   // 1/4: a cycle a beat
    o->setParam(Buoy::kPhase, 0.5f);
    o->setParam(Buoy::kShape, stepValue(Buoy::kRampUp, 5));
    in.clock.playing = true;
    in.clock.beat = 10.25;
    CHECK(o->tick(in) == doctest::Approx(Buoy::shapeAt(Buoy::kRampUp, 0.75f)).epsilon(1e-5));
}

TEST_CASE("buoy: key trigger restarts the cycle at each note; a chord is one restart") {
    std::unique_ptr<Buoy> m = fresh<Buoy>();
    m->setParam(Buoy::kTrigger, 1.f);
    run(*m, 123);
    ModInput key = stopped();
    key.keys = 3;
    const float first = m->tick(key);
    CHECK(first == doctest::Approx(0.f).epsilon(1e-6));   // a sine starts at zero
    const std::vector<float> after = run(*m, 100);
    for (int i = 0; i < 100; ++i) {
        CAPTURE(i);
        CHECK(after[(size_t)i] == doctest::Approx(Buoy::shapeAt(Buoy::kSine, float(frac((i + 1) * m->rateHz() * kBlockSec)))).epsilon(1e-4));
    }
    // In free trigger a key changes nothing.
    std::unique_ptr<Buoy> f = fresh<Buoy>(), g = fresh<Buoy>();
    run(*f, 50);
    run(*g, 50);
    CHECK(f->tick(key) == g->tick(stopped()));
}

TEST_CASE("buoy: fade brings the output in after a restart and after the tape starts") {
    std::unique_ptr<Buoy> m = fresh<Buoy>();
    m->setParam(Buoy::kTrigger, 1.f);
    m->setParam(Buoy::kShape, stepValue(Buoy::kSquare, 5));
    m->setParam(Buoy::kRate, 0.f);     // 0.02 Hz: the square stays high for 25 s
    m->setParam(Buoy::kFade, 0.1f);    // 1 s
    CHECK(m->tick(stopped()) == 1.f);  // a fresh Buoy starts faded in
    ModInput key = stopped();
    key.keys = 1;
    CHECK(m->tick(key) == 0.f);
    const std::vector<float> out = run(*m, kBlocksPerSecond + 10);
    CHECK(out[(size_t)kBlocksPerSecond / 2 - 1] == doctest::Approx(0.5f).epsilon(0.01));
    CHECK(out.back() == 1.f);
    // The tape starting restarts the fade too.
    ModInput playing = stopped();
    playing.clock.playing = true;
    CHECK(m->tick(playing) == 0.f);
}

TEST_CASE("buoy: smooth rounds off the square's edges") {
    const ParamInfo& rate = paramOf(Buoy::moduleInfo(), Buoy::kRate);
    float biggest[2] = {0.f, 0.f};
    for (int s = 0; s < 2; ++s) {
        std::unique_ptr<Buoy> m = fresh<Buoy>();
        m->setParam(Buoy::kRate, expValue(rate, 2.0));
        m->setParam(Buoy::kShape, stepValue(Buoy::kSquare, 5));
        m->setParam(Buoy::kSmooth, s ? 0.2f : 0.f);   // a window of a tenth of a cycle, 50 ms
        const std::vector<float> out = run(*m, 2 * kBlocksPerSecond);
        for (size_t i = 1; i < out.size(); ++i) biggest[s] = std::max(biggest[s], std::fabs(out[i] - out[i - 1]));
    }
    CHECK(biggest[0] == doctest::Approx(2.f));
    CHECK(biggest[1] < 0.06f);   // the edge is a ramp of 2 over 37.5 blocks
}

// Wave 5: smooth used to be a lag, which shrank the swing (to almost nothing at fast rates).
// Now it rounds the shape within the cycle and scales it back up to its peaks.

TEST_CASE("buoy: smoothed shapes still reach -1 and 1, and at full smooth a square or a ramp is a triangle") {
    for (int shape = 0; shape < 5; ++shape) {
        for (float smooth : {0.001f, 0.1f, 0.3f, 0.5f, 0.75f, 1.f}) {
            CAPTURE(shape);
            CAPTURE(smooth);
            float lo = 9.f, hi = -9.f;
            for (int i = 0; i < 20000; ++i) {
                const float v = Buoy::smoothShapeAt(shape, float(i) / 20000.f, smooth);
                lo = std::min(lo, v);
                hi = std::max(hi, v);
            }
            CHECK(hi <= 1.f);
            CHECK(lo >= -1.f);
            CHECK(hi > 0.9995f);
            CHECK(lo < -0.9995f);
        }
    }
    for (int i = 0; i < 64; ++i) {
        const float p = float(i) / 64.f;
        CAPTURE(p);
        CHECK(Buoy::smoothShapeAt(Buoy::kSquare, p, 1.f) == doctest::Approx(Buoy::shapeAt(Buoy::kTriangle, p)).epsilon(1e-4));
        CHECK(Buoy::smoothShapeAt(Buoy::kRampUp, p, 1.f) == doctest::Approx(-Buoy::shapeAt(Buoy::kTriangle, p)).epsilon(1e-4));
        CHECK(Buoy::smoothShapeAt(Buoy::kRampDown, p, 1.f) == doctest::Approx(Buoy::shapeAt(Buoy::kTriangle, p)).epsilon(1e-4));
        // A sine has no corners: smooth leaves it alone. Smooth 0 is the raw shape.
        CHECK(Buoy::smoothShapeAt(Buoy::kSine, p, 0.7f) == Buoy::shapeAt(Buoy::kSine, p));
        CHECK(Buoy::smoothShapeAt(Buoy::kTriangle, p, 0.f) == Buoy::shapeAt(Buoy::kTriangle, p));
    }
    // It does change the shape: a smoothed triangle is rounder at its peak.
    CHECK(Buoy::smoothShapeAt(Buoy::kTriangle, 0.25f + 0.05f, 1.f) > Buoy::shapeAt(Buoy::kTriangle, 0.25f + 0.05f) + 0.05f);
}

TEST_CASE("buoy: the swing is the same at every smooth setting and every rate, free and synced (within 1 %)") {
    // A source gives one value a block, so a fast cycle is seen at a few dozen points and a
    // rounded peak can fall between two of them (at 20 Hz a cycle is 37.5 blocks, and the
    // points repeat every two cycles). What a setting can reach is therefore measured over
    // eight alignments of the cycle against the blocks, a fraction of a block apart, as the
    // tape position and restarts give in use. A ramp's and a square's extremes sit on the
    // blocks by construction, so those are the hardest cases.
    const ParamInfo& rate = paramOf(Buoy::moduleInfo(), Buoy::kRate);
    constexpr int kAlignments = 8;
    struct Reach {
        float lo = 9.f, hi = -9.f;
        void add(const std::vector<float>& out) {
            for (float v : out) {
                lo = std::min(lo, v);
                hi = std::max(hi, v);
            }
        }
        float swing() const { return hi - lo; }
    };
    int checked = 0;
    for (int shape = 0; shape < 5; ++shape) {
        for (int uni = 0; uni < 2; ++uni) {
            // Free: from very slow to the top of the range.
            for (double hz : {0.05, 0.4, 1.0, 4.0, 11.0, 20.0}) {
                const double blocksPerCycle = double(kBlocksPerSecond) / hz;
                const int blocks = std::max(2 * kBlocksPerSecond, int(2.2 * blocksPerCycle));
                float plain = 0.f;
                for (float smooth : {0.f, 0.25f, 0.5f, 1.f}) {
                    Reach r;
                    for (int k = 0; k < kAlignments; ++k) {
                        std::unique_ptr<Buoy> m = fresh<Buoy>();
                        m->setParam(Buoy::kRate, expValue(rate, hz));
                        m->setParam(Buoy::kShape, stepValue(shape, 5));
                        m->setParam(Buoy::kPolarity, float(uni));
                        m->setParam(Buoy::kSmooth, smooth);
                        m->setParam(Buoy::kPhase, float(k) / float(kAlignments) / float(blocksPerCycle));
                        r.add(run(*m, blocks));
                    }
                    if (smooth == 0.f) plain = r.swing();
                    CAPTURE(shape);
                    CAPTURE(uni);
                    CAPTURE(hz);
                    CAPTURE(smooth);
                    CHECK(r.swing() >= 0.99f * plain);
                    CHECK(r.swing() <= (uni ? 1.f : 2.f));
                    ++checked;
                }
            }
            // Synced, with the tape playing: 1 bar down to a thirty-second note, at two tempos
            // (at 400 bpm a thirty-second is a 53 Hz cycle, past the free range).
            for (int sync : {4, 6, 10, 12}) {
                for (double bpm : {120.0, 400.0}) {
                    const double perBlock = kBlockSec * bpm / 60.0;   // beats
                    float plain = 0.f;
                    for (float smooth : {0.f, 0.5f, 1.f}) {
                        Reach r;
                        for (int k = 0; k < kAlignments; ++k) {
                            std::unique_ptr<Buoy> m = fresh<Buoy>();
                            m->setParam(Buoy::kSync, stepValue(sync, modsrc::kSyncSteps));
                            m->setParam(Buoy::kShape, stepValue(shape, 5));
                            m->setParam(Buoy::kPolarity, float(uni));
                            m->setParam(Buoy::kSmooth, smooth);
                            ModInput in = stopped();
                            in.clock.bpm = bpm;
                            double beat = 0.37 + perBlock * double(k) / double(kAlignments);
                            r.add(play(*m, 3 * kBlocksPerSecond, beat, in));
                        }
                        if (smooth == 0.f) plain = r.swing();
                        CAPTURE(shape);
                        CAPTURE(uni);
                        CAPTURE(sync);
                        CAPTURE(bpm);
                        CAPTURE(smooth);
                        CHECK(r.swing() >= 0.99f * plain);
                        CHECK(r.swing() <= (uni ? 1.f : 2.f));
                        ++checked;
                    }
                }
            }
        }
    }
    CHECK(checked == 5 * 2 * (6 * 4 + 4 * 2 * 3));

    // Without the alignments, a single run at a rate that does not divide the block rate sees
    // the same: 19.3 Hz drifts across every alignment by itself.
    for (int shape = 0; shape < 5; ++shape) {
        float pp[2];
        for (int s = 0; s < 2; ++s) {
            std::unique_ptr<Buoy> m = fresh<Buoy>();
            m->setParam(Buoy::kRate, expValue(rate, 19.3));
            m->setParam(Buoy::kShape, stepValue(shape, 5));
            m->setParam(Buoy::kSmooth, s ? 1.f : 0.f);
            Reach r;
            r.add(run(*m, 20 * kBlocksPerSecond));
            pp[s] = r.swing();
        }
        CAPTURE(shape);
        CHECK(pp[1] >= 0.99f * pp[0]);
    }
}

// ---- Gull, the random source ----

TEST_CASE("gull: steps at its rate, holds between steps, and covers its range") {
    std::unique_ptr<Gull> m = fresh<Gull>();   // 4 steps a second, chance 100 %, no glide
    const std::vector<float> out = run(*m, 10 * kBlocksPerSecond);
    int changes = 0;
    float lo = 9.f, hi = -9.f;
    for (size_t i = 1; i < out.size(); ++i) {
        changes += out[i] != out[i - 1] ? 1 : 0;
        lo = std::min(lo, out[i]);
        hi = std::max(hi, out[i]);
    }
    CHECK(changes == doctest::Approx(40).epsilon(0.05));
    CHECK(lo < -0.8f);
    CHECK(hi > 0.8f);
    // Unipolar: the same pattern on 0..1.
    std::unique_ptr<Gull> u = fresh<Gull>();
    u->setParam(Gull::kPolarity, 1.f);
    const std::vector<float> uo = run(*u, 10 * kBlocksPerSecond);
    for (size_t i = 0; i < uo.size(); ++i) REQUIRE(uo[i] == doctest::Approx(0.5f * (out[i] + 1.f)));
}

TEST_CASE("gull: glide slides between the values instead of jumping") {
    std::unique_ptr<Gull> stepped = fresh<Gull>(), glided = fresh<Gull>();
    glided->setParam(Gull::kGlide, 1.f);
    const std::vector<float> a = run(*stepped, 5 * kBlocksPerSecond), b = run(*glided, 5 * kBlocksPerSecond);
    float jumpA = 0.f, jumpB = 0.f;
    for (size_t i = 1; i < a.size(); ++i) {
        jumpA = std::max(jumpA, std::fabs(a[i] - a[i - 1]));
        jumpB = std::max(jumpB, std::fabs(b[i] - b[i - 1]));
    }
    CHECK(jumpA > 0.5f);
    // An S-curve over a 187-block step moves at most 1.5 x (range / 187) a block.
    CHECK(jumpB < 0.02f);
    // The glide lands on the same values at the end of each step.
    for (int step = 1; step < 18; ++step) {
        const size_t lastBlock = (size_t)(step * 187.5) - 1;
        CHECK(b[lastBlock] == doctest::Approx(a[lastBlock]).epsilon(0.02));
    }
}

TEST_CASE("gull: glide never shrinks the swing: every step arrives, at any rate, free and synced") {
    const ParamInfo& rate = paramOf(Gull::moduleInfo(), Gull::kRate);
    auto compare = [](const std::vector<float>& stepped, const std::vector<float>& glided, float tolerance) {
        // The last block of every step (where the stepped one is about to jump) has arrived.
        int steps = 0;
        float lo[2] = {9.f, 9.f}, hi[2] = {-9.f, -9.f};
        for (size_t i = 0; i + 1 < stepped.size(); ++i) {
            if (stepped[i] != stepped[i + 1]) {
                ++steps;
                REQUIRE(glided[i] == doctest::Approx(stepped[i]).epsilon(tolerance));
            }
            lo[0] = std::min(lo[0], stepped[i]);
            hi[0] = std::max(hi[0], stepped[i]);
            lo[1] = std::min(lo[1], glided[i]);
            hi[1] = std::max(hi[1], glided[i]);
        }
        CHECK(steps > 20);
        CHECK(hi[1] - lo[1] >= 0.99f * (hi[0] - lo[0]));
    };
    for (double hz : {0.5, 4.0, 15.0, 30.0}) {
        for (float glide : {0.5f, 1.f}) {
            CAPTURE(hz);
            CAPTURE(glide);
            std::unique_ptr<Gull> stepped = fresh<Gull>(), glided = fresh<Gull>();
            stepped->setParam(Gull::kRate, expValue(rate, hz));
            glided->setParam(Gull::kRate, expValue(rate, hz));
            glided->setParam(Gull::kGlide, glide);
            const int blocks = int(std::max(4.0, 60.0 / hz) * kBlocksPerSecond);
            compare(run(*stepped, blocks), run(*glided, blocks), 1e-6f);
        }
    }
    // Synced: a sixteenth at 120 bpm, and a thirty-second at 400, where wave 4's glide stopped
    // 1.5 % short of each value.
    for (int sync : {10, 12}) {
        const double bpm = sync == 12 ? 400.0 : 120.0;
        CAPTURE(sync);
        std::unique_ptr<Gull> stepped = fresh<Gull>(), glided = fresh<Gull>();
        stepped->setParam(Gull::kSync, stepValue(sync, modsrc::kSyncSteps));
        glided->setParam(Gull::kSync, stepValue(sync, modsrc::kSyncSteps));
        glided->setParam(Gull::kGlide, 1.f);
        ModInput in = stopped();
        in.clock.bpm = bpm;
        double a = 0.1, b = 0.1;
        const std::vector<float> s = play(*stepped, 6 * kBlocksPerSecond, a, in);
        const std::vector<float> g = play(*glided, 6 * kBlocksPerSecond, b, in);
        compare(s, g, 1e-4f);
    }
}

TEST_CASE("gull: synced, the tape plays the same values every time it passes the same place") {
    std::unique_ptr<Gull> m = fresh<Gull>();
    m->setParam(Gull::kSync, stepValue(10, modsrc::kSyncSteps));   // 1/16
    REQUIRE(std::string(modsrc::kSyncLabels[10]) == "1/16");
    double beat = 0.0;
    const std::vector<float> first = play(*m, 1500, beat);
    beat = 0.0;   // the loop comes round
    const std::vector<float> second = play(*m, 1500, beat);
    CHECK(first == second);
    // Every block's value is its step's: the step number is the beat in sixteenths.
    beat = 7.31;  // a locate
    ModInput in = stopped();
    in.clock.playing = true;
    in.clock.beat = beat;
    CHECK(m->tick(in) == m->valueAt((int64_t)std::floor(7.31 / 0.25)));
    CHECK(m->step() == 29);
    // A step every sixteenth: 1500 blocks at 120 bpm are 4 beats, so 15 changes after the first.
    int changes = 0;
    for (size_t i = 1; i < first.size(); ++i) changes += first[i] != first[i - 1] ? 1 : 0;
    CHECK(changes >= 14);
    CHECK(changes <= 16);
}

TEST_CASE("gull: the loop repeats the pattern, the seed changes it, chance holds values") {
    std::unique_ptr<Gull> m = fresh<Gull>();
    m->setParam(Gull::kLoop, stepValue(3, Gull::kLoopChoices));   // 4 steps
    REQUIRE(m->loopLength() == 4);
    for (int64_t n = -20; n < 50; ++n) CHECK(m->valueAt(n) == m->valueAt(n + 4));
    int distinct = 0;
    for (int64_t n = 1; n < 4; ++n) distinct += m->valueAt(n) != m->valueAt(0) ? 1 : 0;
    CHECK(distinct == 3);

    std::unique_ptr<Gull> a = fresh<Gull>(), b = fresh<Gull>();
    b->setParam(Gull::kSeed, stepValue(5, Gull::kSeeds));
    int same = 0;
    for (int64_t n = 0; n < 64; ++n) same += a->valueAt(n) == b->valueAt(n) ? 1 : 0;
    CHECK(same == 0);

    // Chance 0: one value forever. Chance 50 %: about half the steps move.
    std::unique_ptr<Gull> still = fresh<Gull>();
    still->setParam(Gull::kChance, 0.f);
    const std::vector<float> s = run(*still, 5 * kBlocksPerSecond);
    for (float v : s) REQUIRE(v == s[0]);
    std::unique_ptr<Gull> half = fresh<Gull>();
    half->setParam(Gull::kChance, 0.5f);
    int moved = 0;
    for (int64_t n = 1; n < 2001; ++n) moved += half->valueAt(n) != half->valueAt(n - 1) ? 1 : 0;
    CHECK(moved == doctest::Approx(1000).epsilon(0.08));
}

TEST_CASE("gull: key trigger takes a new value at each note and only then") {
    std::unique_ptr<Gull> m = fresh<Gull>();
    m->setParam(Gull::kTrigger, 1.f);
    ModInput key = stopped();
    key.keys = 2;
    std::vector<float> out;
    for (int i = 0; i < 3000; ++i) out.push_back(m->tick(i % 400 == 399 ? key : stopped()));
    for (size_t i = 1; i < out.size(); ++i) {
        CAPTURE(i);
        CHECK((out[i] != out[i - 1]) == (i % 400 == 399));
    }
}

// ---- Wake, the envelope follower ----

TEST_CASE("wake: reads the level on its decibel scale, between the floor and full scale") {
    struct Case {
        float level, gainDb, floorDb, expect;
    };
    const Case cases[] = {{1.f, 0.f, -48.f, 1.f},
                          {0.5f, 0.f, -48.f, float((-6.0206 + 48.0) / 48.0)},
                          {0.00398107f, 0.f, -48.f, 0.f},   // -48 dBFS: the floor
                          {0.f, 0.f, -48.f, 0.f},
                          {0.1f, 12.f, -60.f, float((-20.0 + 12.0 + 60.0) / 60.0)},
                          {0.25f, 24.f, -24.f, 1.f}};
    for (const Case& c : cases) {
        CAPTURE(c.level);
        CAPTURE(c.gainDb);
        std::unique_ptr<Wake> m = fresh<Wake>();
        m->setParam(Wake::kGain, (c.gainDb + 12.f) / 48.f);
        m->setParam(Wake::kFloor, (c.floorDb + 72.f) / 60.f);
        m->setParam(Wake::kRelease, 0.f);   // 10 ms, so a fall settles too
        ModInput in = stopped();
        in.levelPre = c.level;
        const std::vector<float> out = run(*m, kBlocksPerSecond, in);
        CHECK(out.back() == doctest::Approx(c.expect).epsilon(0.002));
    }
}

TEST_CASE("wake: attack, release, and hold, measured") {
    const ParamInfo& atk = paramOf(Wake::moduleInfo(), Wake::kAttack);
    const ParamInfo& rel = paramOf(Wake::moduleInfo(), Wake::kRelease);
    std::unique_ptr<Wake> m = fresh<Wake>();
    m->setParam(Wake::kAttack, expValue(atk, 100.0));
    m->setParam(Wake::kRelease, expValue(rel, 500.0));
    ModInput loud = stopped();
    loud.levelPre = 1.f;
    // Up: 63 % of the way after 100 ms (75 blocks).
    const std::vector<float> up = run(*m, 75, loud);
    CHECK(up.back() == doctest::Approx(1.0 - std::exp(-1.0)).epsilon(0.01));
    run(*m, 2000, loud);
    // Down: 37 % left after 500 ms (375 blocks).
    const std::vector<float> down = run(*m, 375);
    CHECK(down.back() == doctest::Approx(std::exp(-1.0)).epsilon(0.01));

    // Hold keeps the peak for 200 ms before the release starts.
    std::unique_ptr<Wake> h = fresh<Wake>();
    h->setParam(Wake::kAttack, 0.f);
    h->setParam(Wake::kHold, 0.4f);   // 200 ms
    run(*h, 100, loud);
    const std::vector<float> held = run(*h, 300);
    const float peak = held[0];
    CHECK(peak > 0.99f);
    CHECK(held[148] == peak);   // 149 blocks is 199 ms
    CHECK(held[160] < peak);
}

TEST_CASE("wake: its times do not shrink the swing: a held level reaches its reading at the slowest settings") {
    // Wave 5 checked Wake for Buoy's old fault. Its attack and release are how fast it follows,
    // and a level that is held long enough is always reached in full, bipolar or not: there is
    // nothing to put right.
    for (int bipolar = 0; bipolar < 2; ++bipolar) {
        std::unique_ptr<Wake> m = fresh<Wake>();
        m->setParam(Wake::kAttack, 1.f);    // 500 ms
        m->setParam(Wake::kRelease, 1.f);   // 5 s
        m->setParam(Wake::kHold, 1.f);      // 500 ms
        m->setParam(Wake::kPolarity, bipolar ? 0.f : 1.f);
        ModInput full = stopped();
        full.levelPre = 1.f;
        const std::vector<float> up = run(*m, 5 * kBlocksPerSecond, full);   // ten attack times
        CHECK(up.back() >= 0.99f);
        const std::vector<float> down = run(*m, 40 * kBlocksPerSecond);      // eight release times
        CHECK(down.back() <= (bipolar ? -0.99f : 0.01f));
    }
}

TEST_CASE("wake: gate mode, the post-fx input, and bipolar") {
    std::unique_ptr<Wake> g = fresh<Wake>();
    g->setParam(Wake::kMode, 1.f);
    g->setParam(Wake::kAttack, 0.f);
    g->setParam(Wake::kRelease, 0.f);
    ModInput quiet = stopped(), above = stopped();
    quiet.levelPre = 0.001f;   // -60 dBFS: under the -48 dB floor
    above.levelPre = 0.01f;    // -40 dBFS: over it
    CHECK(run(*g, 200, above).back() == doctest::Approx(1.f).epsilon(1e-4));
    CHECK(run(*g, 200, quiet).back() == doctest::Approx(0.f).epsilon(1e-4));

    // "post fx" reads the level after the effects.
    std::unique_ptr<Wake> pre = fresh<Wake>(), post = fresh<Wake>();
    post->setParam(Wake::kListen, 1.f);
    ModInput in = stopped();
    in.levelPre = 1.f;
    in.levelPost = 0.f;
    CHECK(run(*pre, 500, in).back() > 0.99f);
    CHECK(run(*post, 500, in).back() == 0.f);

    // Bipolar: silence is -1 and full scale +1.
    std::unique_ptr<Wake> b = fresh<Wake>();
    b->setParam(Wake::kPolarity, 0.f);
    CHECK(b->tick(stopped()) == -1.f);
    in.levelPre = 1.f;
    CHECK(run(*b, 1000, in).back() == doctest::Approx(1.f).epsilon(1e-4));
}

// ---- cost ----

TEST_CASE("benchmark: one tick of each source") {
    for (int k = 0; k < registry().count(ModuleKind::Mod); ++k) {
        const ModuleInfo* info = registry().at(ModuleKind::Mod, k);
        std::unique_ptr<Modulator> m(registry().makeModulator(info->id));
        m->prepare(kSampleRate);
        m->setParam(4, 0.4f);   // synced where there is a sync
        ModInput in = stopped();
        in.clock.playing = true;
        in.levelPre = 0.3f;
        const int ticks = 2000000;
        float sink = 0.f;
        const auto began = std::chrono::steady_clock::now();
        for (int i = 0; i < ticks; ++i) {
            in.clock.beat += 0.005;
            sink += m->tick(in);
        }
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
        const double perTick = took / ticks;
        std::printf("[benchmark] %-10s %.1f ns a block = %.4f%% of real time\n", info->id, perTick * 1e9,
                    100.0 * perTick / kBlockSec);
        CHECK(std::isfinite(sink));
        CHECK(perTick < 0.0005 * kBlockSec);   // well under 0.05 % of real time
    }
}
