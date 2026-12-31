// SPDX-License-Identifier: GPL-3.0-or-later
// nami.tiller ("Tiller"): stick motion. It steers as the hand did: a gesture recorded from the
// left stick, replayed in time with the tape, round and round.
//
//  - The gesture is data (TillerData), not parameters: both of the stick's axes at even steps
//    over one loop (model/motion.h keeps it with the sound; the SOUND room records it).
//  - Length is how long the loop is, a beat to 8 bars. The loop is counted from the tape's start,
//    so with the tape playing its place depends on the tape's alone: a loop as long as a clip
//    lines up with it on every pass. Changing the length afterwards plays the same gesture
//    slower or faster.
//  - Smooth rounds the gesture off: each moment is the average of a stretch around it, up to
//    half the loop. It looks as far ahead as back, so it does not make the gesture late, and it
//    goes round the loop's seam. Start turns the loop, to begin somewhere else in it. Steps holds
//    the gesture at so many even steps a loop.
//  - Axis picks what is given: up and down, left and right, or the reach (how far from the
//    middle, whichever way). Both axes are always recorded, so it can be changed afterwards.
//  - Trigger: free (with the tape, or at its tempo while it stands still), "key" (each note
//    starts the loop from its beginning), or "once" (the same, and it stays at the end).
//  - Way: forward, backward, or there and back.
//  - Polarity: bipolar gives the axis as it is, -1..1. Unipolar gives how far it is from the
//    middle, 0..1: either way moves the target the same way, and a stick at rest leaves it be.
//
// Nothing is remembered from block to block but the place in the loop while the tape does not
// give it, so a tape gives the same values from wherever it is started. With no gesture the
// output is 0.
#pragma once

#include <vector>

#include "engines/mod/mod_util.h"
#include "engines/module.h"

namespace nr {

// A recorded gesture ready to read: three curves over the loop (engine side of MotionState).
struct TillerData : public ModuleData {
    TillerData();
    enum Curve : int { kUpDown = 0, kLeftRight = 1, kReach = 2, kCurves = 3 };

    // Takes `points` values per axis (-1..1). Off the audio thread.
    void set(const float* x, const float* y, int points);
    // The hand's own place, while the gesture is being recorded.
    void setLive(float x, float y);

    int count() const { return count_; }
    bool live() const { return live_; }
    float hand(int curve) const { return hand_[curve]; }
    // The curve at `phase` (0..1 of the loop), averaged over `width` (0..1 of the loop).
    float at(int curve, double phase, double width) const;

private:
    double areaTo(int curve, double t) const;   // the curve's area from 0 to t points, 0 <= t <= count
    int count_ = 0;
    std::vector<float> v_[kCurves];      // count + 1 values, the first again at the end
    std::vector<double> area_[kCurves];  // count + 1: the area up to each point
    bool live_ = false;
    float hand_[kCurves] = {};
};

class Tiller final : public Modulator {
public:
    // Parameter indices: page 0, main row then R2 row.
    enum Param : int {
        kLength = 0,    // blue: the loop, 1/4 .. 8 bars
        kSmooth = 1,    // green: 0 .. 100 % (half the loop)
        kStart = 2,     // white: where in the loop it begins, 0 .. 100 %
        kSteps = 3,     // orange: off, or held at 2 .. 32 steps a loop
        kAxis = 4,      // R2 blue: up & down, left & right, reach
        kTrigger = 5,   // R2 green: free, key, once
        kPolarity = 6,  // R2 white: bipolar, unipolar
        kWay = 7        // R2 orange: forward, backward, there & back
    };
    static constexpr int kLengths = 6, kStepChoices = 9, kAxes = 3, kTriggers = 3, kWays = 3;
    // The loop's length in beats for a value of the length control.
    static double beatsOf(float lengthValue);

    // What publish() puts in LiveState::v (besides v[0], the output, and v[15]):
    //  v[1]  the place in the recorded gesture now, 0..1
    //  v[2]  1 when there is a gesture
    //  v[3]  1 while the hand is recording one
    // scope[] is not the usual history: it is the whole gesture as the present settings give it,
    // scope[i] the value (i + 0.5) / 128 of the way through, in the output's range. A few points
    // are worked out each block, so a change shows within a tenth of a second.
    enum Live : int { kLiveOut = 0, kLivePlace = 1, kLiveLoaded = 2, kLiveHand = 3 };

    Tiller();
    static const ModuleInfo& moduleInfo();

    const ModuleInfo& info() const override;
    void prepare(double sampleRate) override;
    void reset() override;
    void setParam(int index, float value) override;
    void setData(const ModuleData* data) override;
    float tick(const ModInput& in) override;
    void publish(LiveState& out) const override;

private:
    double placeOf(double loop) const;    // the place in the gesture, for a place in the loop
    double held(double place) const;      // ... on the steps, when there are any
    float valueAt(double place) const;

    modsrc::Controls ctl_;
    const TillerData* data_ = nullptr;
    float blockSeconds_ = (float)kBlock / (float)kSampleRate;
    double beats_ = 0.0;     // since the loop's beginning, while the tape does not say
    double place_ = 0.0;
    float hand_ = 0.f;       // the hand, smoothed between screen frames
    bool wasLive_ = false;
    float out_ = 0.f;
    float curve_[128] = {};  // scope[]: see Live
    int refresh_ = 0;
};

}  // namespace nr
