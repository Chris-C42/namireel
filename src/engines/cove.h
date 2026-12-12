// SPDX-License-Identifier: GPL-3.0-or-later
// nami.cove ("Cove"): a tape echo.
//
// Each channel is a loop: what is read back from the delay line is filtered, scaled by the
// feedback, added to the input, soft clipped, and written again. The pieces that make it
// behave like tape:
//  - The delay time is never jumped. It slides to a new setting at a limited rate, so the
//    pitch of what is in the loop bends the way it does when a tape head or motor moves.
//  - Age adds wow and flutter (slow and fast wobble of the read position), lowers the
//    loop's low-pass, and pushes the loop harder into its clipper, all together.
//  - The clipper sits inside the loop, so however far feedback is turned up the loop
//    settles at a fixed level instead of running away.
//  - Hold stops recording: the loop repeats what it holds, sample for sample, for as long
//    as it is on. Wobble and tone still act on the way out, so it stays alive.
//
// Like the synths, control-rate work runs on a fixed 16-frame grid counted from reset(), so
// the output does not depend on how the host cuts the stream into process() calls.
//
// Sleep. Once the input has been digital silence and everything on the tape has been below
// -140 dB for a whole pass of the tape (2.7 s), the effect stops working: it passes the
// silence through and costs almost nothing until a sample that is not zero arrives. While
// asleep, parameter changes take effect at once instead of gliding.
#pragma once

#include <cstdint>

#include "dsp/delay.h"
#include "dsp/filters.h"
#include "engines/module.h"

namespace nr {

class Cove final : public Effect {
public:
    // Parameter indices: page 0, main row then R2 row.
    enum Param : int {
        kTime = 0,      // blue: 20 ms .. 1.5 s (ignored while sync is on)
        kFeedback = 1,  // green: loop gain 0 .. 1.08
        kAge = 2,       // white: wobble, dullness, and saturation together
        kMix = 3,       // orange: dry to wet, equal power
        kSync = 4,      // R2 blue: free, 1/16, 1/8, 1/8 dotted, 1/4, 1/4 dotted, 1/2
        kSpread = 5,    // R2 green: stereo offset, becoming ping-pong at the top
        kLowCut = 6,    // R2 white: high-pass in the loop, 20 Hz .. 1 kHz
        kHold = 7       // R2 orange: off / on
    };

    // What publish() puts in LiveState::v. The scope is the last 128 control periods of
    // output (one mono sample every 16 frames, oldest first): about 43 ms.
    enum Live : int {
        kLiveTime = 0,      // the delay time now, on the time control's 0..1 scale (it glides)
        kLiveFeedback = 1,  // 0..1
        kLiveWow = 2,       // phase of the wow, 0..1
        kLiveLoop = 3       // level of what is coming off the tape, 0..1
    };

    Cove();
    static const ModuleInfo& moduleInfo();

    const ModuleInfo& info() const override;
    void prepare(double sampleRate) override;
    void reset() override;
    void setParam(int index, float value) override;
    void process(float* left, float* right, int frames, const HostClock& clock) override;
    void publish(LiveState& out) const override;

private:
    static constexpr int kPeriod = 16;

    void controlTick(const HostClock& clock, bool snap);
    void run(float* left, float* right, int n, float& peak);
    bool asleep() const { return quietRun_ >= quietNeed_; }

    float sampleRate_ = (float)kSampleRate;
    float target_[kParamsPerModule];
    float smooth_[kParamsPerModule];
    int untilTick_ = 0;
    int quietRun_ = 0;   // frames in a row with silent input and nothing audible on the tape
    int quietNeed_ = 0;  // that many means the whole tape is blank: sleep

    DelayLine line_[2];
    OnePole lowpass_[2], highpass_[2];

    float delay_[2] = {0.f, 0.f};        // read position now, in samples behind the write head
    float delayTarget_[2] = {0.f, 0.f};  // where it is sliding to
    float wobble_[2] = {0.f, 0.f};       // wow and flutter offset, samples
    float wobbleStep_[2] = {0.f, 0.f};
    float wowPhase_ = 0.f, driftPhase_ = 0.f, flutterPhase_ = 0.f;

    float feedback_ = 0.f, feedbackStep_ = 0.f;
    float dry_ = 1.f, dryStep_ = 0.f;
    float wet_ = 0.f, wetStep_ = 0.f;
    float cross_ = 0.f, crossStep_ = 0.f;
    float saturation_ = 1.f, saturationInv_ = 1.f;

    bool hold_ = false;
    float holdMix_ = 0.f;                // 0 = recording, 1 = repeating
    int holdLength_[2] = {4, 4};

    float glideCoef_ = 0.f, paramCoef_ = 1.f, loopDecay_ = 0.999f;
    float loopLevel_ = 0.f, peak_ = 0.f, lastOut_ = 0.f;
    float scope_[128];
    uint32_t scopePos_ = 0;
};

}  // namespace nr
