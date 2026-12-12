// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/fx/grotto.h"

#include <cmath>

#include "dsp/fastmath.h"

namespace nr {

namespace {

using fx::kPeriod;
using fx::kQuiet;

constexpr const char* kKindLabels[4] = {"room", "plate", "hall", "spring"};
constexpr const char* kHoldLabels[2] = {"off", "on"};

constexpr float kMinDecay = 0.2f, kMaxDecay = 20.f;
constexpr float kMaxPredelayMs = 250.f;

constexpr PageInfo kPages[1] = {
    {"reverb",
     {param("size", "size", 0.45f, 0.f, 100.f, "%"),
      param("decay", "decay", 0.55f, kMinDecay, kMaxDecay, "s", ParamCurve::Exp),
      param("tone", "tone", 0.5f, 0.f, 100.f, "%"),
      param("mix", "mix", 0.3f, 0.f, 100.f, "%")},
     {selector("kind", "kind", 4, 2, kKindLabels),
      param("predelay", "predelay", 0.08f, 0.f, kMaxPredelayMs, "ms"),
      param("motion", "motion", 0.3f, 0.f, 100.f, "%"),
      selector("hold", "hold", 2, 0, kHoldLabels)}}};

constexpr ModuleInfo kInfo = {"nami.grotto", "Grotto", ModuleKind::Effect, 1, kPages,
                              "Reverb. Somewhere large and damp to leave the sound."};

constexpr int kControls = 8;  // parameters in use: page 0, both rows

// What each kind does to the shared parts: sizeLo, sizeHi, diffuse, early, bright, motion,
// spring. Blended while the kind changes.
struct KindRow {
    float v[7];
};
constexpr KindRow kKinds[4] = {
    {{0.22f, 0.70f, 0.60f, 1.00f, 0.70f, 0.8f, 0.f}},  // room
    {{0.30f, 0.85f, 0.72f, 0.00f, 1.30f, 0.8f, 0.f}},  // plate
    {{0.55f, 1.80f, 0.65f, 0.45f, 1.00f, 1.0f, 0.f}},  // hall
    {{0.55f, 1.80f, 0.00f, 0.00f, 0.90f, 0.6f, 1.f}},  // spring
};

// Tank line lengths at scale 1 and 48 kHz. Lines 0-3 are read through modulated taps.
constexpr float kBase[8] = {1687.f, 2111.f, 2647.f, 3307.f, 1493.f, 1871.f, 2341.f, 2939.f};
constexpr float kMaxScale = 1.8f;
constexpr float kMaxModSamples = 64.f;  // motion depth at the top, at 48 kHz
// Signs of the input and output taps on each line. The four patterns are pairwise
// orthogonal, so a centred sound comes out as two uncorrelated tails.
constexpr float kInL[8] = {1.f, 1.f, -1.f, 1.f, -1.f, -1.f, 1.f, -1.f};
constexpr float kInR[8] = {1.f, -1.f, 1.f, 1.f, 1.f, -1.f, -1.f, -1.f};
constexpr float kHadamardNorm = 0.35355339059f;  // 1 / sqrt(8)

// Input diffusers, 1.5 to 5.5 ms; left and right differ so the two sides decorrelate early.
constexpr int kDiffDelay[2][4] = {{71, 113, 173, 263}, {79, 107, 181, 251}};

// Early reflections: tap times at the room scale, and their gains.
constexpr float kErMs[2][6] = {{3.1f, 7.3f, 11.9f, 17.3f, 23.9f, 31.1f}, {4.3f, 8.9f, 13.7f, 19.6f, 26.3f, 33.7f}};
constexpr float kErGain[2][6] = {{0.80f, -0.62f, 0.55f, -0.44f, 0.36f, -0.28f},
                                 {0.78f, 0.60f, -0.52f, 0.42f, -0.35f, 0.27f}};
constexpr float kErRefScale = 0.24f;  // the tank scale at which the table holds
constexpr float kErMaxScale = 2.5f;

constexpr float kSpringMinMs = 18.f, kSpringMaxMs = 45.f;
constexpr float kSpringRatio = 1.31f;  // the second spring is this much longer
constexpr float kSpringCross = 0.12f;  // how much of each spring the other side hears

constexpr float kGlideRate = 0.08f;     // samples of delay per sample, at most (about a semitone)
constexpr float kPredelayRate = 0.25f;
constexpr float kHoldFadeTicks = 150.f;  // 50 ms
constexpr float kKindFadeTicks = 180.f;  // 60 ms

// Levels.
constexpr float kFdnIn = 0.30f, kFdnOut = 0.42f, kErOut = 0.32f, kSprIn = 0.45f, kSprOut = 1.4f;
constexpr float kRefDecay = 2.5f;   // the decay at which input normalisation is 1
constexpr float kRefScale = 0.94f;  // the tank scale at which it is 1 (the default hall)

constexpr float kLog2Of1000 = 9.96578428f;

// Where a delay that slides towards `want` is one control period later: it closes on the
// target like a one-pole, no faster than `rate` samples per sample, and lands exactly.
inline float slideTick(float now, float want, float coef, float rate) {
    const float diff = want - now;
    const float maxMove = rate * (float)kPeriod;
    const float minMove = 0.02f * (float)kPeriod;
    if (diff > minMove) {
        float m = diff * coef;
        if (m < minMove) m = minMove;
        if (m > maxMove) m = maxMove;
        return now + m;
    }
    if (diff < -minMove) {
        float m = diff * coef;
        if (m > -minMove) m = -minMove;
        if (m < -maxMove) m = -maxMove;
        return now + m;
    }
    return want;
}

// Moves a ramp one period towards a delay it slides to; nothing to do once it is there.
inline void slideRamp(fx::Ramp& r, float want, float coef, float rate, bool snap) {
    if (snap) {
        r.snap(want);
        return;
    }
    if (r.target == want && r.still()) return;
    r.to(slideTick(r.target, want, coef, rate), false);
}

inline float toward(float now, float want, float step) {
    if (now < want) return now + step < want ? now + step : want;
    if (now > want) return now - step > want ? now - step : want;
    return want;
}

// One step of every stage of the dispersion cascade. Separate pointers, so the stages can
// run side by side.
inline void stageStep(float* __restrict y0, const float* __restrict y1, const float* __restrict y2, float a) {
    for (int k = 0; k < Grotto::kSpringStages; ++k) y0[k + 1] = a * (y1[k] - y1[k + 1]) + y2[k];
}

// The gain per pass that makes a loop `length` samples long fall 60 dB in 1 / invT seconds.
inline float loopGain(float length, float invT) { return fastExp2(-kLog2Of1000 * length * invT); }

// The pole of a one-pole y = b x + a y' whose response at DC and at Nyquist differ by the
// ratio a loop `length` samples long needs to decay in 1 / invT seconds at DC and in
// 1 / invThf seconds at the top: a = (g - h) / (g + h).
inline float dampingPole(float length, float invT, float invThf) {
    const float g = loopGain(length, invT), h = loopGain(length, invThf);
    return (g - h) / (g + h);
}

}  // namespace

const ModuleInfo& Grotto::moduleInfo() { return kInfo; }
const ModuleInfo& Grotto::info() const { return kInfo; }

Grotto::Grotto() {
    ctl_.init(kInfo);
    scope_.clear();
    for (int i = 0; i < kLines; ++i) dampA_[i] = dampB_[i] = dampS_[i] = 0.f;
    for (int s = 0; s < 2; ++s) sprA_[s] = sprB_[s] = sprS_[s] = 0.f;
    prepare(kSampleRate);
}

void Grotto::Disperser::clear() {
    for (auto& row : y)
        for (float& v : row) v = 0.f;
    cur = 0;
}

float Grotto::Disperser::process(float x, float a) {
    float* y0 = y[cur];
    const float* y1 = y[cur == 0 ? 2 : cur - 1];  // step n-1
    const float* y2 = y[cur == 2 ? 0 : cur + 1];  // step n-2
    y0[0] = x;
    stageStep(y0, y1, y2, a);
    cur = cur == 2 ? 0 : cur + 1;
    return y0[kSpringStages];
}

void Grotto::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 1000.0 ? (float)sampleRate : (float)kSampleRate;
    srScale_ = sampleRate_ / 48000.f;
    const float sr = sampleRate_;
    const int maxPre = (int)((kMaxPredelayMs + kErMs[1][5] * kErMaxScale) * 0.001f * sr) + 2 * kPeriod;
    pre_[0].prepare(maxPre);
    pre_[1].prepare(maxPre);
    const int maxLine = (int)((kBase[3] * kMaxScale + kMaxModSamples * 1.3f) * srScale_) + 2 * kPeriod;
    for (fx::Line& l : line_) l.prepare(maxLine);
    for (int ch = 0; ch < 2; ++ch)
        for (int k = 0; k < 4; ++k) {
            const int d = (int)((float)kDiffDelay[ch][k] * srScale_ + 0.5f);
            diffDelay_[ch][k] = d < kPeriod ? kPeriod : d;  // a chunk never reads its own writes
            diff_[ch][k].prepare(diffDelay_[ch][k] + kPeriod);
        }
    const int maxSpr = (int)((kSpringMaxMs * kSpringRatio * 0.001f * sr) + 16.f * srScale_) + 2 * kPeriod;
    spr_[0].prepare(maxSpr);
    spr_[1].prepare(maxSpr);
    for (DcBlocker& d : dc_) d.setCutoff(12.f, sr);
    for (int s = 0; s < 2; ++s) sprHp_[s].setCutoff(110.f, sr);

