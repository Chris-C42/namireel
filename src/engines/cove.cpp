// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/cove.h"

#include <cmath>
#include <initializer_list>

#include "dsp/fastmath.h"

namespace nr {

namespace {

constexpr const char* kSyncLabels[7] = {"free", "1/16", "1/8", "1/8.", "1/4", "1/4.", "1/2"};
constexpr const char* kHoldLabels[2] = {"off", "on"};
// Delay length in beats for each sync position (0 = free).
constexpr float kSyncBeats[7] = {0.f, 0.25f, 0.5f, 0.75f, 1.f, 1.5f, 2.f};

constexpr float kMinSec = 0.02f;       // the time control's range
constexpr float kMaxKnobSec = 1.5f;
constexpr float kMaxSec = 2.6f;        // the longest synced delay; longer ones are halved to fit
constexpr float kMaxFeedback = 1.08f;  // loop gain at the top of the feedback control

constexpr PageInfo kCovePages[1] = {
    {"echo",
     {param("time", "time", 0.68f, kMinSec * 1000.f, kMaxKnobSec * 1000.f, "ms", ParamCurve::Exp),
      param("feedback", "feedback", 0.45f, 0.f, kMaxFeedback * 100.f, "%"),
      param("age", "age", 0.35f, 0.f, 100.f, "%"),
      param("mix", "mix", 0.35f, 0.f, 100.f, "%")},
     {selector("sync", "sync", 7, 0, kSyncLabels),
      param("spread", "spread", 0.25f, 0.f, 100.f, "%"),
      param("lowcut", "low cut", 0.38f, 20.f, 1000.f, "hz", ParamCurve::Exp),
      selector("hold", "hold", 2, 0, kHoldLabels)}}};

constexpr ModuleInfo kCoveInfo = {"nami.cove", "Cove", ModuleKind::Effect, 1, kCovePages,
                                  "Tape echo. Says it again, slightly worse."};

// Moving the head. The read position closes on its target like a one-pole, but no faster
// than these rates (in samples of delay per sample): falling back at most 0.9, so the tape
// never stops or runs backwards, and catching up at most 2, three times normal speed.
constexpr float kGlideSec = 0.1f;
constexpr float kMaxGrow = 0.9f;
constexpr float kMaxShrink = 2.f;
constexpr float kMinStep = 0.01f;  // keeps the last stretch moving until it lands exactly

// Age.
constexpr float kWowHz = 0.61f, kDriftHz = 0.27f, kFlutterHz = 7.3f;
constexpr float kWowSec = 0.0023f;        // peak wow offset at full age: about 15 cents of pitch
constexpr float kFlutterSec = 0.000075f;  // peak flutter offset: about 6 cents
constexpr float kWobbleFullAtSec = 0.25f; // shorter delays wobble in proportion
constexpr float kFreshToneHz = 12000.f, kWornToneHz = 1800.f;
constexpr float kFreshSaturation = 0.8f, kWornSaturation = 2.5f;

constexpr float kSpreadTime = 0.012f;      // the right channel runs up to 1.2% longer
constexpr float kHoldFade = 1.f / 256.f;   // per-sample crossfade into and out of hold
constexpr float kTimeOctaves = 6.228819f;  // log2(1.5 / 0.02): the time control's span
constexpr float kQuiet = 1e-7f;            // -140 dB: below this the tape counts as blank

inline float slide(float now, float target, float coef) {
    const float diff = target - now;
    if (diff > kMinStep) {
        float step = diff * coef;
        if (step < kMinStep) step = kMinStep;
        if (step > kMaxGrow) step = kMaxGrow;
        return now + step;
    }
    if (diff < -kMinStep) {
        float step = diff * coef;
        if (step > -kMinStep) step = -kMinStep;
        if (step < -kMaxShrink) step = -kMaxShrink;
        return now + step;
    }
    return target;
}

inline void rampTo(float& value, float& step, float target, bool snap, int period) {
    if (snap) {
        value = target;
        step = 0.f;
    } else {
        step = (target - value) / (float)period;
    }
}

inline float wrap01(float x) { return x >= 1.f ? x - 1.f : x; }

}  // namespace

const ModuleInfo& Cove::moduleInfo() { return kCoveInfo; }
const ModuleInfo& Cove::info() const { return kCoveInfo; }

Cove::Cove() {
    for (int i = 0; i < kParamsPerModule; ++i) {
        const ParamInfo* p = paramAt(kCoveInfo, i);
        target_[i] = smooth_[i] = p ? p->def : 0.f;
    }
    for (float& s : scope_) s = 0.f;
    prepare(kSampleRate);
}

void Cove::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 1000.0 ? (float)sampleRate : (float)kSampleRate;
    const int maxDelay = (int)(kMaxSec * (1.f + kSpreadTime) * sampleRate_) + 512;
    line_[0].prepare(maxDelay);
    line_[1].prepare(maxDelay);
    quietNeed_ = line_[0].size();
    glideCoef_ = 1.f - std::exp(-1.f / (kGlideSec * sampleRate_));
    paramCoef_ = 1.f - std::exp(-(float)kPeriod / (0.02f * sampleRate_));
    loopDecay_ = std::exp(-1.f / (0.15f * sampleRate_));
    reset();
}

