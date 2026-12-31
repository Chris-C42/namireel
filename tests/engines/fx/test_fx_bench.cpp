// SPDX-License-Identifier: GPL-3.0-or-later
// Timing of the effects in engines/fx, at their defaults and at their most expensive
// settings. Prints; asserts only that the numbers are sane, since a busy build machine can
// make any run slow. Targets on a desktop: the reverb under 0.35% of real time, the others
// under 0.15%.
#include <chrono>
#include <cstdio>
#include <memory>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engines/registry.h"
#include "fx_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

constexpr double kBlockNs = 1e9 * (double)kBlock / (double)kSampleRate;  // 1.333 ms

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

struct Setting {
    int index;
    float value;
};

// Times one effect fed with continuous stereo noise (so it never sleeps), after `settings`
// are applied on top of the defaults, and `late` after a second of running.
double timeEffect(const char* id, const std::vector<Setting>& settings, const std::vector<Setting>& late, float* sink) {
    ModuleRegistry reg;
    registerBuiltinModules(reg);
    std::unique_ptr<Effect> fx(reg.makeEffect(id));
    REQUIRE(fx);
    fx->prepare(kSampleRate);
    float defs[kParamsPerModule];
    defaultParams(fx->info(), defs);
    for (int i = 0; i < kParamsPerModule; ++i) fx->setParam(i, defs[i]);
    for (const Setting& s : settings) fx->setParam(s.index, s.value);
    std::vector<float> in(48000 + kBlock);
    Rng rng(11);
    for (float& v : in) v = 0.4f * rng.bipolar();
    float l[kBlock], r[kBlock];
    HostClock clock;
    size_t at = 0;
    float sum = 0.f;
    for (int b = 0; b < 750; ++b) {
        for (int i = 0; i < kBlock; ++i) l[i] = r[i] = in[(at + (size_t)i) % 48000];
        at += kBlock;
        fx->process(l, r, kBlock, clock);
    }
    for (const Setting& s : late) fx->setParam(s.index, s.value);
    const double ns = nsPerBlock(
        [&] {
            for (int i = 0; i < kBlock; ++i) {
                l[i] = in[(at + (size_t)i) % 48000];
                r[i] = in[(at + (size_t)i + 7919) % 48000];
            }
            at += kBlock;
            fx->process(l, r, kBlock, clock);
            sum += l[3] + r[41];
        },
        20000);
    *sink += sum;
    return ns;
}

struct Row {
    const char* label;
    const char* id;
    std::vector<Setting> settings;
    std::vector<Setting> late;
    double target;  // fraction of real time
};

}  // namespace

