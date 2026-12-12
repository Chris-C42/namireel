// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/fx/swell.h"

#include <cmath>

#include "dsp/fastmath.h"

namespace nr {

namespace {

using fx::kPeriod;
using fx::kQuiet;

constexpr const char* kKindLabels[4] = {"chorus", "ensemble", "phaser", "flanger"};
constexpr const char* kSyncLabels[4] = {"free", "1 bar", "2 bars", "4 bars"};
constexpr float kSyncBeats[4] = {0.f, 4.f, 8.f, 16.f};  // beats per LFO cycle (4/4)

constexpr float kMinRate = 0.03f, kMaxRate = 10.f;

constexpr PageInfo kPages[1] = {
    {"swell",
     {param("rate", "rate", 0.5f, kMinRate, kMaxRate, "hz", ParamCurve::Exp),
      param("depth", "depth", 0.5f, 0.f, 100.f, "%"),
      param("colour", "colour", 0.25f, 0.f, 100.f, "%"),
      param("mix", "mix", 0.5f, 0.f, 100.f, "%")},
     {selector("kind", "kind", 4, 0, kKindLabels),
      param("spread", "spread", 0.5f, 0.f, 100.f, "%"),
      selector("sync", "sync", 4, 0, kSyncLabels),
      param("stages", "stages", 0.4f, 0.f, 100.f, "%")}}};

constexpr ModuleInfo kInfo = {"nami.swell", "Swell", ModuleKind::Effect, 1, kPages,
                              "Chorus and phaser. The same note, from several places at once."};

constexpr int kControls = 8;
constexpr float kKindFadeTicks = 90.f;   // 30 ms
constexpr float kStageFadeTicks = 90.f;  // 30 ms
constexpr float kEnsembleGain = 0.57735027f;
constexpr float kMaxLineMs = 50.f;
constexpr int kAheadMin = kPeriod + 2;  // taps at least this long can be read a chunk ahead

inline float toward(float now, float want, float step) {
    if (now < want) return now + step < want ? now + step : want;
    if (now > want) return now - step > want ? now - step : want;
    return want;
}

inline bool active(const fx::Ramp& r) { return r.value > 0.f || r.target > 0.f; }

// The feedback clip: a cubic, x - x^3 / 15.1875 up to |x| = 2.25 and flat beyond, so slope 1
// at zero and never past +-1.5. No division, which keeps it short in a feedback loop.
inline float fbClip(float x) {
    x = fx::clampSym(x, 2.25f);
    return x - 0.0658436f * x * x * x;
}

}  // namespace

const ModuleInfo& Swell::moduleInfo() { return kInfo; }
const ModuleInfo& Swell::info() const { return kInfo; }

Swell::Swell() {
    ctl_.init(kInfo);
    scope_.clear();
    prepare(kSampleRate);
}

void Swell::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 1000.0 ? (float)sampleRate : (float)kSampleRate;
    const int maxLine = (int)(kMaxLineMs * 0.001f * sampleRate_) + 2 * kPeriod;
    line_[0].prepare(maxLine);
    line_[1].prepare(maxLine);
    quietNeed_ = line_[0].size();
    paramCoef_ = 1.f - std::exp(-(float)kPeriod / (0.02f * sampleRate_));
    reset();
}

void Swell::reset() {
    line_[0].clear(0);
    line_[1].clear(613);  // apart in the cache
    for (int ch = 0; ch < 2; ++ch) {
        tone_[ch].clear();
        for (float& s : apS_[ch]) s = 0.f;
        apOut_[ch][0] = apOut_[ch][1] = apOut_[ch][2] = 0.f;
    }
    const int kind = stepOf(ctl_.target[kKind], 4);
    for (int k = 0; k < 4; ++k) kindW_[k] = k == kind ? 1.f : 0.f;
    for (bool& on : kindOn_) on = false;
    phase_ = vibPhase_ = 0.f;
    lastMix_ = lastRate_ = lastStages_ = lastColour_ = lastDark_ = -1.f;
    lastSync_ = -1;
    frames_ = 0;
    scope_.clear();
    peak_ = 0.f;
    untilTick_ = 0;
    quietRun_ = quietNeed_;
    sleeping_ = true;
    through_ = delayOn_ = phaserOn_ = false;
}

void Swell::setParam(int index, float value) { ctl_.set(index, value); }