void Cove::reset() {
    for (int ch = 0; ch < 2; ++ch) {
        line_[ch].clear();
        lowpass_[ch].reset();
        highpass_[ch].reset();
        wobble_[ch] = wobbleStep_[ch] = 0.f;
    }
    wowPhase_ = driftPhase_ = flutterPhase_ = 0.f;
    hold_ = false;
    holdMix_ = 0.f;
    loopLevel_ = peak_ = lastOut_ = 0.f;
    for (float& s : scope_) s = 0.f;
    scopePos_ = 0;
    untilTick_ = 0;
    quietRun_ = quietNeed_;  // a blank tape: asleep until something arrives
}

void Cove::setParam(int index, float value) {
    if (index < 0 || index >= kParamsPerModule) return;
    if (!(value >= 0.f)) value = 0.f;  // also catches NaN
    if (value > 1.f) value = 1.f;
    target_[index] = value;
}

void Cove::controlTick(const HostClock& clock, bool snap) {
    const float sr = sampleRate_;
    if (snap) {
        for (int i = 0; i < kParamsPerModule; ++i) smooth_[i] = target_[i];
    } else {
        for (int i : {(int)kFeedback, (int)kAge, (int)kMix, (int)kSpread, (int)kLowCut}) {
            const float d = target_[i] - smooth_[i];
            if (std::fabs(d) < 1e-5f) smooth_[i] = target_[i];
            else smooth_[i] += d * paramCoef_;
        }
    }
    const float spread = smooth_[kSpread];
    const float age = smooth_[kAge];

    // Delay time: the control, or a note length at the host's tempo.
    const int sync = stepOf(target_[kSync], 7);
    float seconds;
    if (sync == 0) {
        seconds = expMap(kMinSec, kMaxKnobSec, target_[kTime]);
    } else {
        float bpm = (float)clock.bpm;
        if (!(bpm >= 20.f)) bpm = 20.f;
        if (bpm > 400.f) bpm = 400.f;
        seconds = kSyncBeats[sync] * 60.f / bpm;
        while (seconds > kMaxSec) seconds *= 0.5f;
        if (seconds < kMinSec) seconds = kMinSec;
    }
    const float longest = (float)line_[0].maxDelay() - 400.f;  // room for the wobble
    delayTarget_[0] = clamp(seconds * sr, 64.f, longest);
    delayTarget_[1] = clamp(seconds * sr * (1.f + kSpreadTime * spread), 64.f, longest);
    if (snap) {
        delay_[0] = delayTarget_[0];
        delay_[1] = delayTarget_[1];
    }

    // Age: duller, more driven, less steady.
    const float toneHz = expMap(kFreshToneHz, kWornToneHz, age);
    const float lowCutHz = expMap(kCovePages[0].alt[2].lo, kCovePages[0].alt[2].hi, smooth_[kLowCut]);
    for (int ch = 0; ch < 2; ++ch) {
        lowpass_[ch].setCutoff(toneHz, sr);
        highpass_[ch].setCutoff(lowCutHz, sr);
    }
    saturation_ = lerp(kFreshSaturation, kWornSaturation, age);
    saturationInv_ = 1.f / saturation_;

    const float tick = (float)kPeriod / sr;
    wowPhase_ = wrap01(wowPhase_ + kWowHz * tick);
    driftPhase_ = wrap01(driftPhase_ + kDriftHz * tick);
    flutterPhase_ = wrap01(flutterPhase_ + kFlutterHz * tick);
    float reach = delay_[0] / (kWobbleFullAtSec * sr);
    if (reach > 1.f) reach = 1.f;
    const float depth = age * std::sqrt(age) * reach * sr;
    for (int ch = 0; ch < 2; ++ch) {
        // With spread the right channel wobbles up to a quarter cycle behind the left.
        const float offset = ch == 0 ? 0.f : 0.25f * spread;
        const float wow = fastSinTurns(wowPhase_ + offset) + 0.4f * fastSinTurns(driftPhase_ + offset);
        const float flutter = fastSinTurns(flutterPhase_ + offset);
        rampTo(wobble_[ch], wobbleStep_[ch], depth * (kWowSec * wow + kFlutterSec * flutter), snap, kPeriod);
    }

    // Hold: remember how long the loop is at the moment it is frozen.
    const bool hold = stepOf(target_[kHold], 2) == 1;
    if (hold != hold_) {
        hold_ = hold;
        if (hold)
            for (int ch = 0; ch < 2; ++ch) holdLength_[ch] = clamp((int)(delay_[ch] + 0.5f), 4, line_[ch].maxDelay());
    }
    // Asleep there is no splice to hide, so the hold is fully on or off at once. Otherwise
    // the first sound after a silence would leak onto a held (blank) tape during the fade.
    if (snap) holdMix_ = hold_ ? 1.f : 0.f;

    const float mix = smooth_[kMix];
    float dry = fastSin01(0.25f - 0.25f * mix);  // cos(mix * pi / 2)
    if (dry > 1.f) dry = 1.f;                    // so that mix = 0 passes the input untouched
    rampTo(feedback_, feedbackStep_, kMaxFeedback * smooth_[kFeedback], snap, kPeriod);
    rampTo(dry_, dryStep_, dry, snap, kPeriod);
    rampTo(wet_, wetStep_, fastSin01(0.25f * mix), snap, kPeriod);
    rampTo(cross_, crossStep_, spread * spread, snap, kPeriod);

    scope_[scopePos_ & 127u] = lastOut_;
    ++scopePos_;
}

