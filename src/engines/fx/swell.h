// SPDX-License-Identifier: GPL-3.0-or-later
// nami.swell ("Swell"): chorus, ensemble, phaser, and flanger from one module.
//
//  - Chorus: one voice per side, a delay of 5 .. 30 ms (stages) swept by a sine LFO. The
//    sweep is held under a pitch wobble of about 27 cents at full depth, so a fast rate does
//    not turn it into vibrato soup.
//  - Ensemble: three voices per side, 120 degrees apart on the LFO, each with a faster
//    vibrato on top (eight times the rate, 3 .. 8 Hz): the thick string-machine sound.
//  - Phaser: twelve first-order allpass stages per side, all swept together around 650 Hz
//    (up to 2.6 octaves either way); stages picks how many are heard (2, 4, .. 12) and a
//    change cross-fades between taps. Feedback (taken three samples back, 62 us, which lets
//    three samples run through the stages together) makes it vocal.
//  - Flanger: a short delay, 0.3 .. 6 ms (stages), swept up to 2.5 octaves either way, with
//    feedback for the resonant whoosh.
//  - Colour sets the feedback (and, for chorus and ensemble, darkens the wet path from
//    16 kHz to 4.5 kHz); every feedback path runs through a soft clip, so nothing runs away.
//    The wet level is trimmed as feedback rises.
//  - Spread offsets the right channel's LFO by up to half a cycle.
//  - Sync locks one LFO cycle to 1, 2, or 4 bars of 4/4 at the host tempo. While the tape
//    plays the phase follows the tape's beat (closing any gap at a limited speed, so a
//    locate never makes the sweep jump); stopped, it runs on at the tempo's rate.
//  - Kind changes cross-fade over 30 ms.
//
// Bounds: every feedback path is soft clipped, so the wet signal is bounded for any input
// and setting. Mix at zero passes the input bit for bit.
//
// Timing: control-rate work runs on a fixed 16-frame grid counted from reset(); the output
// does not depend on how the host cuts the stream into process() calls (with the tape
// stopped, or with a host clock that advances consistently with the frames), and two fresh
// instances given the same input and calls produce identical output.
//
// Sleep: once the input has been digital silence and nothing in the delay lines or the
// allpass stages has been above -140 dB for a whole line length (85 ms), the effect passes
// the silence through at no cost until a sample that is not zero arrives.
#pragma once

#include <cstdint>

#include "engines/fx/fx_util.h"
#include "engines/module.h"

namespace nr {

class Swell final : public Effect {
public:
    // Parameter indices: page 0, main row then R2 row.
    enum Param : int {
        kRate = 0,    // blue: LFO rate 0.03 .. 10 Hz (ignored while sync is on)
        kDepth = 1,   // green: sweep depth
        kColour = 2,  // white: feedback and tone, clean .. resonant
        kMix = 3,     // orange: dry to wet, equal power
        kKind = 4,    // R2 blue: chorus, ensemble, phaser, flanger
        kSpread = 5,  // R2 green: right LFO offset, 0 .. 180 degrees
        kSync = 6,    // R2 white: free, 1 bar, 2 bars, 4 bars per LFO cycle
        kStages = 7   // R2 orange: phaser stages 2 .. 12, or the base delay of the delay kinds
    };
    enum Kind : int { kChorus = 0, kEnsemble = 1, kPhaser = 2, kFlanger = 3 };

    // What publish() puts in LiveState:
    //  v[0]  LFO phase, 0..1 (the left channel's; the right one is v[0] + v[6] / 2)
    //  v[1]  depth, the knob as smoothed, 0..1
    //  v[2]  left modulation now, 0..1: (sin(2 pi phase) + 1) / 2, so 0 is the shortest
    //        delay (or lowest phaser sweep) and 1 the longest (highest)
    //  v[3]  right modulation now, 0..1, the same way
    //  v[4]  kind as a fraction: 0 chorus, 1/3 ensemble, 2/3 phaser, 1 flanger (glides
    //        during a change)
    //  v[5]  colour, the knob as smoothed, 0..1
    //  v[6]  spread, the knob as smoothed, 0..1 (1 = half a cycle between the sides)
    //  v[7]  LFO rate in Hz now, divided by 10 (0..1)
    //  scope[128]  the recent output, one mono sample ((left + right) / 2) every fourth
    //        frame, oldest first: the last 10.7 ms
    //  level output peak of the last process() call, 0..1. voices and lastNote are 0.
    enum Live : int {
        kLivePhase = 0,
        kLiveDepth = 1,
        kLiveLeft = 2,
        kLiveRight = 3,
        kLiveKind = 4,
        kLiveColour = 5,
        kLiveSpread = 6,
        kLiveRate = 7
    };

    static constexpr int kStageCount = 12;

    Swell();
    static const ModuleInfo& moduleInfo();

    const ModuleInfo& info() const override;
    void prepare(double sampleRate) override;
    void reset() override;
    void setParam(int index, float value) override;
    void process(float* left, float* right, int frames, const HostClock& clock) override;
    void publish(LiveState& out) const override;

    // For tests: the LFO rate in Hz now.
    float rateHz() const { return rateHz_; }

private:
    void controlTick(const HostClock& clock, int offset, bool snap);
    void run(float* left, float* right, int n, int first, float& peak);
    template <bool kFull>
    void chunk(float* left, float* right, int n, int first, float& peak);

    fx::Controls ctl_;
    float sampleRate_ = (float)kSampleRate;
    int untilTick_ = 0;
    int quietRun_ = 0, quietNeed_ = 0;
    bool sleeping_ = true, through_ = false, delayOn_ = false, phaserOn_ = false;
    float paramCoef_ = 1.f;

    float kindW_[4] = {1.f, 0.f, 0.f, 0.f};
    bool kindOn_[4] = {false, false, false, false};
    fx::Ramp weight_[4];
    float lastRate_ = -1.f, lastStages_ = -1.f, lastColour_ = -1.f, lastDark_ = -1.f;
    int lastSync_ = -1;
    float baseC_ = 1.f, baseE_ = 1.f, baseF_ = 1.f;
    float phase_ = 0.f, vibPhase_ = 0.f, rateHz_ = 1.f;
    float modL_ = 0.5f, modR_ = 0.5f;

    // Delay kinds: one line per side; voice taps: chorus, ensemble x3, flanger.
    fx::Line line_[2];
    fx::Ramp tap_[2][5];
    fx::OnePoleDf tone_[2];
    fx::Ramp feedback_, delayTrim_;

    // Phaser.
    float apS_[2][kStageCount];
    float apOut_[2][3];  // the last three outputs of each side, newest first, for the feedback
    fx::Ramp coef_[2];
    fx::Ramp phFeedback_, phTrim_, phFade_;
    int tapFrom_ = 6, tapTo_ = 6;

    fx::Ramp dry_, wet_;
    float lastMix_ = -1.f, mixDry_ = 1.f, mixWet_ = 0.f;

    uint32_t frames_ = 0;
    fx::ScopeRing scope_;
    float peak_ = 0.f;
};

}  // namespace nr