TEST_CASE("benchmark: the fx effects, nanoseconds per 64-frame block") {
    enableFlushToZero();
    float sink = 0.f;
    const Row rows[] = {
        {"Grotto, defaults (hall)", "nami.grotto", {}, {}, 0.0035},
        {"Grotto, room, big, full motion", "nami.grotto", {{4, 0.f}, {0, 1.f}, {6, 1.f}}, {}, 0.0035},
        {"Grotto, plate, full motion, max decay", "nami.grotto", {{4, 1.f / 3.f}, {6, 1.f}, {1, 1.f}}, {}, 0.0035},
        {"Grotto, hall, full motion, held", "nami.grotto", {{4, 2.f / 3.f}, {6, 1.f}}, {{7, 1.f}}, 0.0035},
        {"Grotto, spring, full motion", "nami.grotto", {{4, 1.f}, {6, 1.f}}, {}, 0.0035},
        {"Grotto, hall changing to spring (both run)", "nami.grotto", {{4, 2.f / 3.f}, {1, 1.f}}, {{4, 1.f}}, 0.0035},
        {"Sluice, defaults (low-pass, light drive)", "nami.sluice", {}, {}, 0.0015},
        {"Sluice, wrecked, notch, wobble, half mix", "nami.sluice", {{3, 1.f}, {4, 1.f}, {6, 0.5f}, {7, 0.5f}, {1, 1.f}}, {}, 0.0015},
        {"Swell, defaults (chorus)", "nami.swell", {}, {}, 0.0015},
        {"Swell, ensemble, full depth and colour", "nami.swell", {{4, 1.f / 3.f}, {1, 1.f}, {2, 1.f}}, {}, 0.0015},
        {"Swell, phaser, 12 stages, full colour", "nami.swell", {{4, 2.f / 3.f}, {7, 1.f}, {2, 1.f}, {1, 1.f}}, {}, 0.0015},
        {"Swell, flanger, shortest, full colour", "nami.swell", {{4, 1.f}, {7, 0.f}, {2, 1.f}, {1, 1.f}}, {}, 0.0015},
        {"Swell, ensemble changing to phaser", "nami.swell", {{4, 1.f / 3.f}, {1, 1.f}}, {{4, 2.f / 3.f}}, 0.0015},
        {"Barnacle, defaults (vinyl)", "nami.barnacle", {}, {}, 0.0015},
        {"Barnacle, radio, all on (filter, gate, jitter)", "nami.barnacle", {{4, 1.f}, {2, 1.f}, {5, 1.f}, {6, 0.5f}, {7, 0.5f}, {0, 0.2f}}, {}, 0.0015},
        {"Barnacle, crush changing to radio", "nami.barnacle", {{4, 0.f}, {2, 1.f}, {6, 0.5f}}, {{4, 1.f}}, 0.0015},
        {"Breaker, defaults (warm, half cabinet)", "nami.breaker", {}, {}, 0.0015},
        {"Breaker, fold, full drive, cabinet, half mix", "nami.breaker", {{4, 1.f}, {0, 1.f}, {2, 1.f}, {3, 0.5f}}, {}, 0.0015},
        {"Breaker, crunch changing to fuzz (both run)", "nami.breaker", {{4, 1.f / 3.f}, {2, 1.f}}, {{4, 2.f / 3.f}}, 0.0015},
        {"Spindrift, defaults (octave up, voices and tail)", "nami.spindrift", {}, {}, 0.0035},
        {"Spindrift, two octaves up, full rise and detune", "nami.spindrift", {{0, 1.f}, {6, 1.f}, {1, 1.f}}, {}, 0.0035},
        {"Spindrift, a fifth up, voices only", "nami.spindrift", {{0, 8.f / 11.f}, {2, 0.f}}, {}, 0.0035},
        {"Eddy, defaults (three plain grains)", "nami.eddy", {}, {}, 0.0035},
        {"Eddy, thickest, any pitch, half reversed", "nami.eddy", {{6, 1.f}, {2, 1.f}, {8, 1.f}, {9, 1.f}, {10, 0.5f}, {13, 1.f}}, {}, 0.0035},
        {"Eddy, thickest, shortest grains, any pitch", "nami.eddy", {{6, 1.f}, {2, 0.f}, {8, 1.f}, {9, 1.f}, {10, 0.5f}, {13, 1.f}}, {}, 0.0035},
        {"Eddy, the same, frozen", "nami.eddy", {{6, 1.f}, {2, 0.f}, {8, 1.f}, {9, 1.f}, {10, 0.5f}, {13, 1.f}}, {{7, 1.f}}, 0.0035},
    };
    std::printf("\n-- fx benchmark, %d-frame blocks (%.0f ns of audio each), best of 5 --\n", kBlock, kBlockNs);
    for (const Row& row : rows) {
        const double ns = timeEffect(row.id, row.settings, row.late, &sink);
        const double share = ns / kBlockNs;
        std::printf("%-44s %8.0f ns/block  %6.3f%% of real time  (target %.2f%%: %s)\n", row.label, ns, 100.0 * share,
                    100.0 * row.target, share < row.target ? "met" : "NOT met on this run");
        CHECK(ns > 0.0);
        CHECK(ns < kBlockNs);
    }
    std::printf("\n");
    CHECK(sink == sink);
}