    fdnNeed_ = line_[0].size();
    sprNeed_ = spr_[0].size() + kSpringStages;
    quietNeed_ = pre_[0].size() + (fdnNeed_ > sprNeed_ ? fdnNeed_ : sprNeed_);
    paramCoef_ = 1.f - std::exp(-(float)kPeriod / (0.03f * sr));
    glideCoef_ = 1.f - std::exp(-(float)kPeriod / (0.2f * sr));
    energyCoef_ = 1.f - std::exp(-(float)kPeriod / (0.05f * sr));
    reset();
}

void Grotto::reset() {
    // Each line starts writing at its own offset so that no two share a cache set.
    uint32_t start = 0;
    for (int ch = 0; ch < 2; ++ch) {
        dc_[ch].reset();
        pre_[ch].clear(start += 53);
        toneLp_[ch].clear();
        for (int k = 0; k < 4; ++k) diff_[ch][k].clear(start += 53);
        lowCut_[ch].clear();
        spr_[ch].clear(start += 53);
        disp_[ch].clear();
        sprLp1_[ch].clear();
        sprLp2_[ch].clear();
        sprHp_[ch].clear();
        sprS_[ch] = 0.f;
    }
    for (int i = 0; i < kLines; ++i) {
        line_[i].clear(start += 53);
        dampS_[i] = 0.f;
    }
    hold_ = 0.f;
    motionPhase_ = 0.f;
    winPeak_ = energyAcc_ = energy_ = peak_ = 0.f;
    scopeTicks_ = 0;
    scope_.clear();
    lastSize_ = lastDecay_ = lastTone_ = lastMix_ = lastPre_ = -1.f;
    dampT_ = dampRatio_ = dampHold_ = -1.f;
    const int kind = stepOf(ctl_.target[kKind], 4);
    for (int k = 0; k < 4; ++k) kindW_[k] = k == kind ? 1.f : 0.f;
    shapeDirty_ = true;  // the first tick works everything out
    untilTick_ = 0;
    quietRun_ = quietNeed_;  // nothing in it: asleep until something arrives
    sleeping_ = true;
    fdnQuiet_ = fdnNeed_;
    sprQuiet_ = sprNeed_;
    fdnOn_ = sprOn_ = erOn_ = through_ = false;
}

