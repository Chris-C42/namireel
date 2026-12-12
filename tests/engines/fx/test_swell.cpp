// SPDX-License-Identifier: GPL-3.0-or-later
// nami.swell: the LFO's rate (free and synced), how far depth sweeps the delay and the
// phaser's notches, stereo spread, and what it publishes.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engines/fx/swell.h"
#include "fx_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

float rateKnob(double hz) { return (float)(std::log(hz / 0.03) / std::log(10.0 / 0.03)); }

// Chorus, wet only, no feedback, no spread.
void clean(Swell& s, int kind = Swell::kChorus) {
    s.setParam(Swell::kRate, rateKnob(0.5));
    s.setParam(Swell::kDepth, 1.f);
    s.setParam(Swell::kColour, 0.f);
    s.setParam(Swell::kMix, 1.f);
    s.setParam(Swell::kKind, (float)kind / 3.f);
    s.setParam(Swell::kSpread, 0.f);
    s.setParam(Swell::kSync, 0.f);
    s.setParam(Swell::kStages, 0.4f);
}

// How the pitch of a 1 kHz tone through the effect moves: its frequency every 5 ms.
std::vector<double> pitchTrack(Swell& s, int seconds, const HostClock& clock = HostClock()) {
    Stereo io = silence(48000 * seconds);
    addSine(io, 1000.0, 0.3f);
    process(s, io, clock);
    std::vector<double> f;
    for (size_t at = 4800; at + 480 <= io.frames(); at += 240) f.push_back(crossingHz(io.l, at, at + 480));
    return f;
}

// Cycles per second of a slowly wobbling series sampled every 5 ms.
double wobbleHz(const std::vector<double>& f) {
    double mean = 0.0;
    for (double v : f) mean += v;
    mean /= (double)f.size();
    int ups = 0;
    size_t first = 0, last = 0;
    for (size_t i = 1; i < f.size(); ++i)
        if (f[i - 1] < mean && f[i] >= mean) {
            if (ups == 0) first = i;
            last = i;
            ++ups;
        }
    return ups > 1 ? (double)(ups - 1) / ((double)(last - first) * 0.005) : 0.0;
}

double swing(const std::vector<double>& f) {
    double lo = 1e9, hi = -1e9;
    for (double v : f) {
        lo = std::fmin(lo, v);
        hi = std::fmax(hi, v);
    }
    return 0.5 * (hi - lo);
}

}  // namespace

TEST_CASE("Swell: module info") {
    const ModuleInfo& info = Swell::moduleInfo();
    CHECK(std::string(info.id) == "nami.swell");
    CHECK(std::string(info.name) == "Swell");
    const char* ids[8] = {"rate", "depth", "colour", "mix", "kind", "spread", "sync", "stages"};
    for (int i = 0; i < 8; ++i) {
        REQUIRE(paramAt(info, i));
        CHECK(std::string(paramAt(info, i)->id) == ids[i]);
    }
    CHECK(paramAt(info, Swell::kKind)->steps == 4);
    CHECK(std::string(paramAt(info, Swell::kKind)->labels[1]) == "ensemble");
    CHECK(paramAt(info, Swell::kSync)->steps == 4);
    CHECK(std::string(paramAt(info, Swell::kSync)->labels[3]) == "4 bars");
}

TEST_CASE("Swell: the modulation rate is the rate control's") {
    enableFlushToZero();
    for (double hz : {0.5, 2.0, 5.0}) {
        Swell s;
        clean(s);
        s.setParam(Swell::kRate, rateKnob(hz));
        const double got = wobbleHz(pitchTrack(s, 9));
        std::printf("Swell rate set to %.2f Hz: the pitch wobbles at %.3f Hz\n", hz, got);
        CHECK(got == doctest::Approx(hz).epsilon(0.05));
        CHECK(s.rateHz() == doctest::Approx((float)hz).epsilon(0.001));
    }
}

