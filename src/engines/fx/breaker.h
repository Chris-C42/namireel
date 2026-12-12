// SPDX-License-Identifier: GPL-3.0-or-later
// nami.breaker ("Breaker"): drive and distortion, from a warm overdrive to a hard fuzz, with a
// speaker cabinet's colour to blend in.
//
// Signal path, per channel:
//   input -> split at `tight`: the lows below it stay clean, the rest is driven
//         -> gain -> 2x oversampling -> the shaper (warm, crunch, fuzz, or fold) -> back to 48 kHz
//         -> DC blocker -> makeup -> + the clean lows -> tone (a tilt) -> cabinet (blended)
//         -> equal-power mix with the dry input
//
//  - Kinds, each with its own range of gain across the drive control:
//      warm    x / sqrt(1 + x^2), a soft, tube-like curve; -6 .. +30 dB
//      crunch  x / (1 + x^4)^(1/4), a harder knee, like an amp pushed; 0 .. +40 dB
//      fuzz    the same curve hit much harder, so the wave turns square; +12 .. +50 dB. Its
//              bias is taken at the input, so with bias up quiet notes starve and sputter
//      fold    sin(pi x / 2): past full scale the wave folds back on itself instead of
//              flattening, and folds again as drive rises; -2 .. +22 dB
//    Kind changes cross-fade over 30 ms.
//  - Bias pushes the curve off centre, so it makes even harmonics as well as odd (and, on
//    fuzz, gates the tail of a note).
//  - Tight splits the input with a complementary pair (a two-pole low-pass and the input
//    minus it), 20 Hz .. 1 kHz: below it the lows go round the drive untouched, so a bass or
//    a kick keeps its weight and only its upper part is driven. At the bottom nearly
//    everything is driven.
//  - Level: the makeup brings the driven band back to the level it went in at, so turning
//    drive up changes the tone, not the loudness. The level going in is measured per control
//    period with an instant rise, held for 30 ms, and an 80 ms fall; for that level the
//    makeup predicts how loud the shaper's output is (an eight-point Gauss-Hermite average
//    over noise-like material at that level, with the gain and kind in use now) and divides
//    it out, so it follows the drive control at once and a hit after silence is not ducked.
//    Within a phrase a driven sound is compressed and its tails sustain, as a real drive
//    does.
//  - Aliasing: the shaper runs at 96 kHz between two polyphase half-band filters (six
//    first-order allpasses in two branches, elliptic, about 80 dB of rejection from 28 kHz).
//    They add about 1.4 samples of delay at low frequencies to the driven band and none to
//    the dry path.
//  - Tone: a tilt about 1.2 kHz, from dark (highs down 12 dB, lows up 2) to bright (highs up
//    8 dB, lows down 3).
//  - Cabinet: a speaker in a box, as four filters: a resonant high-pass (the box's thump),
//    a presence peak, and a 24 dB/octave roll-off of the cone. Size runs from a small
//    practice speaker (260 Hz .. 3 kHz) to a big closed cabinet (70 Hz .. 6 kHz). Blended in
//    by the cabinet control, with a trim that keeps it about as loud as the sound without it.
//
// Bounds: the makeup is at most 4, and the wet signal ends in a gentle saturator that holds
// it within +-2 (at half of full scale it takes off a tenth of a decibel). Mix at zero passes
// the input bit for bit.
//
// Timing: control-rate work runs on a fixed 16-frame grid counted from reset(), so the output
// does not depend on how the host cuts the stream into process() calls, and two fresh
// instances given the same input and calls produce identical output.
//
// Sleep: after 0.1 s of digital silence in and nothing left in the filters above -140 dB, the
// effect passes the silence through at no cost until a sample that is not zero arrives.
#pragma once

#include <cstdint>

#include "dsp/filters.h"
#include "engines/fx/fx_util.h"
#include "engines/module.h"

namespace nr {

class Breaker final : public Effect {
public:
    // Parameter indices: page 0, main row then R2 row.
    enum Param : int {
        kDrive = 0,    // blue: how hard, across the kind's own range of gain
        kTone = 1,     // green: bipolar; dark .. flat (0.5) .. bright
        kCabinet = 2,  // white: how much of the speaker cabinet's colour
        kMix = 3,      // orange: dry to wet, equal power
        kKind = 4,     // R2 blue: warm, crunch, fuzz, fold
        kTight = 5,    // R2 green: 20 Hz .. 1 kHz; the lows below it stay clean
        kSize = 6,     // R2 white: the cabinet, a small practice speaker .. a big closed box
        kBias = 7      // R2 orange: the curve off centre: even harmonics; sputter on fuzz
    };
    enum Kind : int { kWarm = 0, kCrunch = 1, kFuzz = 2, kFold = 3 };

