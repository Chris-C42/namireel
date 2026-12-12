// SPDX-License-Identifier: GPL-3.0-or-later
// nami.grotto ("Grotto"): a reverb, from a small room to a long wash, with four kinds.
//
// Signal path, per channel:
//   input -> DC blocker -> predelay line --+--> early reflections (taps on the predelay line)
//                                          +--> tone low-pass --> four Schroeder allpasses
//                                          |                       --> the tank (room, plate, hall)
//                                          +--> tone low-pass --> two springs (spring)
//   wet = early + tank + springs -> gentle low cut -> equal-power mix with the dry input
//
// The tank is a feedback delay network: eight delay lines whose outputs are damped, mixed
// by an 8x8 Hadamard matrix, and written back with the new input. Each line's damping is a
// one-pole low-pass. Its gain at DC is set from the line's own length, so low frequencies
// take exactly the decay time to fall 60 dB on every line. Its loss of highs per pass is the
// same on every line (worked out so a line of the mean length keeps the highs for the share
// of the decay time that tone sets): per second the long lines then hold their highs a
// little longer than the short ones, so the top of the tail is carried by the lines whose
// modes lie closest together, and it does not ring. Four of the lines are read through
// slowly modulated, Hermite-interpolated taps (motion), which keeps the modes moving. Room,
// plate, and hall differ in the tank's size range, the allpass diffusion, early
// reflections, brightness, and motion.
//
// The spring is a separate pair of loops: a 48-stage cascade of first-order allpasses (the
// dispersion that turns a click into a falling "boing"), a delay of one spring length, and
// the same kind of damping. Each pass through the loop smears a transient further, so the
// echoes go from chirps to a wash. The cascade is run as a wavefront (stage k works on the
// sample stage k-1 finished one step earlier), which adds 48 samples to the loop but lets
// every stage run at once.
//
// Changing kind moves the input to the new structure over 60 ms and lets what the old one
// holds ring out. Size slides the delay lines to their new lengths at a limited speed, so the
// tail bends in pitch a little rather than clicking.
//
// Hold: the input is faded out of the tank over 50 ms while the damping fades to none and the
// loop gain to exactly one. The Hadamard matrix is orthogonal, so the held tail neither grows
// nor decays (only the motion's interpolation takes a little off the very top over time).
//
// Bounds: every value written into a delay loop is held to +-kTankLimit, so the output is
// bounded for any input and any settings; with ordinary material the limit is never reached.
// Input normalisation follows the decay time (longer decays take in less), so the steady
// level of a long wash stays within a few dB of a short one.
//
// Mix at zero passes the input bit for bit (the wet path still runs, so raising the mix
// reveals a tail that is already there).
//
// Timing: control-rate work runs on a fixed 16-frame grid counted from reset(), so the output
// does not depend on how the host cuts the stream into process() calls, and two fresh
// instances given the same input and calls produce identical output.
//
// Sleep: once the input has been digital silence and nothing in the predelay line, the tank,
// or the springs has been above -140 dB for 0.5 s, the effect stops working (from the next
// control tick) and passes the silence through until a sample that is not zero arrives.
// While asleep, parameter changes take effect at once instead of gliding. The tank and the
// springs also stop on their own once they are silent and not being fed.
//
// Work is done a control period at a time: every delay in the effect is longer than a
// period, so each line is read for the whole chunk before it is written, and the arithmetic
// runs in short loops over the chunk. Ramps are evaluated in closed form at each frame, so
// the numbers are the same however the chunk was cut.
#pragma once

#include <cstdint>

#include "dsp/delay.h"
#include "dsp/filters.h"
#include "engines/fx/fx_util.h"
#include "engines/module.h"

namespace nr {

class Grotto final : public Effect {
public:
    // Parameter indices: page 0, main row then R2 row.
    enum Param : int {
        kSize = 0,      // blue: room size (each kind has its own range; spring: spring length)
        kDecay = 1,     // green: RT60 at low and mid frequencies, 0.2 s .. 20 s
        kTone = 2,      // white: dark (highs die fast) .. bright (highs ring, low end thinned)
        kMix = 3,       // orange: dry to wet, equal power
        kKind = 4,      // R2 blue: room, plate, hall, spring
        kPredelay = 5,  // R2 green: 0 .. 250 ms
        kMotion = 6,    // R2 white: tank modulation, still .. chorused
        kHold = 7       // R2 orange: off / on (freeze the tail, stop taking input)
    };
    enum Kind : int { kRoom = 0, kPlate = 1, kHall = 2, kSpring = 3 };