TEST_CASE("Swell: synced rates follow the tempo, and lock to the tape's beat") {
    enableFlushToZero();
    struct Case {
        int sync;
        double bpm, hz;
    };
    const Case cases[] = {{1, 120.0, 0.5}, {2, 120.0, 0.25}, {3, 90.0, 90.0 / 960.0}, {1, 97.0, 97.0 / 240.0}};
    for (const Case& c : cases) {
        Swell s;
        clean(s);
        s.setParam(Swell::kSync, (float)c.sync / 3.f);
        s.setParam(Swell::kRate, 1.f);  // ignored while synced
        HostClock clock;
        clock.bpm = c.bpm;
        Stereo io = silence(kBlock);
        process(s, io, clock);
        CAPTURE(c.sync);
        CAPTURE(c.bpm);
        CHECK(s.rateHz() == doctest::Approx((float)c.hz).epsilon(0.001));
    }
    {
        Swell s;
        clean(s);
        s.setParam(Swell::kSync, 1.f / 3.f);
        HostClock clock;
        clock.bpm = 120.0;
        const double got = wobbleHz(pitchTrack(s, 13, clock));
        std::printf("Swell synced to 1 bar at 120 bpm: the pitch wobbles at %.3f Hz\n", got);
        CHECK(got == doctest::Approx(0.5).epsilon(0.05));
    }
    // With the tape running the LFO's phase is the tape's position in the bar, even after a
    // jump in the tape.
    Swell s;
    clean(s);
    s.setParam(Swell::kSync, 1.f / 3.f);
    Stereo io = silence(kBlock);
    LiveState live;
    double beat = 6.0;
    for (int b = 0; b < 3000; ++b) {
        if (b == 1500) beat = 41.7;  // the tape jumps
        HostClock clock;
        clock.bpm = 120.0;
        clock.playing = true;
        clock.beat = beat;
        addNoise(io, 0, kBlock, 0.2f, 5, true);
        s.process(io.l.data(), io.r.data(), kBlock, clock);
        beat += 2.0 * kBlock / 48000.0;
    }
    s.publish(live);
    const double want = (beat - 16.0 * 2.0 / 48000.0) / 4.0;
    CHECK(std::fabs(fx::wrapHalf(live.v[Swell::kLivePhase] - (float)(want - std::floor(want)))) < 0.01);
}

TEST_CASE("Swell: depth sets how far the delay sweeps") {
    enableFlushToZero();
    for (int kind : {(int)Swell::kChorus, (int)Swell::kFlanger}) {
        double dev[3];
        int k = 0;
        for (float d : {0.25f, 0.5f, 1.f}) {
            Swell s;
            clean(s, kind);
            s.setParam(Swell::kDepth, d);
            if (kind == Swell::kFlanger) s.setParam(Swell::kStages, 1.f);  // the longest flange, read whole chunks
            dev[k++] = swing(pitchTrack(s, 5));
            std::printf("Swell kind %d, depth %.2f: the pitch of 1 kHz swings %.1f Hz\n", kind, (double)d, dev[k - 1]);
        }
        CAPTURE(kind);
        if (kind == Swell::kChorus) {
            // The chorus sweep is proportional to depth.
            CHECK(dev[1] / dev[0] == doctest::Approx(2.0).epsilon(0.15));
            CHECK(dev[2] / dev[1] == doctest::Approx(2.0).epsilon(0.15));
        } else {
            // The flanger's is exponential in depth: it grows faster than in proportion.
            CHECK(dev[1] > 2.0 * dev[0]);
            CHECK(dev[2] > 2.0 * dev[1]);
        }
    }
}