void Swell::controlTick(const HostClock& clock, int offset, bool snap) {
    ctl_.tick(paramCoef_, snap, kControls);
    const float* s = ctl_.smooth;
    const float sr = sampleRate_, msr = 0.001f * sr;

    const int kind = stepOf(ctl_.target[kKind], 4);
    bool wake[4];
    for (int k = 0; k < 4; ++k) {
        const float want = k == kind ? 1.f : 0.f;
        kindW_[k] = snap ? want : toward(kindW_[k], want, 1.f / kKindFadeTicks);
        weight_[k].to(kindW_[k], snap);
        // A kind that has been silent starts its taps where they belong, not where it left them.
        const bool on = active(weight_[k]);
        wake[k] = snap || (on && !kindOn_[k]);
        kindOn_[k] = on;
    }

    // The LFO: free, or so many bars a cycle.
    const int sync = stepOf(ctl_.target[kSync], 4);
    if (sync) {
        rateHz_ = fx::safeBpm(clock.bpm) / (60.f * kSyncBeats[sync]);
    } else if (s[kRate] != lastRate_ || lastSync_ != 0) {
        rateHz_ = expMap(kMinRate, kMaxRate, s[kRate]);
    }
    lastRate_ = s[kRate];
    lastSync_ = sync;
    phase_ = fx::chasePhase(phase_, rateHz_ * (float)kPeriod / sr, sync != 0 && clock.playing, fx::beatAt(clock, offset, sr),
                            (double)kSyncBeats[sync > 0 ? sync : 1], 0.003f);
    const float rate2 = clamp(rateHz_ * 8.f, 3.f, 8.f);
    vibPhase_ = fx::wrap01(vibPhase_ + rate2 * (float)kPeriod / sr);
    const float ph[2] = {phase_, fx::wrap01(phase_ + 0.5f * s[kSpread])};
    const float sn[2] = {fastSin01(ph[0]), fastSin01(ph[1])};
    modL_ = 0.5f * (sn[0] + 1.f);
    modR_ = 0.5f * (sn[1] + 1.f);

    const float depth = s[kDepth], colour = s[kColour], st = s[kStages];
    if (st != lastStages_) {
        lastStages_ = st;
        baseC_ = expMap(5.f, 30.f, st) * msr;
        baseE_ = expMap(6.f, 24.f, st) * msr;
        baseF_ = expMap(0.3f, 6.f, st) * msr;
    }

    // Delay kinds: where each tap sits now. The sweep's size is held under a pitch wobble.
    if (kindOn_[kChorus]) {
        const float amp = depth * std::fmin(0.45f * baseC_, 0.016f * sr / (kTwoPi * rateHz_));
        for (int ch = 0; ch < 2; ++ch) tap_[ch][0].to(baseC_ + amp * sn[ch], wake[kChorus]);
    }
    if (kindOn_[kEnsemble]) {
        const float amp = depth * std::fmin(0.4f * baseE_, 0.012f * sr / (kTwoPi * rateHz_));
        const float ampV = depth * std::fmin(0.3f * msr, 0.004f * sr / (kTwoPi * rate2));
        // Three voices a third of a turn apart: sin(p + 1/3) and sin(p + 2/3) from sin p and
        // cos p, so two sines a side instead of three.
        const float c120 = -0.5f, s120 = 0.8660254f;
        const float vibPh[2] = {vibPhase_, fx::wrap01(vibPhase_ + 0.5f)};
        for (int ch = 0; ch < 2; ++ch) {
            const float ss = sn[ch], sc = fastSin01(fx::wrap01(ph[ch] + 0.25f));
            const float fs = fastSin01(vibPh[ch]), fc = fastSin01(fx::wrap01(vibPh[ch] + 0.25f));
            const float slow[3] = {ss, c120 * ss + s120 * sc, c120 * ss - s120 * sc};
            const float fast[3] = {fs, c120 * fs + s120 * fc, c120 * fs - s120 * fc};
            for (int v = 0; v < 3; ++v) tap_[ch][1 + v].to(baseE_ + amp * slow[v] + ampV * fast[v], wake[kEnsemble]);
        }
    }
    if (kindOn_[kFlanger])
        for (int ch = 0; ch < 2; ++ch) tap_[ch][4].to(baseF_ * fastExp2(depth * 2.5f * sn[ch]), wake[kFlanger]);
    if (kindOn_[kPhaser])
        for (int ch = 0; ch < 2; ++ch)
            coef_[ch].to(fx::allpassCoef(650.f * fastExp2(depth * 2.6f * sn[ch]), sr), wake[kPhaser]);

    // Phaser stages: cross-fade to a new tap once any fade under way has finished.
    const int stages = 2 + 2 * (int)(st * 5.f + 0.5f);
    if (snap) {
        tapFrom_ = tapTo_ = stages;
        phFade_.snap(1.f);
    } else if (phFade_.target >= 1.f) {
        if (stages != tapTo_) {
            // The old tap at full is the new fade's starting point, so nothing jumps. Stages
            // that have not been running start from rest.
            const int ran = tapFrom_ > tapTo_ ? tapFrom_ : tapTo_;
            for (int ch = 0; ch < 2; ++ch)
                for (int k = ran; k < stages; ++k) apS_[ch][k] = 0.f;
            tapFrom_ = tapTo_;
            tapTo_ = stages;
            phFade_.snap(0.f);
            phFade_.to(1.f / kStageFadeTicks, false);
        } else {
            phFade_.to(1.f, false);  // still at 1 while nothing changes
            if (phFade_.still()) tapFrom_ = tapTo_;  // the fade is over: only one tap is heard
        }
    } else {
        phFade_.to(std::fmin(1.f, phFade_.target + 1.f / kStageFadeTicks), false);
    }

    // Colour: feedback for each kind, the wet path's tone for chorus and ensemble.
    const float c2 = colour * colour;
    const float fbDelay = kindW_[kChorus] * 0.5f * c2 + kindW_[kEnsemble] * 0.35f * c2 + kindW_[kFlanger] * 0.9f * colour;
    const float fbPhaser = 0.8f * colour;
    feedback_.to(fbDelay, snap);
    delayTrim_.to(1.f - 0.5f * fbDelay, snap);
    phFeedback_.to(fbPhaser, snap);
    phTrim_.to(1.f - 0.4f * fbPhaser, snap);
    const float dark = kindW_[kChorus] + kindW_[kEnsemble];
    if (colour != lastColour_ || dark != lastDark_ || snap) {
        lastColour_ = colour;
        lastDark_ = dark;
        const float toneHz = dark * expMap(16000.f, 4500.f, colour) + (1.f - dark) * 16000.f;
        for (int ch = 0; ch < 2; ++ch) tone_[ch].setCutoff(toneHz, sr);
    }

    if (s[kMix] != lastMix_) {
        lastMix_ = s[kMix];
        fx::mixGains(s[kMix], mixDry_, mixWet_);
    }
    dry_.to(mixDry_, snap);
    wet_.to(mixWet_, snap);
    through_ = dry_.value == 1.f && dry_.step == 0.f && wet_.value == 0.f && wet_.step == 0.f;

    delayOn_ = active(weight_[kChorus]) || active(weight_[kEnsemble]) || active(weight_[kFlanger]);
    const bool phaser = active(weight_[kPhaser]);
    if (!phaser && phaserOn_) {
        // Faded out: start clean next time.
        for (int ch = 0; ch < 2; ++ch) {
            for (float& v : apS_[ch]) v = 0.f;
            apOut_[ch][0] = apOut_[ch][1] = apOut_[ch][2] = 0.f;
        }
    }
    phaserOn_ = phaser;
}

