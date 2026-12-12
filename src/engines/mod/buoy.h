// SPDX-License-Identifier: GPL-3.0-or-later
// nami.buoy ("Buoy"): the LFO. A buoy rides the swell up and down, always at the same pace.
//
//  - Rate is free, 0.02 .. 20 Hz, or locked to the tape's tempo by sync: 8 bars down to a
//    thirty-second note (bars of 4/4). While the tape plays, a synced Buoy in free trigger
//    takes its phase from the tape's beat, so it is at the same point of its cycle every time
//    the tape passes the same place: across loops, locates, and prints. Stopped, it runs on at
//    the tempo's rate.
//  - Shapes: sine, triangle, ramp up, ramp down, square. Sine and triangle start at zero and
//    rise; the ramps start at their low and high ends; the square starts high.
//  - Phase shifts the whole cycle, 0 .. 360 degrees (against the bar when synced).
//  - Trigger "key" restarts the cycle at every note the track starts (a chord is one restart).
//  - Fade brings the output in over up to 10 s after each restart, and after the tape starts.
//  - Polarity: bipolar swings -1..1 about the parameter's own value; unipolar 0..1 only
//    pushes one way (and fades towards the parameter's own value).
//  - Smooth rounds the shape's corners off within the cycle itself: the shape is averaged over
//    a window of up to half a cycle, then scaled back up so its peaks are where they were.
//    The swing keeps its full height at every smooth setting and every rate, free or synced
//    (a lag in time, as it was before wave 5, shrank fast cycles to almost nothing). At full
//    smooth a square or a ramp becomes a triangle and a triangle becomes nearly a sine; a sine
//    has no corners and stays as it is.
#pragma once

#include "engines/mod/mod_util.h"
#include "engines/module.h"

namespace nr {

class Buoy final : public Modulator {
public:
    // Parameter indices: page 0, main row then R2 row.
    enum Param : int {
        kRate = 0,      // blue: 0.02 .. 20 Hz (ignored while synced)
        kShape = 1,     // green: sine, triangle, ramp up, ramp down, square
        kPhase = 2,     // white: 0 .. 360 degrees
        kFade = 3,      // orange: fade-in, 0 .. 10 s
        kSync = 4,      // R2 blue: free, or a length (modsrc::kSyncLabels)
        kTrigger = 5,   // R2 green: free, key
        kPolarity = 6,  // R2 white: bipolar, unipolar
        kSmooth = 7     // R2 orange: 0 .. 100 %, a window of up to half a cycle
    };
    static constexpr float kSmoothWidth = 0.5f;   // the window at 100 %, in cycles
    enum Shape : int { kSine = 0, kTriangle = 1, kRampUp = 2, kRampDown = 3, kSquare = 4 };

    // What publish() puts in LiveState::v (besides v[0], the output, and v[15]):
    //  v[1]  the phase of the cycle now, 0..1, after the phase offset
    //  v[2]  the fade-in's gain now, 0..1
    //  v[3]  the rate now in Hz, divided by 20 (0..1)
    //  v[4]  the shape as a fraction: 0 sine .. 1 square
    enum Live : int { kLiveOut = 0, kLivePhase = 1, kLiveFade = 2, kLiveRate = 3, kLiveShape = 4 };

    Buoy();
    static const ModuleInfo& moduleInfo();

    const ModuleInfo& info() const override;
    void prepare(double sampleRate) override;
    void reset() override;
    void setParam(int index, float value) override;
    float tick(const ModInput& in) override;
    void publish(LiveState& out) const override;

    // The raw shape, -1..1, at a phase in [0, 1).
    static float shapeAt(int shape, float phase);
    // The shape with smooth (0..1) applied, -1..1; its peaks reach -1 and 1 whatever smooth is.
    // Smooth 0 is shapeAt() itself.
    static float smoothShapeAt(int shape, float phase, float smooth);
    // For tests: the rate in Hz the last tick ran at.
    double rateHz() const { return rateHz_; }

private:
    modsrc::Controls ctl_;
    float blockSeconds_ = (float)kBlock / (float)kSampleRate;
    double phase_ = 0.0;        // the cycle's own phase, 0..1, before the offset
    double rateHz_ = 1.0;
    double sinceTrigger_ = 1e9; // seconds since the last restart of the fade
    bool wasPlaying_ = false;
    float out_ = 0.f, lagged_ = 0.f, fade_ = 1.f, shownPhase_ = 0.f;
    modsrc::History history_;
};

}  // namespace nr
