// SPDX-License-Identifier: GPL-3.0-or-later
// nami.halyard ("Halyard"): a plucked string.
//
// An extended Karplus-Strong string (a delay-line loop after Karplus and Strong 1983, with
// the extensions of Jaffe and Smith 1983): each string is a delay line read at a fractional
// position (four-point Hermite), then a one-pole low-pass (damping), four first-order
// allpasses (stiffness: higher partials travel faster, so they come out sharp, as on a wire
// or a bell), and a loss gain, written back. The read position is set every control period
// from the note's frequency minus the phase delay that the filters add at the fundamental,
// so the string stays in tune at any damping, stiffness, bend, glide, or tape speed, and it
// moves along a per-sample ramp, so pitch changes slide instead of clicking.
//
// The pluck is a short pulse (a smooth bump for a soft thumb, a sharp noisy edge for a hard
// pick) passed through a comb that notches the harmonics a pick at that point on the string
// cannot excite, then through a brightness filter, and added into the running loop. A
// second string (the `strings` control) gets the same pluck a moment later. After the loop
// comes a small body: three resonances whose size and strength follow the `body` control.
#pragma once

#include <cstdint>

#include "dsp/delay.h"
#include "dsp/osc.h"
#include "engines/inst/inst_dsp.h"
#include "engines/poly_synth.h"

namespace nr {

class Halyard final : public PolySynth {
public:
    // Parameter indices: page 0 (ENGINE), main row then R2 row. Page 1 is kAmpPage.
    enum Param : int {
        kPluck = 0,    // blue: soft thumb near the middle of the string -> hard pick near the bridge
        kDecay = 1,    // green: how long the string rings (60 ms .. 20 s to -60 dB); id "ring", shown as "decay"
        kTone = 2,     // white: loop brightness: how fast the upper partials die
        kBody = 3,     // orange: none -> a small box -> a large resonant body
        kStrings = 4,  // R2 blue: one string -> a detuned pair -> a pair an octave apart (twelve-string)
        kStretch = 5,  // R2 green: stiffness: nylon -> wire -> bell-like
        kMute = 6,     // R2 white: how hard the string is damped when the key is let go
        kDrive = 7     // R2 orange: saturation after the body
    };

    // What publish() puts in LiveState (besides voices, lastNote, and level from PolySynth).
    //  scope[0..127]  one period of the newest voice's string: the last P samples of its
    //                 delay loop (P = the period in samples), resampled to 128 points, oldest
    //                 first, times that voice's amp envelope, within -1..1. The window is
    //                 locked to the period, so a steady note gives a picture that holds still.
    //                 All zeros when nothing sounds.
    //  v[kLiveEnergy] the newest voice's energy, 0..1: the RMS of its output over the last
    //                 control period times its amp envelope, scaled so a firm default pluck
    //                 reads about 0.6. 0 when nothing sounds.
    //  v[kLivePick]   where the pick strikes, as a fraction of the string's length measured
    //                 from the bridge: 0.07 (hard, at the bridge) .. 0.45 (soft, mid-string).
    //                 Follows the pluck control.
    //  v[kLiveDamping] 0..1: how fast the newest voice's string is losing energy now, on a log
    //                 scale from 0 (a 20 s ring) to 1 (dead in 60 ms). Jumps up when a muted
    //                 note is let go. With nothing sounding it shows the decay control.
    //  v[kLiveBody]   the body control, 0..1 (0 = no body; size and resonance grow with it).
    enum Live : int { kLiveEnergy = 0, kLivePick = 1, kLiveDamping = 2, kLiveBody = 3 };

    Halyard();
    static const ModuleInfo& moduleInfo();

    void noteOn(int note, float velocity) override;
    void publish(LiveState& out) const override;

    // The lowest frequency a string can play; lower notes and bends hold here.
    static constexpr float kMinHz = 20.f;

protected:
    void onPrepare() override;
    void onReset() override;
    void onControl(const HostClock& clock) override;
    void voiceStart(int v, const VoicePitch& pitch, bool fromSilence) override;
    void voiceRelease(int v) override;
    void voiceControl(int v, const VoicePitch& pitch) override;
    void voiceRender(int v, float* out, int n) override;

private:
    static constexpr int kStages = 4;  // dispersion allpasses per string
    static constexpr int kModes = 3;   // body resonances

    // One delay loop.
    struct Loop {
        float delay = 100.f, delayStep = 0.f;  // read position in samples, and its per-sample ramp
        float period = 100.f;                  // the period it is tuned to, samples
        float lpA = 0.f, lp = 0.f;             // damping low-pass: y = (1 - a) x + a y[n-1]
        float apA = 0.f;                       // dispersion allpass coefficient
        float ap[kStages] = {0.f, 0.f, 0.f, 0.f};
        float gain = 0.99f;                    // loss per pass
        float scopePhase = 0.f;                // samples since the window for the scope began
    };

    struct Voice {
        Loop str[2];
        // The pluck in progress.
        int exAt = 0;          // samples since the pluck
        int exLen = 0;         // samples it lasts (0 = none in progress)
        float exPulse = 1.f;   // pulse length, samples
        int exPick = 1;        // comb delay (pick position times the period), samples
        int exLag2 = 0;        // the second string's pluck comes this much later
        uint32_t exSeed = 0;
        float exNoise = 0.f;   // share of noise in the pulse
        float exLevel = 0.f;
        float exLpA = 0.f, exLp = 0.f, exLp2 = 0.f;  // brightness filter on the pluck
        float hold = 1.f, holdTarget = 1.f;         // re-pluck damping of what was ringing
        int holdLeft = 0;
        // Second string.
        float level2 = 0.f, level2Step = 0.f;
        bool second = false;   // the second loop is running
        // Body and drive.
        float res[kModes][2] = {{0.f, 0.f}, {0.f, 0.f}, {0.f, 0.f}};
        // State.
        float velocity = 0.8f;
        float damp = 0.f;      // 0 while held; rises towards 1 after release (mute)
        bool released = false;
        float rms = 0.f;       // over the last control period
        float dampingShown = 0.f;
        float pick = 0.25f;
        bool fresh = false;
        uint32_t plucks = 0;
    };

    void tune(Loop& s, float hz, float t60, float harmonics, bool ramp);
    void startPluck(Voice& vc, float periodSamples);
    float pluckAt(const Voice& vc, int t) const;

    Voice voices_[kSynthVoices];
    DelayLine lines_[kSynthVoices][2];

    // Shared, from the controls, once per control period.
    float t60_ = 3.f, muteT60_ = 0.05f, harmonics_ = 30.f, stretch_ = 0.f, pickShare_ = 0.5f;
    float bodyDry_ = 1.f, bodyWet_ = 0.f;
    inst::ResonatorCoef body_[kModes];
    float bodyGain_[kModes] = {0.f, 0.f, 0.f};
    float bodyValue_ = -1.f;
    float driveAmt_ = 0.f, driveIn_ = 1.f, driveOut_ = 1.f;
    float detune2_ = 1.f, level2_ = 0.f;
    float holdCoef_ = 0.1f, dampCoef_ = 0.1f;
    float pendingVelocity_ = 0.8f;
    int scopeVoice_ = -1;
};

}  // namespace nr