void Swell::run(float* left, float* right, int n, int first, float& peak) {
    if (sleeping_) {
        int k = 0;
        while (k < n && left[k] == 0.f && right[k] == 0.f) ++k;
        frames_ += (uint32_t)k;
        if (k == n) return;
        sleeping_ = false;
        quietRun_ = 0;
        left += k;
        right += k;
        n -= k;
        first += k;
    }
    if (n == kPeriod) chunk<true>(left, right, n, first, peak);
    else chunk<false>(left, right, n, first, peak);
}

template <bool kFull>
void Swell::chunk(float* left, float* right, int n, int first, float& peak) {
    const int N = kFull ? kPeriod : n;
    float kf[kPeriod];
    fx::periodFrames(kf, first, N);
    float* io[2] = {left, right};

    float dWet[2][kPeriod], pWet[2][kPeriod], lineMax[kPeriod];  // lineMax: how much went into the lines
    for (int t = 0; t < N; ++t) lineMax[t] = 0.f;

    // ---- the delay kinds ----
    if (delayOn_) {
        // Which taps sound, with what weight; whether all of them are long enough to read
        // the whole chunk before writing it.
        int taps[5], count = 0;
        float gain[5];
        const int kindOf[5] = {kChorus, kEnsemble, kEnsemble, kEnsemble, kFlanger};
        const float voiceGain[5] = {1.f, kEnsembleGain, kEnsembleGain, kEnsembleGain, 1.f};
        bool ahead = true;
        for (int v = 0; v < 5; ++v) {
            if (!active(weight_[kindOf[v]])) continue;
            taps[count] = v;
            gain[count] = voiceGain[v];
            ++count;
            for (int ch = 0; ch < 2; ++ch) {
                const fx::Ramp& r = tap_[ch][v];
                if (r.value < (float)kAheadMin || r.target < (float)kAheadMin) ahead = false;
            }
        }
        float w[5][kPeriod];
        for (int i = 0; i < count; ++i)
            for (int t = 0; t < N; ++t) w[i][t] = gain[i] * weight_[kindOf[taps[i]]].at(kf[t]);
        float fb[kPeriod];
        for (int t = 0; t < N; ++t) fb[t] = feedback_.at(kf[t]);

        if (ahead) {
            float sum[2][kPeriod];
            for (int ch = 0; ch < 2; ++ch) {
                float tmp[kPeriod], pos[kPeriod];
                for (int t = 0; t < N; ++t) sum[ch][t] = 0.f;
                for (int i = 0; i < count; ++i) {
                    const fx::Ramp& r = tap_[ch][taps[i]];
                    for (int t = 0; t < N; ++t) pos[t] = r.at(kf[t]);
                    line_[ch].hermiteRun<kFull ? kPeriod : 0>(pos, N, tmp);
                    for (int t = 0; t < N; ++t) sum[ch][t] += w[i][t] * tmp[t];
                }
            }
            fx::OnePoleDf lpL = tone_[0], lpR = tone_[1];
            for (int t = 0; t < N; ++t) {
                dWet[0][t] = lpL.lowpass(sum[0][t]);
                dWet[1][t] = lpR.lowpass(sum[1][t]);
            }
            tone_[0] = lpL;
            tone_[1] = lpR;
            for (int ch = 0; ch < 2; ++ch) {
                const float* x = io[ch];
                float wr[kPeriod];
                for (int t = 0; t < N; ++t) {
                    wr[t] = x[t] + fb[t] * fbClip(dWet[ch][t]);
                    lineMax[t] += std::fabs(wr[t]);
                }
                line_[ch].writeBlock(wr, N);
            }
        } else {
            // Short taps (the flanger): read, filter, and write one frame at a time.
            fx::OnePoleDf lpL = tone_[0], lpR = tone_[1];
            for (int t = 0; t < N; ++t) {
                float sL = 0.f, sR = 0.f;
                for (int i = 0; i < count; ++i) {
                    sL += w[i][t] * line_[0].readHermite(tap_[0][taps[i]].at(kf[t]));
                    sR += w[i][t] * line_[1].readHermite(tap_[1][taps[i]].at(kf[t]));
                }
                const float yL = lpL.lowpass(sL), yR = lpR.lowpass(sR);
                dWet[0][t] = yL;
                dWet[1][t] = yR;
                const float wL = left[t] + fb[t] * fbClip(yL), wR = right[t] + fb[t] * fbClip(yR);
                line_[0].write(wL);
                line_[1].write(wR);
                lineMax[t] = std::fabs(wL) + std::fabs(wR);
            }
            tone_[0] = lpL;
            tone_[1] = lpR;
        }
    } else {
        // Keep the lines filled with the input, so a delay kind starts from what is playing.
        line_[0].writeBlock(left, N);
        line_[1].writeBlock(right, N);
        for (int t = 0; t < N; ++t) {
            dWet[0][t] = dWet[1][t] = 0.f;
            lineMax[t] = std::fabs(left[t]) + std::fabs(right[t]);
        }
    }

    // ---- the phaser ----
    if (phaserOn_) {
        // Left and right ride in the two lanes of one vector through every stage.
        fx::Lanes s[kStageCount];
        for (int k = 0; k < kStageCount; ++k) s[k] = fx::lanes(apS_[0][k], apS_[1][k]);
        // The last three outputs, newest first: the feedback is taken three samples back.
        float hL[3] = {apOut_[0][0], apOut_[0][1], apOut_[0][2]};
        float hR[3] = {apOut_[1][0], apOut_[1][1], apOut_[1][2]};
        // Only the stages that are heard run: up to the shorter tap, then on to the longer.
        // (The ones beyond keep their old state; a later, longer setting starts them from rest
        // under its cross-fade.)
        const int lo = tapFrom_ < tapTo_ ? tapFrom_ : tapTo_, hi = tapFrom_ < tapTo_ ? tapTo_ : tapFrom_;
        const bool fromIsLo = tapFrom_ <= tapTo_;
        int t = 0;
        // Three frames at a time. None of them waits for another's output (each takes its
        // feedback from three samples back), so the second runs one stage behind the first
        // through the chain and the third one behind the second (each stage needs its own
        // state as the frame before left it). The numbers are the same as one at a time.
        for (; t + 2 < N; t += 3) {
            const fx::Lanes a = fx::lanes(coef_[0].at(kf[t]), coef_[1].at(kf[t]));
            const fx::Lanes b = fx::lanes(coef_[0].at(kf[t + 1]), coef_[1].at(kf[t + 1]));
            const fx::Lanes c = fx::lanes(coef_[0].at(kf[t + 2]), coef_[1].at(kf[t + 2]));
            const float fu = phFeedback_.at(kf[t]), fv = phFeedback_.at(kf[t + 1]), fw = phFeedback_.at(kf[t + 2]);
            fx::Lanes u = fx::lanes(left[t] + fu * fbClip(hL[2]), right[t] + fu * fbClip(hR[2]));
            fx::Lanes v = fx::lanes(left[t + 1] + fv * fbClip(hL[1]), right[t + 1] + fv * fbClip(hR[1]));
            fx::Lanes w = fx::lanes(left[t + 2] + fw * fbClip(hL[0]), right[t + 2] + fw * fbClip(hR[0]));
            fx::Lanes loU = u, loV = v, loW = w;
            for (int k = 0; k < hi; ++k) {
                if (k == lo) {
                    loU = u;
                    loV = v;
                    loW = w;
                }
                const fx::Lanes yu = a * u + s[k];
                const fx::Lanes mu = u - a * yu;
                const fx::Lanes yv = b * v + mu;
                const fx::Lanes mv = v - b * yv;
                const fx::Lanes yw = c * w + mv;
                s[k] = w - c * yw;
                u = yu;
                v = yv;
                w = yw;
            }
            if (lo == hi) {
                loU = u;
                loV = v;
                loW = w;
            }
            const fx::Lanes fromU = fromIsLo ? loU : u, toU = fromIsLo ? u : loU;
            const fx::Lanes fromV = fromIsLo ? loV : v, toV = fromIsLo ? v : loV;
            const fx::Lanes fromW = fromIsLo ? loW : w, toW = fromIsLo ? w : loW;
            const fx::Lanes outU = fromU + fx::lanes(phFade_.at(kf[t])) * (toU - fromU);
            const fx::Lanes outV = fromV + fx::lanes(phFade_.at(kf[t + 1])) * (toV - fromV);
            const fx::Lanes outW = fromW + fx::lanes(phFade_.at(kf[t + 2])) * (toW - fromW);
            pWet[0][t] = hL[2] = outU[0];
            pWet[1][t] = hR[2] = outU[1];
            pWet[0][t + 1] = hL[1] = outV[0];
            pWet[1][t + 1] = hR[1] = outV[1];
            pWet[0][t + 2] = hL[0] = outW[0];
            pWet[1][t + 2] = hR[0] = outW[1];
        }
        for (; t < N; ++t) {
            const fx::Lanes a = fx::lanes(coef_[0].at(kf[t]), coef_[1].at(kf[t]));
            const float fu = phFeedback_.at(kf[t]);
            fx::Lanes u = fx::lanes(left[t] + fu * fbClip(hL[2]), right[t] + fu * fbClip(hR[2]));
            fx::Lanes loU = u;
            for (int k = 0; k < hi; ++k) {
                if (k == lo) loU = u;
                const fx::Lanes y = a * u + s[k];
                s[k] = u - a * y;
                u = y;
            }
            if (lo == hi) loU = u;
            const fx::Lanes fromU = fromIsLo ? loU : u, toU = fromIsLo ? u : loU;
            const fx::Lanes outU = fromU + fx::lanes(phFade_.at(kf[t])) * (toU - fromU);
            hL[2] = hL[1];
            hL[1] = hL[0];
            hR[2] = hR[1];
            hR[1] = hR[0];
            pWet[0][t] = hL[0] = outU[0];
            pWet[1][t] = hR[0] = outU[1];
        }
        for (int k = 0; k < kStageCount; ++k) {
            apS_[0][k] = s[k][0];
            apS_[1][k] = s[k][1];
        }
        for (int i = 0; i < 3; ++i) {
            apOut_[0][i] = hL[i];
            apOut_[1][i] = hR[i];
        }
    } else {
        for (int t = 0; t < N; ++t) pWet[0][t] = pWet[1][t] = 0.f;
    }

    // ---- the mix ---- (short loops, each simple enough to run several frames at once)
    float wl[kPeriod], wr[kPeriod], act[kPeriod];
    for (int t = 0; t < N; ++t) {
        const float dt = delayTrim_.at(kf[t]), pw = weight_[kPhaser].at(kf[t]) * phTrim_.at(kf[t]);
        wl[t] = dt * dWet[0][t] + pw * pWet[0][t];
        wr[t] = dt * dWet[1][t] + pw * pWet[1][t];
        // Anything still sounding, coming in, or left in the lines keeps the effect awake.
        act[t] = ((std::fabs(left[t]) + std::fabs(right[t])) + lineMax[t]) +
                 ((std::fabs(wl[t]) + std::fabs(wr[t])) + (std::fabs(pWet[0][t]) + std::fabs(pWet[1][t])));
    }
    if (!through_) {
        for (int t = 0; t < N; ++t) {
            const float dry = dry_.at(kf[t]), wet = wet_.at(kf[t]);
            left[t] = left[t] * dry + wl[t] * wet;
            right[t] = right[t] * dry + wr[t] * wet;
        }
    }
    float pk = peak;
    for (int t = 0; t < N; ++t) {
        const float ol = std::fabs(left[t]), orr = std::fabs(right[t]);
        pk = ol > pk ? ol : pk;
        pk = orr > pk ? orr : pk;
    }
    peak = pk;
    for (int t = (int)((4u - (frames_ & 3u)) & 3u); t < N; t += 4) scope_.push(0.5f * (left[t] + right[t]));
    bool blank[kPeriod];
    for (int t = 0; t < N; ++t) blank[t] = act[t] < kQuiet;
    frames_ += (uint32_t)N;
    const int q = fx::quietAfter(quietRun_, blank, N);
    quietRun_ = q < quietNeed_ ? q : quietNeed_;
}