    // What publish() puts in LiveState:
    //  scope[128]  the wet signal's envelope over the last 1.02 s, oldest first: each point is
    //              the peak of the wet output (louder channel) over 384 frames (8 ms), on a
    //              60 dB scale (0 = -60 dBFS or quieter, 1 = 0 dBFS). A struck note draws a
    //              rise and a straight-ish falling slope; hold draws a flat line.
    //  v[0]  size, the knob as smoothed, 0..1
    //  v[1]  tail energy now: RMS of the wet output over about the last 50 ms, on the same
    //        60 dB scale, 0..1
    //  v[2]  decay, the knob as smoothed, 0..1 (0.2 s .. 20 s on an exponential scale)
    //  v[3]  motion LFO phase, 0..1 (turns at 0.12 Hz .. 1.1 Hz as motion rises)
    //  v[4]  kind as a fraction: 0 room, 1/3 plate, 2/3 hall, 1 spring (glides over 60 ms
    //        when the kind changes)
    //  v[5]  hold, 0..1 (0 = taking input, 1 = frozen; fades over 50 ms)
    //  v[6]  predelay, the knob as smoothed, 0..1 (0 .. 250 ms)
    //  v[7]  tone, the knob as smoothed, 0..1
    //  level output peak of the last process() call, 0..1. voices and lastNote are 0.
    enum Live : int {
        kLiveSize = 0,
        kLiveEnergy = 1,
        kLiveDecay = 2,
        kLiveMotion = 3,
        kLiveKind = 4,
        kLiveHold = 5,
        kLivePredelay = 6,
        kLiveTone = 7
    };

    static constexpr int kLines = 8;
    static constexpr int kSpringStages = 48;
    static constexpr float kTankLimit = 1.25f;

    Grotto();
    static const ModuleInfo& moduleInfo();

    const ModuleInfo& info() const override;
    void prepare(double sampleRate) override;
    void reset() override;
    void setParam(int index, float value) override;
    void process(float* left, float* right, int frames, const HostClock& clock) override;
    void publish(LiveState& out) const override;

    // For tests: the decay time in seconds the decay control now asks for.
    float decaySeconds() const;

private:
    // A cascade of first-order allpasses, all stages updated at once as a wavefront.
    struct Disperser {
        float y[3][kSpringStages + 1];  // the stage inputs/outputs at steps n, n-1, n-2
        int cur = 0;
        void clear();
        float process(float x, float a);
    };

    struct Shape {
        float sizeLo, sizeHi;  // tank scale range across the size control
        float diffuse;         // input allpass gain
        float early;           // early reflection level
        float bright;          // multiplies the share of the decay time the highs get
        float motion;          // multiplies the modulation depth
        float spring;          // 1 = the input goes to the springs, 0 = to the tank
    };

    void controlTick(bool snap);
    // Runs n frames that start `first` frames into the current control period.
    void run(float* left, float* right, int n, int first, float& peak);
    template <bool kFull>
    void chunk(float* left, float* right, int n, int first, float& peak);
    void updateDamping(bool force);

    fx::Controls ctl_;
    float sampleRate_ = (float)kSampleRate;
    float srScale_ = 1.f;  // sample rate / 48 kHz
    int untilTick_ = 0;
    // Blank frames in a row (input silent, nothing ringing), and how many make the effect
    // sleep. Sleep, and which parts run, are decided at control ticks.
    int quietRun_ = 0, quietNeed_ = 0;
    int fdnQuiet_ = 0, fdnNeed_ = 0, sprQuiet_ = 0, sprNeed_ = 0;
    bool sleeping_ = true, fdnOn_ = false, sprOn_ = false, erOn_ = false, through_ = false;

    float kindW_[4] = {0.f, 0.f, 1.f, 0.f};  // smoothed one-hot of the kind
    Shape shape_ = {0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
    bool shapeDirty_ = true;
    float paramCoef_ = 1.f, glideCoef_ = 1.f;

    // Control-rate values, worked out again only when the controls they come from move.
    float lastSize_ = -1.f, lastDecay_ = -1.f, lastTone_ = -1.f, lastMix_ = -1.f, lastPre_ = -1.f;
    float scale_ = 1.f, sizeNorm_ = 1.f, decayT_ = 1.f, decayNorm_ = 1.f, ratio_ = 0.3f, preWant_ = 1.f;
    float lineWant_[kLines] = {}, sprWant_[2] = {};
    float dampT_ = -1.f, dampRatio_ = -1.f, dampHold_ = -1.f;
    float mixDry_ = 1.f, mixWet_ = 0.f;

    // Input stage.
    DcBlocker dc_[2];
    fx::Line pre_[2];
    fx::Ramp preDelay_;
    fx::OnePoleDf toneLp_[2];
    fx::Line diff_[2][4];
    int diffDelay_[2][4];
    float diffG_ = 0.6f;
    fx::Ramp erLevel_, erScale_;

    // Tank.
    fx::Line line_[kLines];
    fx::Ramp delay_[kLines];
    fx::Ramp mod_[4];
    float dampA_[kLines], dampB_[kLines], dampS_[kLines];
    fx::Ramp fdnIn_;

    // Springs.
    fx::Line spr_[2];
    Disperser disp_[2];
    fx::Ramp sprDelay_[2], sprMod_[2];
    float sprA_[2], sprB_[2], sprS_[2];
    float sprCoef_[2] = {-0.78f, -0.74f};
    fx::OnePoleDf sprLp1_[2], sprLp2_[2], sprHp_[2];
    fx::Ramp sprIn_;

    // Output.
    fx::OnePoleDf lowCut_[2];
    fx::Ramp dry_, wet_;
    float hold_ = 0.f;
    float motionPhase_ = 0.f;

    // Meters.
    float winPeak_ = 0.f, energyAcc_ = 0.f, energy_ = 0.f, energyCoef_ = 0.f, peak_ = 0.f;
    int scopeTicks_ = 0;
    fx::ScopeRing scope_;
};

}  // namespace nr
