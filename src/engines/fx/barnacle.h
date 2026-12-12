// SPDX-License-Identifier: GPL-3.0-or-later
// nami.barnacle ("Barnacle"): lo-fi. Sample-rate and bit-depth reduction with character.
//
// Signal path, per channel:
//   input -> wear (crush, vinyl, or radio) -> quantiser (with dither) -> sample and hold
//         -> low-pass -> gate -> equal-power mix with the dry input
//
//  - Rate: the sample-and-hold clock, 48 kHz (off) down to 500 Hz. From the top down to about
//    3.9 kHz the steps are hard (the crunchy, aliasing sampler sound); below that they are
//    smoothed more and more (each new value is approached along a curve that arrives by the
//    end of its hold), so the bottom of the range turns muffled instead of harsh.
//  - Jitter varies each hold's length at random, up to a factor of 2.8 either way.
//  - Bits: 16 (off) down to 2, continuously (a fractional bit depth is a step size between
//    two whole ones). Triangular dither of up to one step is added before rounding: in full
//    while the input reaches a quarter of a step, then shrinking with it, so a fading tail
//    sinks into a little noise instead of being chopped off, and the noise goes when the
//    signal does.
//  - Wear, by kind (all noise comes from fixed-seed generators here, and follows the input:
//    it starts when sound arrives, holds a second after it stops, and fades out over half a
//    second, so silence in is silence out):
//      crush  digital overload: up to 18 dB into a hard clip, level-compensated
//      vinyl  crackle (sparse clicks and the odd pop), rumble (noise below 30 Hz), and wow at
//             33 1/3 rpm with a little flutter (up to about 0.35% of pitch)
//      radio  the band narrows to 500 Hz .. 2.4 kHz, the image to mono, a compressor squeezes
//             the level, and static (noise that fades in and out) sits under it
//    Kind changes cross-fade over 30 ms.
//  - Filter: a 12 dB/octave low-pass after the damage, 200 Hz .. 20 kHz; at the top it is
//    out of the circuit.
//  - Gate: off at 0; rising, the threshold climbs to -30 dB and the cut deepens from a gentle
//    expander to a hard gate.
//
// Transparent: with rate, bits, and filter at the top and wear and gate at zero (the filter's
// and gate's defaults), the wet signal is the input bit for bit.
//
// Bounds: the quantiser holds the signal within +-1 before the filter; the added noise is
// limited. Mix at zero passes the input bit for bit.
//
// Timing: control-rate work runs on a fixed 16-frame grid counted from reset(), and every
// noise generator advances once per frame, so the output does not depend on how the host
// cuts the stream into process() calls, and two fresh instances given the same input and
// calls produce identical output.
//
// Sleep: once the input has been digital silence, the noise has faded, and the output has
// been zero for 0.1 s, the effect passes the silence through until a sample that is not
// zero arrives.
#pragma once

#include <cstdint>

#include "engines/fx/fx_util.h"
#include "engines/module.h"

namespace nr {

class Barnacle final : public Effect {
public:
    // Parameter indices: page 0, main row then R2 row.
    enum Param : int {
        kRate = 0,    // blue: 500 Hz .. 48 kHz (the top is off); hard steps above ~3.9 kHz, smoothed below
        kBits = 1,    // green: 2 .. 16 bits (the top is off)
        kWear = 2,    // white: how much of the kind's character
        kMix = 3,     // orange: dry to wet, equal power
        kKind = 4,    // R2 blue: crush, vinyl, radio
        kJitter = 5,  // R2 green: random variation of the hold lengths
        kFilter = 6,  // R2 white: low-pass after the damage, 200 Hz .. 20 kHz (the top is off)
        kGate = 7     // R2 orange: off .. hard gate at -30 dB
    };
    enum Kind : int { kCrush = 0, kVinyl = 1, kRadio = 2 };