void Swell::process(float* left, float* right, int frames, const HostClock& clock) {
    float peak = 0.f;
    int pos = 0;
    while (pos < frames) {
        if (untilTick_ <= 0) {
            if (quietRun_ >= quietNeed_) sleeping_ = true;
            controlTick(clock, pos, sleeping_);
            untilTick_ = kPeriod;
        }
        const int n = frames - pos < untilTick_ ? frames - pos : untilTick_;
        run(left + pos, right + pos, n, kPeriod - untilTick_, peak);
        pos += n;
        untilTick_ -= n;
    }
    peak_ = peak;
}

void Swell::publish(LiveState& out) const {
    out.v[kLivePhase] = phase_;
    out.v[kLiveDepth] = ctl_.smooth[kDepth];
    out.v[kLiveLeft] = clamp(modL_, 0.f, 1.f);
    out.v[kLiveRight] = clamp(modR_, 0.f, 1.f);
    out.v[kLiveKind] = (kindW_[1] + 2.f * kindW_[2] + 3.f * kindW_[3]) * (1.f / 3.f);
    out.v[kLiveColour] = ctl_.smooth[kColour];
    out.v[kLiveSpread] = ctl_.smooth[kSpread];
    out.v[kLiveRate] = clamp(rateHz_ * 0.1f, 0.f, 1.f);
    scope_.copyTo(out.scope, -1.f, 1.f);
    out.level = peak_ < 1.f ? peak_ : 1.f;
    out.voices = 0;
    out.lastNote = 0;
}

}  // namespace nr