void Cove::run(float* left, float* right, int n, float& peak) {
    DelayLine& lineL = line_[0];
    DelayLine& lineR = line_[1];
    // Copies, so the compiler can keep the state in registers.
    OnePole lpL = lowpass_[0], lpR = lowpass_[1], hpL = highpass_[0], hpR = highpass_[1];
    float dL = delay_[0], dR = delay_[1];
    const float tL = delayTarget_[0], tR = delayTarget_[1];
    float wobL = wobble_[0], wobR = wobble_[1];
    const float wobStepL = wobbleStep_[0], wobStepR = wobbleStep_[1];
    float fb = feedback_, dry = dry_, wet = wet_, cross = cross_;
    const float fbStep = feedbackStep_, dryStep = dryStep_, wetStep = wetStep_, crossStep = crossStep_;
    float holdMix = holdMix_, loop = loopLevel_, last = lastOut_;
    const float holdStep = hold_ ? kHoldFade : -kHoldFade;
    const int holdL = holdLength_[0], holdR = holdLength_[1];
    const float sat = saturation_, satInv = saturationInv_;
    const float glide = glideCoef_, loopDecay = loopDecay_;
    int quiet = quietRun_;
    const int quietNeed = quietNeed_;

    for (int i = 0; i < n; ++i) {
        if (quiet >= quietNeed) {
            // Asleep: the tape is blank, so silence in is silence out. Skip ahead to the
            // first sample that is not zero (the buffers are processed in place, so the
            // zeros are already where the output goes).
            while (i < n && left[i] == 0.f && right[i] == 0.f) ++i;
            loop = last = 0.f;
            if (i == n) break;
            quiet = 0;
        }

        dL = slide(dL, tL, glide);
        dR = slide(dR, tR, glide);
        wobL += wobStepL;
        wobR += wobStepR;
        fb += fbStep;
        dry += dryStep;
        wet += wetStep;
        cross += crossStep;
        holdMix = clamp(holdMix + holdStep, 0.f, 1.f);

        // Playback: read the tape, then the tone of the playback path.
        float wl = lineL.read(dL + wobL), wr = lineR.read(dR + wobR);
        wl = hpL.highpass(lpL.lowpass(wl));
        wr = hpR.highpass(lpR.lowpass(wr));

        // Record: input plus feedback, through the clipper. Spread moves the input to the
        // left loop and swaps the feedback between the loops, which at full is ping-pong.
        const float inL = left[i], inR = right[i];
        const float xl = inL + cross * (0.70710678f * (inL + inR) - inL);
        const float xr = inR - cross * inR;
        const float fl = wl + cross * (wr - wl), fr = wr + cross * (wl - wr);
        float recL = softClip((xl + fl * fb) * sat) * satInv;
        float recR = softClip((xr + fr * fb) * sat) * satInv;
        if (holdMix > 0.f) {
            // Held: write back what was recorded one loop ago, untouched (a short crossfade
            // on the way in and out hides the splice). Fully held, the input and the
            // feedback path have no part in what is written, so the loop cannot wear.
            const float heldL = lineL.readInt(holdL), heldR = lineR.readInt(holdR);
            if (holdMix >= 1.f) {
                recL = heldL;
                recR = heldR;
            } else {
                recL += holdMix * (heldL - recL);
                recR += holdMix * (heldR - recR);
            }
        }
        // Nothing that is not a number goes onto the tape, where it would circulate for good.
        if (!(recL == recL)) recL = 0.f;
        if (!(recR == recR)) recR = 0.f;
        lineL.write(recL);
        lineR.write(recR);

        const float outL = inL * dry + wl * wet, outR = inR * dry + wr * wet;
        left[i] = outL;
        right[i] = outR;

        const float al = std::fabs(wl), ar = std::fabs(wr);
        const float a = al > ar ? al : ar;
        loop = a > loop ? a : loop * loopDecay;
        const float ol = std::fabs(outL), orr = std::fabs(outR);
        if (ol > peak) peak = ol;
        if (orr > peak) peak = orr;
        last = 0.5f * (outL + outR);

        // Count towards sleep while the input is silent and nothing audible is being read
        // or written. A full pass of the tape like that means the whole tape is blank.
        const bool blank = inL == 0.f && inR == 0.f && a < kQuiet && std::fabs(recL) < kQuiet && std::fabs(recR) < kQuiet;
        quiet = blank ? quiet + 1 : 0;
    }

    lowpass_[0] = lpL;
    lowpass_[1] = lpR;
    highpass_[0] = hpL;
    highpass_[1] = hpR;
    delay_[0] = dL;
    delay_[1] = dR;
    wobble_[0] = wobL;
    wobble_[1] = wobR;
    feedback_ = fb;
    dry_ = dry;
    wet_ = wet;
    cross_ = cross;
    holdMix_ = holdMix;
    loopLevel_ = loop;
    lastOut_ = last;
    quietRun_ = quiet;
}

