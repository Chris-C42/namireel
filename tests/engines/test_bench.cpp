// SPDX-License-Identifier: GPL-3.0-or-later
// Timing of the built-in modules. Prints; asserts only that the numbers are sane, since a
// busy build machine can make any run slow.
#include <chrono>
#include <cstdio>
#include <memory>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engine_test_util.h"
#include "engines/cove.h"
#include "engines/poly_synth.h"
#include "engines/registry.h"
#include "engines/tide.h"

using namespace nr;
using namespace nrtest;

namespace {

constexpr double kBlockNs = 1e9 * (double)kBlock / (double)kSampleRate;  // 1.333 ms

// Best of five timings of `blocks` calls, in nanoseconds per call. The best run is the one
// least disturbed by whatever else the machine was doing.
template <typename F>
double nsPerBlock(F&& block, int blocks) {
    for (int i = 0; i < blocks / 4; ++i) block();  // warm up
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

double tideNs(int voices, float shape, float* checksum) {
    Tide tide;
    tide.prepare(kSampleRate);
    tide.setParam(Tide::kShape, shape);
    const int notes[8] = {36, 43, 48, 52, 55, 60, 64, 67};
    for (int v = 0; v < voices; ++v) tide.noteOn(notes[v], 0.9f);
    float l[kBlock], r[kBlock];
    HostClock clock;
    float sum = 0.f;
    const double ns = nsPerBlock(
        [&] {
            tide.render(l, r, kBlock, clock);
            sum += l[7] + r[53];
        },
        20000);
    LiveState live;
    tide.publish(live);
    REQUIRE(live.voices == voices);  // every voice was still sounding at the end
    *checksum = sum;
    return ns;
}

}  // namespace

TEST_CASE("benchmark: nanoseconds per 64-frame block") {
    enableFlushToZero();
    float sink = 0.f;

    std::printf("\n-- benchmark, %d-frame blocks (%.0f ns of audio each), best of 5 --\n", kBlock, kBlockNs);
    struct Row {
        const char* what;
        int voices;
        float shape;
    };
    const Row rows[] = {{"Tide, 1 voice (default shape, saw to square)", 1, 0.38f},
                        {"Tide, 8 voices (default shape)", 8, 0.38f},
                        {"Tide, 1 voice (triangle to saw)", 1, 0.2f},
                        {"Tide, 8 voices (triangle to saw)", 8, 0.2f}};
    double oneVoice = 0.0;
    for (const Row& row : rows) {
        const double ns = tideNs(row.voices, row.shape, &sink);
        if (row.voices == 1 && oneVoice == 0.0) oneVoice = ns;
        std::printf("%-46s %8.0f ns/block  %6.3f%% of real time  (%.0f ns per voice)\n", row.what, ns, 100.0 * ns / kBlockNs,
                    ns / row.voices);
        CHECK(ns > 0.0);
        CHECK(ns < kBlockNs);  // faster than real time, at the very least
    }

    {
        Tide tide;  // nothing playing: what an idle track costs
        float l[kBlock], r[kBlock];
        HostClock clock;
        const double ns = nsPerBlock([&] { tide.render(l, r, kBlock, clock); }, 20000);
        std::printf("%-46s %8.0f ns/block  %6.3f%% of real time\n", "Tide, idle", ns, 100.0 * ns / kBlockNs);
    }

    {
        Cove cove;
        cove.prepare(kSampleRate);
        cove.setParam(Cove::kAge, 0.7f);
        cove.setParam(Cove::kFeedback, 0.7f);
        // A second of noise bursts to loop through as input.
        std::vector<float> in(48000);
        Rng rng(3);
        for (size_t i = 0; i < in.size(); ++i) in[i] = (i / 6000) % 2 ? 0.f : 0.6f * rng.bipolar();
        float l[kBlock], r[kBlock];
        HostClock clock;
        size_t at = 0;
        const double ns = nsPerBlock(
            [&] {
                for (int i = 0; i < kBlock; ++i) l[i] = r[i] = in[(at + (size_t)i) % in.size()];
                at += kBlock;
                cove.process(l, r, kBlock, clock);
                sink += l[5];
            },
            20000);
        std::printf("%-46s %8.0f ns/block  %6.3f%% of real time\n", "Cove", ns, 100.0 * ns / kBlockNs);
        CHECK(ns > 0.0);
        CHECK(ns < kBlockNs);
    }
    std::printf("(the aim is a Tide voice under 0.15%% of real time on a desktop: %s)\n\n",
                oneVoice < 0.0015 * kBlockNs ? "met" : "NOT met on this run");
    CHECK(sink == sink);
}