    // What publish() puts in LiveState:
    //  scope[128]  the recent output, one mono sample ((left + right) / 2) every second frame,
    //        oldest first: the last 5.3 ms. The stair-steps of the sample and hold show as
    //        runs of equal values (at 4 kHz, six points a step).
    //  v[0]  the hold length in use now, normalised: log2(samples per hold) / log2(96), so
    //        0 = every sample (48 kHz) and 1 = 96 samples (500 Hz); jitter makes it twitch
    //  v[1]  bit depth, 0..1: (bits - 2) / 14, so 1 = 16 bits (off)
    //  v[2]  wear, the knob as smoothed, 0..1
    //  v[3]  noise being added now (crackle, rumble, static, and dither together): its RMS
    //        over about 50 ms on a 60 dB scale (0 = -60 dBFS or quieter, 1 = 0 dBFS)
    //  v[4]  kind as a fraction: 0 crush, 0.5 vinyl, 1 radio (glides during a change)
    //  v[5]  jitter, the knob as smoothed, 0..1
    //  v[6]  how far the gate is closing the signal now: 0 open .. 1 shut
    //  v[7]  the last crackle's size, 0..1, decaying over about 100 ms (vinyl and radio)
    //  level output peak of the last process() call, 0..1. voices and lastNote are 0.
    enum Live : int {
        kLiveHold = 0,
        kLiveBits = 1,
        kLiveWear = 2,
        kLiveNoise = 3,
        kLiveKind = 4,
        kLiveJitter = 5,
        kLiveGate = 6,
        kLiveCrackle = 7
    };

    Barnacle();
    static const ModuleInfo& moduleInfo();

    const ModuleInfo& info() const override;
    void prepare(double sampleRate) override;
    void reset() override;
    void setParam(int index, float value) override;
    void process(float* left, float* right, int frames, const HostClock& clock) override;
    void publish(LiveState& out) const override;

private:
    void controlTick(bool snap);
    void run(float* left, float* right, int n, int first, float& peak);
    template <bool kFull>
    void chunk(float* left, float* right, int n, int first, float& peak);

    fx::Controls ctl_;
    float sampleRate_ = (float)kSampleRate;
    int untilTick_ = 0;
    int quietRun_ = 0, quietNeed_ = 0;
    bool sleeping_ = true, through_ = false;
    float paramCoef_ = 1.f;

    float kindW_[3] = {0.f, 1.f, 0.f};
    fx::Ramp weight_[3], wear_;

    // Sample and hold.
    bool holdOn_ = false;
    fx::Ramp inc_;
    float slew_ = 1.f;  // 1 = hard steps
    float holdPhase_ = 0.f, holdMul_ = 1.f, heldL_ = 0.f, heldR_ = 0.f, outL_ = 0.f, outR_ = 0.f;
    float holdLen_ = 1.f, jitter_ = 0.f;

    // Quantiser.
    bool bitsOn_ = false;
    float step_ = 0.f, invStep_ = 0.f;
    fx::Ramp dither_;
    float envelope_ = 0.f, envRelease_ = 0.f;

    // Vinyl.
    fx::Line wowLine_[2];
    fx::Ramp wow_;
    float wowPhase_ = 0.f, flutterPhase_ = 0.f;
    uint32_t crackleChance_ = 0;
    float crackleAmp_ = 0.f, click_ = 0.f, pop_ = 0.f, crackleSeen_ = 0.f;
    fx::OnePoleDf rumbleLp_[2];
    fx::Ramp rumble_;

    // Radio.
    fx::OnePoleDf2 radioHp_[2], radioLp_[2];  // two of each, both channels in each
    fx::Ramp width_, squeeze_, static_;
    float fading_ = 0.5f, fadingTarget_ = 0.5f;
    fx::OnePoleDf staticLp_;

    // Crush.
    fx::Ramp crushGain_, crushTrim_;

    // Noise follows the input.
    float presence_ = 0.f;
    int presenceHold_ = 0;
    fx::Ramp noiseAmp_;
    fx::Rand rand_[6];  // crackle, rumble, static, left dither, jitter, right dither
    uint32_t ticks_ = 0;

    // Filter and gate.
    fx::OnePoleDf2 lp1_, lp2_;
    fx::Ramp filterMix_;
    float gateEnv_ = 0.f, gateGain_ = 1.f, gateRelease_ = 0.f;
    fx::Ramp gate_;

    fx::Ramp dry_, wet_;
    float lastMix_ = -1.f, mixDry_ = 1.f, mixWet_ = 0.f;
    float lastWear_ = -1.f, lastRate_ = -1.f, lastBits_ = -1.f, lastFilter_ = -1.f;
    float incNow_ = 1.f, crushG_ = 1.f, crushT_ = 1.f, gateOpen_ = 1.f, gateClose_ = 1.f;

    float blockPeak_ = 0.f, noiseSum_ = 0.f, noisePow_ = 0.f, powCoef_ = 0.f;
    uint32_t frames_ = 0;
    fx::ScopeRing scope_;
    float peak_ = 0.f;
};

}  // namespace nr
