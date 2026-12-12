// SPDX-License-Identifier: GPL-3.0-or-later
// nami.sluice ("Sluice"): a resonant multimode filter that can follow the input's loudness,
// with drive before it and a saturator after it.
//
// Signal path, per channel:
//   input -> drive (gain, then an asymmetric saturator) -> loudness makeup -> DC blocker
//         -> state-variable filter (low-pass, band-pass, high-pass, or notch)
//         -> saturator -> equal-power mix with the dry input
//
// Both saturators are x / sqrt(1 + x^2) (tanh-like, no branches); the drive's is pushed off
// centre so it makes even harmonics as well as odd.
//
//  - Cutoff is exponential, 40 Hz .. 18 kHz. On top of the knob go the envelope follower
//    (follow, bipolar: up to 5 octaves up or down at full loudness) and the wobble LFO (up to
//    2.5 octaves either way). The filter's coefficients move in per-sample ramps between
//    control ticks, so the cutoff sweeps without zipper noise however fast it moves.
//  - Resonance runs Q from 0.55 to 64, the edge of self-oscillation: the filter rings for
//    tenths of a second but never sustains on its own. Low-pass and high-pass are scaled down
//    as Q rises (by 1 / sqrt(1 + (Q - 0.7))) and band-pass up (by (1.4 Q)^0.4), so turning
//    resonance up changes the colour rather than the loudness (white noise stays within
//    about 3 dB); the peak still rises, to 18 dB over the pass band at the top.
//  - Drive goes from clean (at zero the stage is out of the circuit; just above, a gentle
//    saturator under a 6 dB pad, made up again) through warm (asymmetric, so even
//    harmonics) to wrecked (38 dB into the saturator). The makeup follows the input's level
//    (RMS over about 40 ms): for that level it predicts how loud the drive stage's output
//    is (an eight-point Gauss-Hermite average over noise-like material) and divides it out,
//    so turning drive up adds harmonics, not level, and the makeup never lags the control.
//    The saturator after the filter tightens as drive rises and holds resonant peaks down.
//  - The follower reads the louder channel's peak once per control period and smooths it
//    with an attack and release set by speed (release 20 ms .. 2 s, attack a twelfth of it).
//    Its level is taken on a 48 dB scale, so quiet and loud material both move the filter.
//  - Wobble: off at 0; rising rate and depth to about 1.5 Hz at 0.6; above that five
//    tempo-synced steps (1/2, 1/4, 1/8, 1/8 triplet, 1/16 notes) at full depth, locked to the
//    tape's beat while it plays.
//  - Kind changes cross-fade the filter outputs over about 20 ms.
//
// Bounds: the saturator after the filter holds each channel's wet signal within +-1/P, with P
// between 0.35 and 1.2 (at most 2.9), for any input and setting. Mix at zero passes the input
// bit for bit.
//
// Timing: control-rate work runs on a fixed 16-frame grid counted from reset(), so the output
// does not depend on how the host cuts the stream into process() calls (with the tape
// stopped, or with a host clock that advances consistently with the frames), and two fresh
// instances given the same input and calls produce identical output.
//
// Sleep: after 0.1 s of digital silence in and nothing left ringing above -140 dB, the
// effect passes the silence through at no cost until a sample that is not zero arrives.
#pragma once

#include <cstdint>

#include "dsp/filters.h"
#include "engines/fx/fx_util.h"
#include "engines/module.h"

namespace nr {

class Sluice final : public Effect {
public:
    // Parameter indices: page 0, main row then R2 row.
    enum Param : int {
        kCutoff = 0,     // blue: 40 Hz .. 18 kHz, exponential
        kResonance = 1,  // green: Q 0.55 .. 64
        kFollow = 2,     // white: bipolar; 0.5 is none, 1 opens 5 octaves at full level, 0 closes
        kDrive = 3,      // orange: clean .. warm .. wrecked
        kKind = 4,       // R2 blue: low-pass, band-pass, high-pass, notch
        kSpeed = 5,      // R2 green: follower release 20 ms .. 2 s (attack 1/12 of it)
        kWobble = 6,     // R2 white: LFO on the cutoff
        kMix = 7         // R2 orange: dry to wet, equal power
    };
    enum Kind : int { kLowPass = 0, kBandPass = 1, kHighPass = 2, kNotch = 3 };