void Grotto::setParam(int index, float value) { ctl_.set(index, value); }

float Grotto::decaySeconds() const { return expMap(kMinDecay, kMaxDecay, ctl_.smooth[kDecay]); }

void Grotto::updateDamping(bool force) {
    bool moving = force || decayT_ != dampT_ || ratio_ != dampRatio_ || hold_ != dampHold_;
    for (int i = 0; i < kLines && !moving; ++i) moving = !delay_[i].still();
    for (int s = 0; s < 2 && !moving; ++s) moving = !sprDelay_[s].still();
    if (!moving) return;
    dampT_ = decayT_;
    dampRatio_ = ratio_;
    dampHold_ = hold_;

    const float sr = sampleRate_;
    const float invT = 1.f / (sr * decayT_), invThf = 1.f / (sr * decayT_ * ratio_);
    const float keep = 1.f - hold_;
    // Each line gets the gain at DC its own length needs, so the decay time is exact. The
    // loss of highs per pass is the same on every line (worked out for a line of the mean
    // length), so per second the long lines lose their highs more slowly than the short
    // ones: the top of the tail is carried by the long lines, whose modes lie closest
    // together. (Matching every line's highs to the same decay time would leave the top of
    // the tail to whichever line a one-pole served worst, often a short one, whose few,
    // widely spaced modes ring like metal.)
    float mean = 0.f;
    for (int i = 0; i < kLines; ++i) mean += delay_[i].target;
    mean *= 1.f / (float)kLines;
    const float a = dampingPole(mean, invT, invThf);
    for (int i = 0; i < kLines; ++i) {
        const float b = loopGain(delay_[i].target, invT) * (1.f - a);
        dampA_[i] = a * keep;
        dampB_[i] = b + (1.f - b) * hold_;
    }
    // A spring's loop also runs through the cascade: 48 samples of wavefront plus a group
    // delay of 1.5 to 8 samples a stage; four a stage is the middle of the band.
    for (int s = 0; s < 2; ++s) {
        const float len = sprDelay_[s].target + 5.f * (float)kSpringStages;
        const float as = dampingPole(len, invT, invThf);
        const float b = loopGain(len, invT) * (1.f - as);
        sprA_[s] = as * keep;
        sprB_[s] = b + (1.f - b) * hold_;
    }
}

