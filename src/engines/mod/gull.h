// SPDX-License-Identifier: GPL-3.0-or-later
// nami.gull ("Gull"): the random source. A gull hangs in the wind, then drops somewhere new.
//
//  - Steps at a free rate, 0.05 .. 30 a second, or at a tempo length (sync). Each step either
//    takes a new random value or, by chance, keeps the one before.
//  - Glide: 0 jumps to each new value at the step; more glides there over that share of the
//    step (an S-curve), up to the whole step. A block gives where the glide will be at its end,
//    so even a glide over the whole step arrives: glide never shrinks the swing.
//  - The values come from a hash of the step's number and the seed, not from a running
//    generator: while the tape plays, a synced Gull's step number is the tape's position in
//    steps, so the tape plays the same values every time it passes the same place. Loop makes
//    the pattern repeat every 2 .. 32 steps (synced or not).
//  - Trigger "key" takes a step at every note the track starts instead of on a clock (the rate
//    then only sets how long a glide lasts).
//  - Polarity: bipolar -1..1, or unipolar 0..1.
#pragma once

#include <cstdint>

#include "engines/mod/mod_util.h"
#include "engines/module.h"

namespace nr {

class Gull final : public Modulator {
public:
    // Parameter indices: page 0, main row then R2 row.
    enum Param : int {
        kRate = 0,      // blue: steps per second, 0.05 .. 30 (ignored while synced)
        kGlide = 1,     // green: 0 .. 100 % of a step
        kChance = 2,    // white: the chance a step takes a new value
        kLoop = 3,      // orange: off, or a pattern of 2 .. 32 steps
        kSync = 4,      // R2 blue: free, or a length (modsrc::kSyncLabels)
        kTrigger = 5,   // R2 green: free, key
        kPolarity = 6,  // R2 white: bipolar, unipolar
        kSeed = 7       // R2 orange: which pattern, 1 .. 64
    };
    static constexpr int kSeeds = 64;
    static constexpr int kLoopChoices = 9;

    // What publish() puts in LiveState::v (besides v[0], the output, and v[15]):
    //  v[1]  how far through the step it is, 0..1
    //  v[2]  the step's value, in the output's range (where a glide is heading)
    //  v[3]  steps per second now, divided by 30 (0..1)
    enum Live : int { kLiveOut = 0, kLiveStep = 1, kLiveTarget = 2, kLiveRate = 3 };

    Gull();
    static const ModuleInfo& moduleInfo();

    const ModuleInfo& info() const override;
    void prepare(double sampleRate) override;
    void reset() override;
    void setParam(int index, float value) override;
    float tick(const ModInput& in) override;
    void publish(LiveState& out) const override;

    // The value step `n` has with the present settings, -1..1: a pure function of the step's
    // number, the seed, the chance, and the loop.
    float valueAt(int64_t n) const;
    // Steps of the pattern loop, 0 for none.
    int loopLength() const;
    // For tests.
    int64_t step() const { return n_; }

private:
    modsrc::Controls ctl_;
    float blockSeconds_ = (float)kBlock / (float)kSampleRate;
    int64_t n_ = 0;          // the step now
    double frac_ = 0.0;      // how far through it, 0..1
    double rateHz_ = 4.0;
    bool started_ = false;
    float from_ = 0.f, to_ = 0.f, cur_ = 0.f;   // bipolar: where a glide began, where it goes, now
    float out_ = 0.f;
    // The pattern's settings when to_ was worked out, so a change is noticed.
    float chanceFor_ = -1.f;
    int seedFor_ = -1, loopFor_ = -1;
    modsrc::History history_;
};

}  // namespace nr
