// SPDX-License-Identifier: GPL-3.0-or-later
// Timing of Shingle, Halyard, and Drift. Prints nanoseconds per 64-frame block and the share
// of real time; asserts only that each is faster than real time, since a busy build machine
// can slow any run. The targets on a desktop: one Halyard or Drift voice under 0.15% of real
// time, Shingle with every pad sounding under 1%.
#include <chrono>
#include <cstdio>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engines/inst/drift.h"
#include "engines/inst/halyard.h"
#include "engines/inst/sample_library.h"
#include "engines/inst/shingle.h"
#include "inst_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

constexpr double kBlockNs = 1e9 * (double)kBlock / (double)kSampleRate;  // 1.333 ms

// Best of five timings of `blocks` calls, in nanoseconds per call.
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

void report(const char* what, double ns, int voices, double targetShare) {
    const double share = 100.0 * ns / kBlockNs;
    std::printf("%-52s %8.0f ns/block  %6.3f%% of real time", what, ns, share);
    if (voices > 1) std::printf("  (%.0f ns per voice)", ns / voices);
    if (targetShare > 0.0) std::printf("  target %.2f%%: %s", targetShare, share / (voices > 1 ? voices : 1) <= targetShare ? "met" : "NOT met");
    std::printf("\n");
    CHECK(ns > 0.0);
    CHECK(ns < kBlockNs);
}

const int kChord[8] = {36, 43, 48, 52, 55, 60, 64, 67};

}  // namespace

TEST_CASE("benchmark: Shingle, Halyard, and Drift") {
    enableFlushToZero();
    float l[kBlock], r[kBlock];
    HostClock clock;
    float sink = 0.f;
    std::printf("\n-- instruments, %d-frame blocks (%.0f ns of audio each), best of 5 --\n", kBlock, kBlockNs);

    // Halyard: defaults (one string), then the costliest settings (two strings, body, drive).
    for (int worst = 0; worst < 2; ++worst) {
        for (int voices : {1, 8}) {
            Halyard h;
            if (worst) {
                h.setParam(Halyard::kStrings, 0.5f);
                h.setParam(Halyard::kDrive, 0.5f);
                h.setParam(Halyard::kBody, 1.f);
            }
            h.setParam(Halyard::kDecay, 1.f);  // keep ringing through the timing
            for (int v = 0; v < voices; ++v) h.noteOn(kChord[v], 0.9f);
            const double ns = nsPerBlock(
                [&] {
                    h.render(l, r, kBlock, clock);
                    sink += l[3];
                },
                10000);
            char what[96];
            std::snprintf(what, sizeof what, "Halyard, %d voice%s (%s)", voices, voices > 1 ? "s" : "", worst ? "two strings, drive" : "defaults");
            report(what, ns, voices, 0.15);
        }
    }

    // Drift: the tine looping (mono), and a stereo sample looping with a crossfade every
    // 30 ms (the costlier path), one and eight voices.
    {
        SampleData st;
        st.name = "bench-stereo";
        st.sampleRate = 44100;
        st.channels = 2;
        st.frames.resize(44100 * 2);
        Rng rng(9);
        for (float& x : st.frames) x = 0.3f * rng.bipolar();
        // The library may only change while no sampler exists; add it for this test.
        const int at = sampleLibrary().add(st);
        REQUIRE(at >= 0);
        for (int stereo = 0; stereo < 2; ++stereo) {
            for (int voices : {1, 8}) {
                Drift d;
                d.setParam(Drift::kSample, stepValue(stereo ? at : 0, 32));
                d.setParam(Drift::kLoop, 0.5f);
                if (stereo) d.setParam(Drift::kLength, 0.033f);
                for (int v = 0; v < voices; ++v) d.noteOn(kChord[v], 0.9f);
                const double ns = nsPerBlock(
                    [&] {
                        d.render(l, r, kBlock, clock);
                        sink += l[3];
                    },
                    10000);
                char what[96];
                std::snprintf(what, sizeof what, "Drift, %d voice%s (%s)", voices, voices > 1 ? "s" : "",
                              stereo ? "stereo, crossfading loop" : "mono tine, looping");
                report(what, ns, voices, 0.15);
            }
        }
        // Put the library back as it was (the bundled samples only).
        sampleLibrary().clear();
        sampleLibrary().loadFolder(bundledSamplesDir());
    }

    // Shingle: one kick, then every pad sounding (all sixteen hit again every 64 blocks, the
    // decay at 4x so nothing dies between, so retrigger tails are included too).
    {
        Shingle s;
        s.noteOn(36, 0.9f);
        const double ns = nsPerBlock(
            [&] {
                s.render(l, r, kBlock, clock);
                sink += l[3];
            },
            2000);
        report("Shingle, one kick", ns, 1, 0.0);
    }
    for (int kit = 0; kit < 4; ++kit) {
        Shingle s;
        s.setParam(Shingle::kKit, stepValue(kit, 4));
        s.setParam(Shingle::kDecay, 1.f);
        int k = 0;
        int most = 0;
        const double ns = nsPerBlock(
            [&] {
                if (k++ % 64 == 0)
                    for (int p = 0; p < 16; ++p) s.noteOn(36 + p, 0.9f);
                s.render(l, r, kBlock, clock);
                LiveState live;
                if (k % 64 == 63) {
                    s.publish(live);
                    if (live.voices > most) most = live.voices;
                }
                sink += l[3];
            },
            10000);
        const char* names[4] = {"clean", "boxy", "electro", "dusty"};
        char what[96];
        std::snprintf(what, sizeof what, "Shingle, all 16 pads sounding (%s kit)", names[kit]);
        report(what, ns, 1, 1.0);
        CHECK(most == 16);  // they really were all sounding at the end of each round
    }
    {
        Shingle s;  // nothing playing: what an idle drum track costs
        const double ns = nsPerBlock([&] { s.render(l, r, kBlock, clock); }, 20000);
        report("Shingle, idle", ns, 1, 0.0);
    }
    std::printf("\n");
    CHECK(sink == sink);
}