void Grotto::controlTick(bool snap) {
    ctl_.tick(paramCoef_, snap, kControls);
    const float* s = ctl_.smooth;
    const float sr = sampleRate_;

    // Kind: the weights glide to the new kind over 60 ms.
    const int kind = stepOf(ctl_.target[kKind], 4);
    bool shapeMoved = shapeDirty_;
    shapeDirty_ = false;
    for (int k = 0; k < 4; ++k) {
        const float want = k == kind ? 1.f : 0.f;
        const float w = snap ? want : toward(kindW_[k], want, 1.f / kKindFadeTicks);
        if (w != kindW_[k]) shapeMoved = true;
        kindW_[k] = w;
    }
    if (shapeMoved) {
        float v[7] = {0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
        for (int k = 0; k < 4; ++k)
            for (int i = 0; i < 7; ++i) v[i] += kindW_[k] * kKinds[k].v[i];
        shape_ = {v[0], v[1], v[2], v[3], v[4], v[5], v[6]};
        diffG_ = shape_.diffuse;
    }

    const float holdWant = stepOf(ctl_.target[kHold], 2) == 1 ? 1.f : 0.f;
    hold_ = snap ? holdWant : toward(hold_, holdWant, 1.f / kHoldFadeTicks);

    // Size: the tank's scale, the springs' length, and where the early reflections fall.
    if (shapeMoved || s[kSize] != lastSize_) {
        lastSize_ = s[kSize];
        scale_ = expMap(shape_.sizeLo, shape_.sizeHi, s[kSize]);
        // A smaller tank packs its echoes closer and so holds more energy for the same
        // decay; feeding it in proportion to the square root of its size evens that out.
        sizeNorm_ = fastExp2(0.5f * fastLog2(scale_ * (1.f / kRefScale)));
        for (int i = 0; i < kLines; ++i)
            lineWant_[i] = std::fmax(std::floor(kBase[i] * scale_ * srScale_ + 0.5f), 2.f * (float)kPeriod);
        const float springLen = expMap(kSpringMinMs, kSpringMaxMs, s[kSize]) * 0.001f * sr;
        sprWant_[0] = std::floor(springLen + 0.5f);
        sprWant_[1] = std::floor(springLen * kSpringRatio + 0.5f);
    }
    const float rate = kGlideRate * srScale_;
    for (int i = 0; i < kLines; ++i) slideRamp(delay_[i], lineWant_[i], glideCoef_, rate, snap);
    for (int k = 0; k < 2; ++k) slideRamp(sprDelay_[k], sprWant_[k], glideCoef_, rate, snap);

    // Motion: one slow LFO, a quarter turn apart on each modulated line.
    const float motion = s[kMotion];
    motionPhase_ = fx::wrap01(motionPhase_ + (0.12f + motion) * (float)kPeriod / sr);
    const float depth = motion * motion * kMaxModSamples * shape_.motion * srScale_;
    const float sprDepth = motion * motion * 10.f * srScale_;
    if (depth > 0.f || !mod_[0].still() || mod_[0].value != 0.f) {
        for (int i = 0; i < 4; ++i) mod_[i].to(depth * fastSin01(fx::wrap01(motionPhase_ + 0.25f * (float)i)), snap);
        for (int k = 0; k < 2; ++k)
            sprMod_[k].to(sprDepth * fastSin01(fx::wrap01(motionPhase_ + 0.125f + 0.5f * (float)k)), snap);
    }

    // Decay and tone.
    if (s[kDecay] != lastDecay_) {
        lastDecay_ = s[kDecay];
        decayT_ = expMap(kMinDecay, kMaxDecay, s[kDecay]);
        // A long decay takes in less, so its steady level stays near a short one's.
        decayNorm_ = fastExp2(-0.25f * fastLog2(decayT_ * (1.f / kRefDecay)));
    }
    if (shapeMoved || s[kTone] != lastTone_) {
        lastTone_ = s[kTone];
        const float tone = s[kTone];
        ratio_ = clamp(expMap(0.07f, 0.8f, tone) * shape_.bright, 0.03f, 0.97f);
        // The highs into the tank, the low cut on the way out, the springs' band.
        const float toneHz = expMap(2500.f, 20000.f, tone);
        const float cutHz = 20.f * fastExp2(3.9f * clamp(2.f * tone - 1.f, 0.f, 1.f));
        const float sprHz = expMap(2200.f, 6000.f, tone);
        for (int ch = 0; ch < 2; ++ch) {
            toneLp_[ch].setCutoff(toneHz, sr);
            lowCut_[ch].setCutoff(cutHz, sr);
            sprLp1_[ch].setCutoff(sprHz, sr);
            sprLp2_[ch].setCutoff(sprHz, sr);
        }
    }
    updateDamping(snap);

    // What goes in: normalised by decay and size, faded out by hold, and steered by kind.
    const float take = 1.f - hold_;
    fdnIn_.to(kFdnIn * decayNorm_ * sizeNorm_ * take * (1.f - shape_.spring), snap);
    sprIn_.to(kSprIn * decayNorm_ * take * shape_.spring, snap);
    erLevel_.to(kErOut * shape_.early * take, snap);
    erScale_.to(clamp(scale_ / kErRefScale, 0.5f, kErMaxScale) * 0.001f * sr, snap);

    if (s[kPredelay] != lastPre_) {
        lastPre_ = s[kPredelay];
        preWant_ = 1.f + std::floor(s[kPredelay] * kMaxPredelayMs * 0.001f * sr + 0.5f);
    }
    slideRamp(preDelay_, preWant_, glideCoef_, kPredelayRate, snap);

    if (s[kMix] != lastMix_) {
        lastMix_ = s[kMix];
        fx::mixGains(s[kMix], mixDry_, mixWet_);
    }
    dry_.to(mixDry_, snap);
    wet_.to(mixWet_, snap);

    // Meters.
    energy_ += (energyAcc_ * (0.5f / (float)kPeriod) - energy_) * energyCoef_;
    energyAcc_ = 0.f;
    if (++scopeTicks_ >= 24) {
        scope_.push(fx::level60(winPeak_));
        winPeak_ = 0.f;
        scopeTicks_ = 0;
    }

    // Which parts run until the next tick.
    fdnOn_ = fdnIn_.value > 0.f || fdnIn_.target > 0.f || fdnQuiet_ < fdnNeed_;
    sprOn_ = sprIn_.value > 0.f || sprIn_.target > 0.f || sprQuiet_ < sprNeed_;
    erOn_ = erLevel_.value > 0.f || erLevel_.target > 0.f;
    through_ = dry_.value == 1.f && dry_.step == 0.f && wet_.value == 0.f && wet_.step == 0.f;
}

void Grotto::run(float* left, float* right, int n, int first, float& peak) {
    if (sleeping_) {
        // Asleep: nothing is ringing, so silence in is silence out. Skip to the first sample
        // that is not zero (the buffers are processed in place).
        int k = 0;
        while (k < n && left[k] == 0.f && right[k] == 0.f) ++k;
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

// One chunk of a control period. With kFull the chunk is a whole period, and the loop
// counts are constants the compiler can vectorise; otherwise the same code runs n frames.
template <bool kFull>
void Grotto::chunk(float* left, float* right, int n, int first, float& peak) {
    const int N = kFull ? kPeriod : n;
    float kf[kPeriod];
    fx::periodFrames(kf, first, N);
    const float lim = kTankLimit;

    // Input: DC out and into the predelay lines for the whole chunk, then read back; frame t
    // reads with the head where it was after writing frame t.
    float xL[kPeriod], xR[kPeriod];
    {
        DcBlocker dcL = dc_[0], dcR = dc_[1];
        for (int t = 0; t < N; ++t) {
            xL[t] = dcL.process(left[t]);
            xR[t] = dcR.process(right[t]);
        }
        dc_[0] = dcL;
        dc_[1] = dcR;
    }
    pre_[0].writeBlock(xL, N);
    pre_[1].writeBlock(xR, N);
    float pL[kPeriod], pR[kPeriod], dPre[kPeriod];
    for (int t = 0; t < N; ++t) dPre[t] = preDelay_.at(kf[t]);
    if (preDelay_.still()) {
        for (int t = 0; t < N; ++t) pL[t] = pR[t] = 0.f;
        pre_[0].addLinearRun<kFull ? kPeriod : 0>(preDelay_.value, 1 - N, N, 1.f, pL);
        pre_[1].addLinearRun<kFull ? kPeriod : 0>(preDelay_.value, 1 - N, N, 1.f, pR);
    } else {
        for (int t = 0; t < N; ++t) {
            pL[t] = pre_[0].readLinear(dPre[t], t + 1 - N);
            pR[t] = pre_[1].readLinear(dPre[t], t + 1 - N);
        }
    }
    float tL[kPeriod], tR[kPeriod];
    {
        fx::OnePoleDf lpL = toneLp_[0], lpR = toneLp_[1];
        for (int t = 0; t < N; ++t) {
            tL[t] = lpL.lowpass(pL[t]);
            tR[t] = lpR.lowpass(pR[t]);
        }
        toneLp_[0] = lpL;
        toneLp_[1] = lpR;
    }

    float wetL[kPeriod], wetR[kPeriod], tankMax[kPeriod], sprMax[kPeriod];
    for (int t = 0; t < N; ++t) wetL[t] = wetR[t] = tankMax[t] = sprMax[t] = 0.f;

    if (erOn_) {
        float eL[kPeriod], eR[kPeriod];
        for (int t = 0; t < N; ++t) eL[t] = eR[t] = 0.f;
        if (preDelay_.still() && erScale_.still()) {
            const float d = preDelay_.value, sc = erScale_.value;
            for (int k = 0; k < 6; ++k) {
                pre_[0].addLinearRun<kFull ? kPeriod : 0>(d + kErMs[0][k] * sc, 1 - N, N, kErGain[0][k], eL);
                pre_[1].addLinearRun<kFull ? kPeriod : 0>(d + kErMs[1][k] * sc, 1 - N, N, kErGain[1][k], eR);
            }
        } else {
            for (int t = 0; t < N; ++t) {
                const float sc = erScale_.at(kf[t]), d = dPre[t];
                float sl = 0.f, sr = 0.f;
                for (int k = 0; k < 6; ++k) {
                    sl += kErGain[0][k] * pre_[0].readLinear(d + kErMs[0][k] * sc, t + 1 - N);
                    sr += kErGain[1][k] * pre_[1].readLinear(d + kErMs[1][k] * sc, t + 1 - N);
                }
                eL[t] = sl;
                eR[t] = sr;
            }
        }
        for (int t = 0; t < N; ++t) {
            const float lv = erLevel_.at(kf[t]);
            wetL[t] = lv * eL[t];
            wetR[t] = lv * eR[t];
        }
    }

    if (fdnOn_) {
        // Diffusion, then the tank. Every line is at least two periods long, so the whole
        // chunk is read before anything is written; frame t reads with the head t ahead.
        float aL[kPeriod], aR[kPeriod];
        for (int t = 0; t < N; ++t) {
            aL[t] = tL[t];
            aR[t] = tR[t];
        }
        for (int k = 0; k < 4; ++k) {
            fx::allpassChunk(diff_[0][k], diffDelay_[0][k], diffG_, aL, N);
            fx::allpassChunk(diff_[1][k], diffDelay_[1][k], diffG_, aR, N);
        }
        float y[kLines][kPeriod];
        for (int j = 0; j < kLines; ++j) {
            const fx::Line& line = line_[j];
            const fx::Ramp& d = delay_[j];
            const bool modulated = j < 4 && !(mod_[j].still() && mod_[j].value == 0.f);
            if (modulated) {
                const fx::Ramp& m = mod_[j];
                float pos[kPeriod];
                for (int t = 0; t < N; ++t) pos[t] = d.at(kf[t]) + m.at(kf[t]);
                line.hermiteRun<kFull ? kPeriod : 0>(pos, N, y[j]);
            } else if (d.still()) {
                for (int t = 0; t < N; ++t) y[j][t] = 0.f;
                line.addLinearRun<kFull ? kPeriod : 0>(d.value, 0, N, 1.f, y[j]);
            } else {
                for (int t = 0; t < N; ++t) y[j][t] = line.readLinear(d.at(kf[t]), t);
            }
        }
        for (int g = 0; g < kLines; g += 4) {
            // The damping filters, four side by side (all eight would not fit in registers).
            float s0 = dampS_[g], s1 = dampS_[g + 1], s2 = dampS_[g + 2], s3 = dampS_[g + 3];
            const float a0 = dampA_[g], a1 = dampA_[g + 1], a2 = dampA_[g + 2], a3 = dampA_[g + 3];
            const float b0 = dampB_[g], b1 = dampB_[g + 1], b2 = dampB_[g + 2], b3 = dampB_[g + 3];
            float* y0 = y[g];
            float* y1 = y[g + 1];
            float* y2 = y[g + 2];
            float* y3 = y[g + 3];
            for (int t = 0; t < N; ++t) {
                s0 = b0 * y0[t] + a0 * s0;
                s1 = b1 * y1[t] + a1 * s1;
                s2 = b2 * y2[t] + a2 * s2;
                s3 = b3 * y3[t] + a3 * s3;
                y0[t] = s0;
                y1[t] = s1;
                y2[t] = s2;
                y3[t] = s3;
            }
            dampS_[g] = s0;
            dampS_[g + 1] = s1;
            dampS_[g + 2] = s2;
            dampS_[g + 3] = s3;
        }
        // Output taps, then the 8x8 Hadamard matrix in three rounds of butterflies, each a
        // short loop across the chunk.
        for (int t = 0; t < N; ++t) {
            wetL[t] += kFdnOut * (((y[0][t] + y[1][t]) - (y[2][t] + y[3][t])) + ((y[4][t] - y[5][t]) + (y[6][t] - y[7][t])));
            wetR[t] += kFdnOut * (((y[0][t] - y[1][t]) + (y[2][t] - y[3][t])) + ((y[4][t] + y[5][t]) - (y[6][t] + y[7][t])));
        }
        float h[kLines][kPeriod];
        for (int t = 0; t < N; ++t) {
            const float a0 = y[0][t] + y[1][t], a1 = y[0][t] - y[1][t], a2 = y[2][t] + y[3][t], a3 = y[2][t] - y[3][t];
            const float a4 = y[4][t] + y[5][t], a5 = y[4][t] - y[5][t], a6 = y[6][t] + y[7][t], a7 = y[6][t] - y[7][t];
            const float b0 = a0 + a2, b2 = a0 - a2, b1 = a1 + a3, b3 = a1 - a3;
            const float b4 = a4 + a6, b6 = a4 - a6, b5 = a5 + a7, b7 = a5 - a7;
            h[0][t] = (b0 + b4) * kHadamardNorm;
            h[1][t] = (b1 + b5) * kHadamardNorm;
            h[2][t] = (b2 + b6) * kHadamardNorm;
            h[3][t] = (b3 + b7) * kHadamardNorm;
            h[4][t] = (b0 - b4) * kHadamardNorm;
            h[5][t] = (b1 - b5) * kHadamardNorm;
            h[6][t] = (b2 - b6) * kHadamardNorm;
            h[7][t] = (b3 - b7) * kHadamardNorm;
        }
        float sum[kPeriod], dif[kPeriod];
        for (int t = 0; t < N; ++t) {
            const float inj = fdnIn_.at(kf[t]);
            sum[t] = inj * (aL[t] + aR[t]);
            dif[t] = inj * (aL[t] - aR[t]);
        }
        for (int j = 0; j < kLines; ++j) {
            // kInL/kInR are +-1: each line takes the sum or the difference, either way up.
            const bool same = kInL[j] == kInR[j];
            const float sign = kInL[j];
            const float* add = same ? sum : dif;
            float w[kPeriod];
            for (int t = 0; t < N; ++t) {
                const float v = clamp(h[j][t] + sign * add[t], -lim, lim);
                w[t] = v;
                const float av = std::fabs(v);
                tankMax[t] = av > tankMax[t] ? av : tankMax[t];
            }
            line_[j].writeBlock(w, N);
        }
    }

    if (sprOn_) {
        float o[2][kPeriod];
        for (int k = 0; k < 2; ++k) {
            fx::Line& line = spr_[k];
            const fx::Ramp& d = sprDelay_[k];
            const fx::Ramp& m = sprMod_[k];
            float r[kPeriod];
            if (m.still() && m.value == 0.f && d.still()) {
                for (int t = 0; t < N; ++t) r[t] = 0.f;
                line.addLinearRun<kFull ? kPeriod : 0>(d.value, 0, N, 1.f, r);
            } else {
                float pos[kPeriod];
                for (int t = 0; t < N; ++t) pos[t] = d.at(kf[t]) + m.at(kf[t]);
                line.hermiteRun<kFull ? kPeriod : 0>(pos, N, r);
            }
            const float a = sprA_[k], b = sprB_[k], c = sprCoef_[k];
            const float* src = k ? tR : tL;
            Disperser& disp = disp_[k];
            float s = sprS_[k];
            float v[kPeriod];
            for (int t = 0; t < N; ++t) {
                s = b * r[t] + a * s;
                o[k][t] = s;
                v[t] = disp.process(sprIn_.at(kf[t]) * src[t] + clamp(s, -lim, lim), c);
            }
            sprS_[k] = s;
            line.writeBlock(v, N);
            for (int t = 0; t < N; ++t) {
                const float av = std::fabs(v[t]);
                sprMax[t] = av > sprMax[t] ? av : sprMax[t];
            }
        }
        fx::OnePoleDf hpL = sprHp_[0], hpR = sprHp_[1], aL = sprLp1_[0], aR = sprLp1_[1], bL = sprLp2_[0], bR = sprLp2_[1];
        for (int t = 0; t < N; ++t) {
            wetL[t] += kSprOut * bL.lowpass(aL.lowpass(hpL.highpass(o[0][t] + kSpringCross * o[1][t])));
            wetR[t] += kSprOut * bR.lowpass(aR.lowpass(hpR.highpass(o[1][t] + kSpringCross * o[0][t])));
        }
        sprHp_[0] = hpL;
        sprHp_[1] = hpR;
        sprLp1_[0] = aL;
        sprLp1_[1] = aR;
        sprLp2_[0] = bL;
        sprLp2_[1] = bR;
    }

    // Out: the low cut, the meters, and the mix.
    {
        fx::OnePoleDf cutL = lowCut_[0], cutR = lowCut_[1];
        for (int t = 0; t < N; ++t) {
            wetL[t] = cutL.highpass(wetL[t]);
            wetR[t] = cutR.highpass(wetR[t]);
        }
        lowCut_[0] = cutL;
        lowCut_[1] = cutR;
    }
    float winPeak = winPeak_, energy = energyAcc_, pk = peak;
    bool blank[kPeriod], tankBlank[kPeriod], sprBlank[kPeriod];
    const bool through = through_;
    for (int t = 0; t < N; ++t) {
        const float wl = wetL[t], wr = wetR[t];
        const float awl = std::fabs(wl), awr = std::fabs(wr);
        const float aw = awl > awr ? awl : awr;
        winPeak = aw > winPeak ? aw : winPeak;
        energy += wl * wl + wr * wr;
        const float inL = left[t], inR = right[t];
        float outL = inL, outR = inR;
        if (!through) {
            const float dry = dry_.at(kf[t]), wet = wet_.at(kf[t]);
            outL = inL * dry + wl * wet;
            outR = inR * dry + wr * wet;
            left[t] = outL;
            right[t] = outR;
        }
        const float ol = std::fabs(outL), orr = std::fabs(outR);
        pk = ol > pk ? ol : pk;
        pk = orr > pk ? orr : pk;
        tankBlank[t] = tankMax[t] < kQuiet;
        sprBlank[t] = sprMax[t] < kQuiet;
        blank[t] = inL == 0.f && inR == 0.f && std::fabs(pL[t]) < kQuiet && std::fabs(pR[t]) < kQuiet && tankBlank[t] &&
                   sprBlank[t] && aw < kQuiet;
    }
    peak = pk;
    winPeak_ = winPeak;
    energyAcc_ = energy;

    const int q = fx::quietAfter(quietRun_, blank, N);
    quietRun_ = q < quietNeed_ ? q : quietNeed_;
    if (fdnOn_) {
        const int f = fx::quietAfter(fdnQuiet_, tankBlank, N);
        fdnQuiet_ = f < fdnNeed_ ? f : fdnNeed_;
    }
    if (sprOn_) {
        const int s = fx::quietAfter(sprQuiet_, sprBlank, N);
        sprQuiet_ = s < sprNeed_ ? s : sprNeed_;
    }
}

void Grotto::process(float* left, float* right, int frames, const HostClock& clock) {
    (void)clock;
    float peak = 0.f;
    int pos = 0;
    while (pos < frames) {
        if (untilTick_ <= 0) {
            // Asleep, nothing can be heard changing, so controls jump instead of gliding.
            if (quietRun_ >= quietNeed_) sleeping_ = true;
            controlTick(sleeping_);
            untilTick_ = kPeriod;
        }
        const int n = frames - pos < untilTick_ ? frames - pos : untilTick_;
        run(left + pos, right + pos, n, kPeriod - untilTick_, peak);
        pos += n;
        untilTick_ -= n;
    }
    peak_ = peak;
}

void Grotto::publish(LiveState& out) const {
    out.v[kLiveSize] = ctl_.smooth[kSize];
    out.v[kLiveEnergy] = fx::level60(std::sqrt(energy_ > 0.f ? energy_ : 0.f));
    out.v[kLiveDecay] = ctl_.smooth[kDecay];
    out.v[kLiveMotion] = motionPhase_;
    out.v[kLiveKind] = (kindW_[1] + 2.f * kindW_[2] + 3.f * kindW_[3]) * (1.f / 3.f);
    out.v[kLiveHold] = hold_;
    out.v[kLivePredelay] = ctl_.smooth[kPredelay];
    out.v[kLiveTone] = ctl_.smooth[kTone];
    scope_.copyTo(out.scope, 0.f, 1.f);
    out.level = peak_ < 1.f ? peak_ : 1.f;
    out.voices = 0;
    out.lastNote = 0;
}

}  // namespace nr