void Cove::process(float* left, float* right, int frames, const HostClock& clock) {
    float peak = 0.f;
    int pos = 0;
    while (pos < frames) {
        if (untilTick_ <= 0) {
            // Asleep, nothing can be heard changing, so controls jump instead of gliding.
            controlTick(clock, asleep());
            untilTick_ = kPeriod;
        }
        const int n = frames - pos < untilTick_ ? frames - pos : untilTick_;
        run(left + pos, right + pos, n, peak);
        pos += n;
        untilTick_ -= n;
    }
    peak_ = peak;
}

void Cove::publish(LiveState& out) const {
    out.v[kLiveTime] = clamp(fastLog2(delay_[0] / (kMinSec * sampleRate_)) * (1.f / kTimeOctaves), 0.f, 1.f);
    out.v[kLiveFeedback] = smooth_[kFeedback];
    out.v[kLiveWow] = wowPhase_;
    out.v[kLiveLoop] = loopLevel_ < 1.f ? loopLevel_ : 1.f;
    for (int k = 0; k < 128; ++k) out.scope[k] = clamp(scope_[(scopePos_ + (uint32_t)k) & 127u], -1.f, 1.f);
    out.level = peak_ < 1.f ? peak_ : 1.f;
    out.voices = 0;
    out.lastNote = 0;
}

}  // namespace nr
