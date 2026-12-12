// SPDX-License-Identifier: GPL-3.0-or-later
// nami.tide ("Tide"): a virtual analog synth. Two band-limited oscillators, a sine an
// octave down, and a little noise run into a four-pole ladder filter with its own envelope.
#pragma once

#include "dsp/adsr.h"
#include "dsp/filters.h"
#include "dsp/osc.h"
#include "engines/poly_synth.h"

namespace nr {

class Tide final : public PolySynth {
public:
    // Parameter indices: page 0 (ENGINE), main row then R2 row. Page 1 is kAmpPage.
    enum Param : int {
        kShape = 0,      // blue: triangle -> saw -> square -> narrow pulse
        kCutoff = 1,     // green: 40 Hz .. 18 kHz
        kResonance = 2,  // white
        kSweep = 3,      // orange: how far the filter envelope opens the filter
        kDetune = 4,     // R2 blue: second oscillator spread, then a fifth, then an octave
        kSub = 5,        // R2 green: level of the sine an octave below
        kContour = 6,    // R2 white: filter envelope decay time
        kDrive = 7       // R2 orange: level into the filter
    };

    // What publish() puts in LiveState::v. The scope is one cycle of the newest voice's
    // filtered waveform (128 points, phase-locked to the note so the picture holds still),
    // scaled by that voice's amp envelope; flat when nothing sounds.
    enum Live : int {
        kLiveCutoff = 0,     // the newest voice's cutoff after envelope, key tracking, and mod, on the cutoff control's 0..1 scale
        kLiveResonance = 1,  // 0..1
        kLiveFilterEnv = 2,  // the newest voice's filter envelope, 0..1
        kLiveShape = 3       // 0..1
    };

    Tide();
    static const ModuleInfo& moduleInfo();

    void publish(LiveState& out) const override;

protected:
    void onPrepare() override;
    void onReset() override;
    void onControl(const HostClock& clock) override;
    void voiceStart(int v, const VoicePitch& pitch, bool fromSilence) override;
    void voiceRelease(int v) override;
    void voiceControl(int v, const VoicePitch& pitch) override;
    void voiceRender(int v, float* out, int n) override;

private:
    static constexpr int kScopeRing = 4096;  // room for three cycles of a 36 Hz note

    struct Voice {
        float phase1 = 0.f, phase2 = 0.f, phaseSub = 0.f;
        float inc1 = 0.f, inc2 = 0.f, incSub = 0.f;       // cycles per sample, now
        float step1 = 0.f, step2 = 0.f, stepSub = 0.f;    // their per-sample ramps
        Ladder filter;
        Adsr filterEnv;          // stepped once per control period
        float filterEnvLevel = 0.f;
        float cutoffNorm = 0.f;  // for the scene
        Noise noise;
        bool fresh = false;      // started since the last control tick: jump, do not ramp
    };

    void setPitch(Voice& vc, const VoicePitch& pitch, bool ramp);
    void setFilter(Voice& vc, const VoicePitch& pitch, bool ramp);

    Voice voices_[kSynthVoices];

    // Shared by every voice, kept up to date once per control period in onControl().
    float triGain_ = 0.f, sawGain_ = 0.5f, saw2Gain_ = 0.f, width_ = 0.5f;
    float ratio1_ = 1.f, ratio2_ = 1.f;
    float subGain_ = 0.f, noiseGain_ = 0.f;
    float drive_ = 1.f, makeup_ = 1.f, resonance_ = 0.f;
    float baseOctaves_ = 4.f, sweepOctaves_ = 0.f, modOctaves_ = 0.f;
    float vibratoPhase_ = 0.f, vibratoRatio_ = 1.f;
    AdsrShape filterShape_;
    // The control values the groups above were last worked out from; -1 forces a first pass.
    float contourValue_ = -1.f, shapeValue_ = -1.f, detuneValue_ = -1.f, driveValue_ = -1.f;

    // The newest voice's filtered output, for the scope.
    float scope_[kScopeRing];
    uint32_t scopePos_ = 0;
    int scopeVoice_ = -1;
};

}  // namespace nr