    // What publish() puts in LiveState:
    //  v[0]  drive, the knob as smoothed, 0..1
    //  v[1]  tone, the knob as smoothed, 0..1 (0.5 = flat)
    //  v[2]  cabinet, the knob as smoothed, 0..1
    //  v[3]  how hard the shaper is pushed now: its input's level (the measured level times
    //        the gain) on a log scale, 0 at 1/16 of full scale (-24 dB) .. 1 at 64 times it
    //        (+36 dB). 0.4 is where the curve bends (0 dB)
    //  v[4]  kind as a fraction: 0 warm, 1/3 crunch, 2/3 fuzz, 1 fold (glides during a change)
    //  v[5]  tight, the knob as smoothed, 0..1
    //  v[6]  size, the knob as smoothed, 0..1
    //  v[7]  bias, the knob as smoothed, 0..1
    //  v[8]  how much the shaper squashes now: 1 - its gain at the measured level over its
    //        gain for the smallest signal, 0 (clean) .. 1 (flattened)
    //  v[9]  the input's level on a 60 dB scale, 0..1 (0 = -60 dBFS or quieter)
    //  scope[128]  the recent output, one mono sample ((left + right) / 2) every second frame,
    //        oldest first: the last 5.3 ms
    //  level output peak of the last process() call, 0..1. voices and lastNote are 0.
    enum Live : int {
        kLiveDrive = 0,
        kLiveTone = 1,
        kLiveCabinet = 2,
        kLivePush = 3,
        kLiveKind = 4,
        kLiveTight = 5,
        kLiveSize = 6,
        kLiveBias = 7,
        kLiveSquash = 8,
        kLiveLevel = 9
    };

    // The half-band filters' coefficients: three allpasses in each of the two branches.
    static constexpr int kHalfBandStages = 3;

    Breaker();
    static const ModuleInfo& moduleInfo();

    const ModuleInfo& info() const override;
    void prepare(double sampleRate) override;
    void reset() override;
    void setParam(int index, float value) override;
    void process(float* left, float* right, int frames, const HostClock& clock) override;
    void publish(LiveState& out) const override;

    // The curve of a kind, as the scene draws it: the shaper's output for an input x (in
    // units of full scale) at this drive and bias (both 0..1), before the makeup. For fuzz
    // the bias depends on the gain, as it does in the effect.
    static float curve(int kind, float drive, float bias, float x);
    // The gain into the shaper for a kind at a drive, linear.
    static float gainFor(int kind, float drive);

    // For tests: run the shaper at 48 kHz instead of 96 (to measure what the oversampling
    // saves). Takes effect at the next reset().
    void setOversampling(bool on) { oversampleWant_ = on; }
    // For tests: the makeup in use now, and the small-signal gain of the shaper.
    float makeup() const { return makeupNow_; }
    float smallGain() const { return slope0_; }

private:
    // A trapezoidal state-variable filter (as in dsp/filters.h) for both channels at once, in
    // the lanes of one vector: lanes 0 and 1 are left and right.
    struct Svf2 {
        fx::Lanes s1 = fx::lanes(0.f), s2 = fx::lanes(0.f);
        fx::Lanes g = fx::lanes(0.1f), kg = fx::lanes(1.5f), d = fx::lanes(0.87f);
        float gs = 0.1f, ks = 1.4f;
        void set(float hz, float q, float sampleRate);
        void clear() { s1 = s2 = fx::lanes(0.f); }
        void run(fx::Lanes x, fx::Lanes& lp, fx::Lanes& bp, fx::Lanes& hp) {
            hp = (x - kg * s1 - s2) * d;
            const fx::Lanes v1 = g * hp;
            bp = v1 + s1;
            s1 = bp + v1;
            const fx::Lanes v2 = g * bp;
            lp = v2 + s2;
            s2 = lp + v2;
        }
    };

    void controlTick(bool snap);
    void run(float* left, float* right, int n, int first, float& peak);
    template <bool kFull>
    void chunk(float* left, float* right, int n, int first, float& peak);
    void setCabinet(float size);
    // The shaper's output RMS for noise-like input of RMS r with the targets in use.
    float predictRms(float r) const;

    fx::Controls ctl_;
    float sampleRate_ = (float)kSampleRate;
    int untilTick_ = 0;
    int quietRun_ = 0, quietNeed_ = 0;
    bool sleeping_ = true, through_ = false;
    bool oversample_ = true, oversampleWant_ = true;
    float paramCoef_ = 1.f;

    // Kinds: smoothed one-hot, and each kind's gain, bias, and the curve's value at the bias
    // (taken off, so silence stays silence).
    float kindW_[4] = {1.f, 0.f, 0.f, 0.f};
    fx::Ramp weight_[4], gain_[4], bias_[4], offset_[4];

    // The split.
    fx::OnePoleDf2 splitA_, splitB_;
    float lastTight_ = -1.f;

    // The half-bands: lanes {left even, left odd, right even, right odd}.
    fx::Lanes upX_[kHalfBandStages], upY_[kHalfBandStages];
    fx::Lanes downX_[kHalfBandStages], downY_[kHalfBandStages];
    float lastOddL_ = 0.f, lastOddR_ = 0.f;
    DcBlocker dc_[2];

    // Level and makeup.
    float sumSq_ = 0.f, held_ = 0.f, heldFall_ = 1.f, inPeak_ = 0.f;
    int holdLeft_ = 0, holdTicks_ = 90;
    float level_ = 0.f, slope0_ = 1.f, makeupNow_ = 1.f, squash_ = 0.f, push_ = 0.f;
    fx::Ramp makeupR_;

    // Tone and cabinet.
    fx::OnePoleDf2 tilt_;
    fx::Ramp lowGain_, highGain_;
    Svf2 cabHp_, cabMid_, cabLp1_, cabLp2_;
    float cabMidGain_ = 0.f, cabTrim_ = 1.f, lastSize_ = -1.f;
    fx::Ramp cabWet_;

    fx::Ramp dry_, wet_;
    float lastMix_ = -1.f, mixDry_ = 1.f, mixWet_ = 0.f, lastTone_ = -1.f;

    uint32_t frames_ = 0;
    fx::ScopeRing scope_;
    float peak_ = 0.f;
};

}  // namespace nr
