// SPDX-License-Identifier: GPL-3.0-or-later
// Pieces shared by the modulation sources in engines/mod: the tempo divisions, the parameter
// controls, the output history their scene draws, and a hash for randomness that repeats.
//
// Every source works once per kBlock-frame block (Modulator::tick), so nothing here runs per
// sample.
#pragma once

#include <cmath>
#include <cstdint>

#include "core/types.h"
#include "engines/module.h"

namespace nr {
namespace modsrc {

// Tempo divisions for the "sync" selector: free, then lengths in bars of 4/4 and in notes.
constexpr int kSyncSteps = 13;
inline constexpr const char* kSyncLabels[kSyncSteps] = {"free", "8 bars", "4 bars", "2 bars", "1 bar", "1/2", "1/4",
                                                       "1/4 t", "1/8", "1/8 t", "1/16", "1/16 t", "1/32"};
// Beats (quarter notes) per cycle or step for each division; 0 for free.
inline constexpr double kSyncBeats[kSyncSteps] = {0.0, 32.0, 16.0, 8.0, 4.0, 2.0, 1.0,
                                                 2.0 / 3.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125};

inline constexpr const char* kTriggerLabels[2] = {"free", "key"};
inline constexpr const char* kPolarityLabels[2] = {"bipolar", "unipolar"};

// The host's tempo, held to something sane.
inline double safeBpm(double bpm) { return bpm >= 20.0 ? (bpm <= 400.0 ? bpm : 400.0) : 20.0; }

// The parameters as the host last set them, limited to 0..1. Sources read them in tick().
struct Controls {
    float v[kParamsPerModule];
    void init(const ModuleInfo& info) {
        for (int i = 0; i < kParamsPerModule; ++i) {
            const ParamInfo* p = paramAt(info, i);
            v[i] = p ? p->def : 0.f;
        }
    }
    void set(int index, float value) {
        if (index < 0 || index >= kParamsPerModule) return;
        v[index] = value >= 0.f ? (value <= 1.f ? value : 1.f) : 0.f;   // also catches NaN
    }
    int step(int index, int steps) const { return stepOf(v[index], steps); }
};

// The share of the distance a one-pole follower closes in one block, for a time constant in
// seconds (0 or less: all of it).
inline float blockCoef(float seconds, float blockSeconds) {
    if (!(seconds > 0.f)) return 1.f;
    return 1.f - std::exp(-blockSeconds / seconds);
}

// The output over the last few seconds, for the scene: kColumns columns of kColumnBlocks
// blocks each (42.7 ms at 48 kHz, 2.7 s in all), the lowest and highest value in each.
struct History {
    static constexpr int kColumns = 64;
    static constexpr int kColumnBlocks = 32;
    float lo[kColumns], hi[kColumns];
    float curLo = 0.f, curHi = 0.f;
    int inColumn = 0;
    uint32_t pos = 0;   // columns finished

    void clear() {
        for (int i = 0; i < kColumns; ++i) lo[i] = hi[i] = 0.f;
        curLo = curHi = 0.f;
        inColumn = 0;
        pos = 0;
    }
    void push(float x) {
        if (inColumn == 0) {
            curLo = curHi = x;
        } else {
            curLo = x < curLo ? x : curLo;
            curHi = x > curHi ? x : curHi;
        }
        if (++inColumn == kColumnBlocks) {
            lo[pos % kColumns] = curLo;
            hi[pos % kColumns] = curHi;
            ++pos;
            inColumn = 0;
        }
    }
    // LiveState::scope as Modulator::publish describes it: 63 finished columns and the one
    // being filled (or the last finished one again while a new one has not started), oldest
    // first. v15 gets how far the newest column has filled, so the scene can scroll smoothly.
    void copyTo(float* scope, float& v15) const {
        for (int k = 0; k < kColumns - 1; ++k) {
            const uint32_t col = (pos + (uint32_t)k + 1u) % (uint32_t)kColumns;
            scope[k] = lo[col];
            scope[kColumns + k] = hi[col];
        }
        const uint32_t last = (pos + (uint32_t)kColumns - 1u) % (uint32_t)kColumns;
        scope[kColumns - 1] = inColumn > 0 ? curLo : lo[last];
        scope[2 * kColumns - 1] = inColumn > 0 ? curHi : hi[last];
        v15 = (float)inColumn / (float)kColumnBlocks;
    }
};

// A 32-bit integer hash with good mixing (lowbias32), for random values that are a pure
// function of a step number and a seed.
inline uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
inline uint32_t hashStep(int64_t step, uint32_t seed, uint32_t stream) {
    const uint64_t s = (uint64_t)step;
    return hash32((uint32_t)s ^ hash32((uint32_t)(s >> 32) ^ hash32(seed * 0x9e3779b1u + stream)));
}
// [0, 1) and [-1, 1).
inline float hashUnit(uint32_t h) { return (float)(h >> 8) * (1.f / 16777216.f); }
inline float hashBipolar(uint32_t h) { return 2.f * hashUnit(h) - 1.f; }

// Whole and fractional parts of x for |x| below 2^62.
inline int64_t floorI(double x) {
    const int64_t i = (int64_t)x;
    return (double)i > x ? i - 1 : i;
}

}  // namespace modsrc
}  // namespace nr
