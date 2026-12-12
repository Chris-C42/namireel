// SPDX-License-Identifier: GPL-3.0-or-later
// Constants and small helpers shared by every module. No dependencies.
#pragma once

#include <cmath>
#include <cstdint>

namespace nr {

constexpr int kSampleRate = 48000;
constexpr int kBlock = 64;             // engine block in frames; events land on block edges
constexpr int kTracks = 8;
constexpr int kPPQ = 960;              // ticks per quarter note
constexpr int kTapeMinutes = 12;
constexpr int64_t kTapeFrames = int64_t(kTapeMinutes) * 60 * kSampleRate;

constexpr int kPagesPerModule = 4;
constexpr int kParamsPerModule = 32;   // page * 8 + row * 4 + colour

constexpr double kMinBpm = 40.0;
constexpr double kMaxBpm = 240.0;
constexpr float kMinTapeRate = -2.0f;
constexpr float kMaxTapeRate = 2.0f;

// The four control colours, always in this order on a page.
enum class Hue : uint8_t { Blue = 0, Green = 1, White = 2, Orange = 3 };

// Where a parameter lives in a module's 32 values. Row 0 is the main row, row 1 the R2 row.
constexpr int paramIndex(int page, int row, Hue hue) { return page * 8 + row * 4 + int(hue); }
constexpr int paramIndex(int page, int row, int hue) { return page * 8 + row * 4 + hue; }

template <typename T>
constexpr T clamp(T v, T lo, T hi) { return v < lo ? lo : (v > hi ? hi : v); }

constexpr float lerp(float a, float b, float t) { return a + (b - a) * t; }

// Tempo maths. Clips are placed in ticks and follow the tempo; regions are placed in frames.
inline double framesPerTick(double bpm) { return (60.0 / bpm) * kSampleRate / kPPQ; }
inline int64_t ticksToFrames(int64_t ticks, double bpm) {
    return (int64_t)std::llround((double)ticks * framesPerTick(bpm));
}
inline int64_t framesToTicks(int64_t frames, double bpm) {
    return (int64_t)std::llround((double)frames / framesPerTick(bpm));
}
constexpr int64_t ticksPerBar(int sigNum, int sigDen) { return int64_t(sigNum) * kPPQ * 4 / sigDen; }

}  // namespace nr