TEST_CASE("Swell: depth sets how far the phaser's notches sweep") {
    // Probe tones one at a time through a 4-stage phaser at half mix: a tone is notched when
    // its level dips below a tenth of its loudest as a notch passes over it. A deeper sweep
    // carries the notches over more of the probes.
    enableFlushToZero();
    const double probes[12] = {100, 150, 220, 330, 500, 750, 1100, 1700, 2500, 3700, 5500, 8000};
    int notched[3] = {0, 0, 0};
    const float depths[3] = {0.f, 0.5f, 1.f};
    for (int k = 0; k < 3; ++k) {
        for (double hz : probes) {
            Swell s;
            clean(s, Swell::kPhaser);
            s.setParam(Swell::kStages, 0.2f);  // 4 stages
            s.setParam(Swell::kMix, 0.5f);
            s.setParam(Swell::kRate, rateKnob(0.2));
            s.setParam(Swell::kDepth, depths[k]);
            Stereo io = silence(48000 * 6);
            addSine(io, hz, 0.3f);
            process(s, io);
            double lo = 1e9, hi = 0.0;
            const size_t win = (size_t)(48000.0 / hz * 4.0) > 960 ? (size_t)(48000.0 / hz * 4.0) : 960;
            for (size_t at = 24000; at + win <= io.frames(); at += win / 2) {
                const double a = toneAmplitude(io.l, at, at + win, hz);
                lo = std::fmin(lo, a);
                hi = std::fmax(hi, a);
            }
            if (lo < 0.1 * hi) ++notched[k];
        }
        std::printf("Swell phaser, depth %.1f: %d of 12 probe tones notched\n", (double)depths[k], notched[k]);
    }
    CHECK(notched[0] <= 1);
    CHECK(notched[1] >= 6);
    CHECK(notched[2] > notched[1]);
}

TEST_CASE("Swell: spread offsets the sides; ensemble and chorus widen a centred sound") {
    enableFlushToZero();
    for (float spread : {0.f, 1.f}) {
        Swell s;
        clean(s);
        s.setParam(Swell::kSpread, spread);
        s.setParam(Swell::kMix, 0.5f);
        Stereo io = silence(48000 * 2);
        addNoise(io, 0, io.frames(), 0.3f, 3, false);  // the same noise both sides
        LiveState live;
        process(s, io);
        s.publish(live);
        const double c = correlation(io.l, io.r, 24000, 96000);
        std::printf("Swell spread %.0f: left/right correlation %.3f, modulation %.2f / %.2f\n", (double)spread, c,
                    (double)live.v[Swell::kLiveLeft], (double)live.v[Swell::kLiveRight]);
        if (spread == 0.f) {
            CHECK(c > 0.999);
            CHECK(live.v[Swell::kLiveLeft] == doctest::Approx(live.v[Swell::kLiveRight]));
        } else {
            CHECK(c < 0.95);
            CHECK(live.v[Swell::kLiveLeft] + live.v[Swell::kLiveRight] == doctest::Approx(1.f).epsilon(0.01));
        }
    }
}

TEST_CASE("Swell: publishes what its scene needs") {
    enableFlushToZero();
    Swell s;
    s.setParam(Swell::kDepth, 0.7f);
    s.setParam(Swell::kColour, 0.4f);
    Stereo io = silence(48000);
    addSine(io, 330.0, 0.5f);
    LiveState live;
    float lastPhase = -1.f;
    int moves = 0;
    for (size_t at = 0; at < io.frames(); at += kBlock) {
        s.process(&io.l[at], &io.r[at], kBlock, HostClock());
        s.publish(live);
        if (live.v[Swell::kLivePhase] != lastPhase) ++moves;
        lastPhase = live.v[Swell::kLivePhase];
        CHECK(live.v[Swell::kLivePhase] >= 0.f);
        CHECK(live.v[Swell::kLivePhase] < 1.f);
        CHECK(live.v[Swell::kLiveLeft] >= 0.f);
        CHECK(live.v[Swell::kLiveLeft] <= 1.f);
    }
    CHECK(moves > 700);
    CHECK(live.v[Swell::kLiveDepth] == doctest::Approx(0.7f));
    CHECK(live.v[Swell::kLiveColour] == doctest::Approx(0.4f));
    CHECK(live.v[Swell::kLiveKind] == 0.f);
    CHECK(live.v[Swell::kLiveRate] == doctest::Approx(s.rateHz() * 0.1f));
    CHECK(live.level > 0.3f);
    // The scope is the output, every fourth frame, newest last.
    const size_t last = io.frames() - 4;
    CHECK(live.scope[127] == doctest::Approx(0.5f * (io.l[last] + io.r[last])).epsilon(1e-5));
    CHECK(live.scope[126] == doctest::Approx(0.5f * (io.l[last - 4] + io.r[last - 4])).epsilon(1e-5));
}
