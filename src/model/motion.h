// SPDX-License-Identifier: GPL-3.0-or-later
// A stick gesture kept with a sound (ModuleState::motion): what the modulation source Tiller
// (engines/mod/tiller.h) replays. Both of the stick's axes, sampled at even steps over one loop,
// the first point at the loop's start; the loop's length in beats is the source's own `length`
// parameter, so the points say nothing about time.
//
// Immutable once shared, as a kit is (model/kit.h): an edit makes another and puts the new
// pointer in the sound, and undo of a sound step brings the old one back.
//
// In a tape and in a patch it is one optional field of the module's slot (model/motion_json.h):
//   "motion": {"x": [0, 12, 250, ...], "y": [...]}
// whole thousandths, -1000 .. 1000, one per point. A build from before it ignores the field.
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

namespace nr {

constexpr int kMotionMinPoints = 2, kMotionMaxPoints = 512;
constexpr int kMotionFull = 1000;        // a stick pushed all the way

struct MotionState {
    std::vector<int16_t> x, y;           // right and up are positive; the same number of each
    // While a gesture is being recorded the source gives the hand's own place instead of the
    // points. Never written to a file.
    bool live = false;
    float handX = 0.f, handY = 0.f;

    int points() const { return (int)(x.size() < y.size() ? x.size() : y.size()); }
    bool still() const { return points() < kMotionMinPoints; }   // nothing recorded
};

using MotionPtr = std::shared_ptr<const MotionState>;

bool equal(const MotionState& a, const MotionState& b);
// Two pointers hold the same gesture (both null counts as the same).
bool sameMotion(const MotionPtr& a, const MotionPtr& b);

}  // namespace nr
