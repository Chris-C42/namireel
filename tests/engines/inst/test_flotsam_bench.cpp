// SPDX-License-Identifier: GPL-3.0-or-later
// Timing of Flotsam (wave 6), as test_inst_bench.cpp times the other instruments: one pad, all
// sixteen sounding, with lo-fi, with choke, and idle. Prints the share of real time; asserts only
// that each is faster than real time.
#include <chrono>
#include <cstdio>
#include <memory>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engines/inst/flotsam.h"
#include "inst_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

constexpr double kBlockNs = 1e9 * (double)kBlock / (double)kSampleRate;

template <typename F>
double nsPerBlock(F&& block, int blocks) {
    for (int i = 0; i < blocks / 4; ++i) block();
    double best = 1e30;
    for (int run = 0; run < 5; ++run) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < blocks; ++i) block();
        const auto t1 = std::chrono::steady_clock::now();
        const double ns = (double)std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count() / (double)blocks;
        if (ns < best) best = ns;
    }
    return best;
}

void report(const char* what, double ns, int voices) {
    const double share = 100.0 * ns / kBlockNs;
    std::printf("%-52s %8.0f ns/block  %6.3f%% of real time", what, ns, share);
    if (voices > 1) std::printf("  (%.3f%% per voice)", share / voices);
    std::printf("\n");
    CHECK(ns > 0.0);
    CHECK(ns < kBlockNs);
}

}  // namespace

TEST_CASE("benchmark: Flotsam") {
    enableFlushToZero();
    float l[kBlock], r[kBlock];
    HostClock clock;
    float sink = 0.f;
    // A two-second stereo sample at 44.1 kHz (the costlier read), on every pad, slices of it.
    std::shared_ptr<SampleData> st = std::make_shared<SampleData>();
    st->name = "bench";
    st->sampleRate = 44100;
    st->channels = 2;
    st->frames.resize(44100 * 2 * 2);
    Rng rng(5);
    for (float& x : st->frames) x = 0.3f * rng.bipolar();
    std::printf("\n-- Flotsam, %d-frame blocks, best of 5 --\n", kBlock);
    for (int mode = 0; mode < 4; ++mode) {
        FlotsamData data;
        float v[9];
        for (int k = 0; k < 9; ++k) v[k] = Flotsam::padDefaults()[k];
        if (mode == 2) {
            v[7] = 0.5f;          // lo-fi rate
            v[8] = 4.f / 8.f;     // 6 bits
        }
        for (int p = 0; p < 16; ++p) {
            data.keep[p] = st;
            v[0] = float(p) / 16.f;
            v[1] = 1.f;            // long stretches: everything keeps sounding
            data.pads[p] = Flotsam::padFrom(st.get(), v);
        }
        Flotsam f;
        setDefaults(f);
        f.setData(&data);
        if (mode == 3) f.setParam(Flotsam::kChoke, 1.f);
        const int voices = mode == 0 ? 1 : 16;
        int k = 0;
        const double ns = nsPerBlock(
            [&] {
                if (k++ % 256 == 0)
                    for (int p = 0; p < voices; ++p) f.noteOn(36 + p, 0.9f);
                f.render(l, r, kBlock, clock);
                sink += l[3];
            },
            10000);
        const char* names[4] = {"Flotsam, one pad (stereo, 44.1 kHz)", "Flotsam, all 16 pads sounding",
                                "Flotsam, all 16 pads, lo-fi rate and bits", "Flotsam, 16 hits with choke (one sounding)"};
        report(names[mode], ns, mode == 3 ? 1 : voices);
    }
    {
        Flotsam f;
        setDefaults(f);
        const double ns = nsPerBlock([&] { f.render(l, r, kBlock, clock); }, 20000);
        report("Flotsam, idle", ns, 1);
    }
    CHECK(sink == sink);
}
