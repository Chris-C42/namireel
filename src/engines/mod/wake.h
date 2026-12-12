// SPDX-License-Identifier: GPL-3.0-or-later
// nami.wake ("Wake"): the envelope follower. The harder the track pushes, the bigger its wake.
//
//  - Listens to the track's own peak level, once per block: before its effects (the instrument
//    and the tape) or after them (before the track's level and pan).
//  - Reads it on a decibel scale: the floor (-72 .. -12 dBFS) reads as 0 and full scale as 1,
//    after the gain (-12 .. +36 dB) has lifted or lowered it. A decibel scale lets quiet and
//    loud material both move the target.
//  - Attack (0.5 ms .. 0.5 s) and release (10 ms .. 5 s) smooth the reading; hold keeps a peak
//    for up to half a second before the release starts.
//  - Mode "gate" reads 1 whenever the level is above the floor and 0 below it, then smooths
//    that the same way: a signal that says "the track is playing".
//  - Polarity: unipolar 0..1 (the default: silence leaves the target where it is set), or
//    bipolar -1..1 (silence pulls it down, full level pushes it up).
//
// The level arrives one block late (the host measures the block it has just rendered), which
// at 1.3 ms is far inside any attack.
#pragma once

#include "engines/mod/mod_util.h"
#include "engines/module.h"

namespace nr {

class Wake final : public Modulator {
public:
    // Parameter indices: page 0, main row then R2 row.
    enum Param : int {
        kAttack = 0,    // blue: 0.5 .. 500 ms
        kRelease = 1,   // green: 10 .. 5000 ms
        kGain = 2,      // white: -12 .. +36 dB
        kFloor = 3,     // orange: -72 .. -12 dBFS
        kListen = 4,    // R2 blue: pre fx, post fx
        kHold = 5,      // R2 green: 0 .. 500 ms
        kPolarity = 6,  // R2 white: bipolar, unipolar (default)
        kMode = 7       // R2 orange: follow, gate
    };

    // What publish() puts in LiveState::v (besides v[0], the output, and v[15]):
    //  v[1]  the reading now, 0..1 (the level on the floor-to-full scale, before smoothing)
    //  v[2]  the envelope, 0..1 (before polarity)
    //  v[3]  1 while a peak is being held, else 0
    enum Live : int { kLiveOut = 0, kLiveReading = 1, kLiveEnvelope = 2, kLiveHolding = 3 };

    Wake();
    static const ModuleInfo& moduleInfo();

    const ModuleInfo& info() const override;
    void prepare(double sampleRate) override;
    void reset() override;
    void setParam(int index, float value) override;
    bool wantsLevel() const override { return true; }
    float tick(const ModInput& in) override;
    void publish(LiveState& out) const override;

private:
    void updateTimes();

    modsrc::Controls ctl_;
    float blockSeconds_ = (float)kBlock / (float)kSampleRate;
    float attackFor_ = -1.f, releaseFor_ = -1.f;   // the settings the coefficients are for
    float attackCoef_ = 1.f, releaseCoef_ = 1.f;
    float env_ = 0.f, reading_ = 0.f, out_ = 0.f;
    float holdLeft_ = 0.f;   // seconds
    modsrc::History history_;
};

}  // namespace nr