    // What publish() puts in LiveState:
    //  v[0]  effective cutoff now, after follower and wobble, on the cutoff knob's scale:
    //        log(fc / 40 Hz) / log(18 kHz / 40 Hz), 0..1 (it can sit at 0 or 1 when pushed
    //        past the ends)
    //  v[1]  resonance, the knob as smoothed, 0..1
    //  v[2]  envelope follower level, 0..1 (0 = -48 dBFS or quieter, 1 = 0 dBFS)
    //  v[3]  drive, the knob as smoothed, 0..1
    //  v[4]  kind as a fraction: 0 low-pass, 1/3 band-pass, 2/3 high-pass, 1 notch (glides
    //        during a change)
    //  v[5]  wobble LFO phase, 0..1 (still when wobble is off)
    //  v[6]  follow, the knob as smoothed, 0..1 (0.5 = no following)
    //  v[7]  the wobble's LFO value now, -1..1 (0 when wobble is off; not scaled by its depth)
    //  scope[128]  the filter's magnitude response now (the filter alone, without drive), at
    //        128 frequencies spaced evenly in log frequency from 20 Hz (scope[0]) to 20 kHz
    //        (scope[127]), each on a dB scale: 0 = -36 dB or less, 0.75 = 0 dB, 1 = +12 dB or
    //        more. Draw it as a line, left to right.
    //  level output peak of the last process() call, 0..1. voices and lastNote are 0.
    enum Live : int {
        kLiveCutoff = 0,
        kLiveResonance = 1,
        kLiveEnvelope = 2,
        kLiveDrive = 3,
        kLiveKind = 4,
        kLiveWobblePhase = 5,
        kLiveFollow = 6,
        kLiveWobble = 7
    };

    Sluice();
    static const ModuleInfo& moduleInfo();

    const ModuleInfo& info() const override;
    void prepare(double sampleRate) override;
    void reset() override;
    void setParam(int index, float value) override;
    void process(float* left, float* right, int frames, const HostClock& clock) override;
    void publish(LiveState& out) const override;

    // For tests: the cutoff in Hz the filter is set to now, and the Q.
    float cutoffHz() const { return cutoffHz_; }
    float q() const { return q_; }

private:
    void controlTick(const HostClock& clock, int offset, bool snap);
    void run(float* left, float* right, int n, int first, float& peak);
    template <bool kFull>
    void chunk(float* left, float* right, int n, int first, float& peak);

    fx::Controls ctl_;
    float sampleRate_ = (float)kSampleRate;
    int untilTick_ = 0;
    int quietRun_ = 0, quietNeed_ = 0;
    bool sleeping_ = true, through_ = false, clean_ = true;

    float paramCoef_ = 1.f;
    float lastDrive_ = -1.f, lastSpeed_ = -1.f, lastMix_ = -1.f;
    float gain_ = 1.f, bias_ = 0.f, biasOut_ = 0.f, post_ = 0.35f, postInv_ = 1.f / 0.35f;
    float makeup_ = 1.f, smallMakeup_ = 1.f, makeupLevel_ = -1.f;
    float lastRes_ = -1.f, lastOct_ = -1e9f, cPass_ = 1.f, cBand_ = 1.f, kq_ = 1.f;
    float attack_ = 1.f, release_ = 1.f;
    float mixDry_ = 1.f, mixWet_ = 0.f;

    // Loudness, measured over each period and smoothed per tick.
    float inSum_ = 0.f, outSum_ = 0.f, inPow_ = 0.f, outPow_ = 0.f, powCoef_ = 0.f;
    float blockPeak_ = 0.f, follower_ = 0.f, env01_ = 0.f;

    // Modes, smoothed one-hot of the kind.
    float modeW_[4] = {1.f, 0.f, 0.f, 0.f};

    float lfoPhase_ = 0.f, lfoValue_ = 0.f, lfoDepth_ = 0.f;
    float cutoffHz_ = 1000.f, q_ = 0.7f;

    DcBlocker dc_[2];
    fx::RampSvf svf_;
    fx::RampSvf::State st_[2];
    fx::Ramp mixA_, mixB_, mixC_;  // output = A lp + B bp + C hp
    fx::Ramp gainR_, makeupR_, dry_, wet_;

    float tanTable_[128];  // tan(pi f / fs) at the scope's frequencies
    float peak_ = 0.f;
};

}  // namespace nr
