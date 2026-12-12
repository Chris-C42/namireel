// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/fx/breaker.h"

#include <cmath>

#include "dsp/fastmath.h"

namespace nr {

namespace {

using fx::kPeriod;
using fx::kQuiet;

constexpr const char* kKindLabels[4] = {"warm", "crunch", "fuzz", "fold"};

constexpr float kMinTight = 20.f, kMaxTight = 1000.f;

constexpr PageInfo kPages[1] = {
    {"drive",
     {param("drive", "drive", 0.4f, 0.f, 100.f, "%"),
      param("tone", "tone", 0.5f, -100.f, 100.f, "%", ParamCurve::Linear, true),
      param("cabinet", "cabinet", 0.5f, 0.f, 100.f, "%"),
      param("mix", "mix", 1.f, 0.f, 100.f, "%")},
     {selector("kind", "kind", 4, 0, kKindLabels),
      param("tight", "tight", 0.35f, kMinTight, kMaxTight, "hz", ParamCurve::Exp),
      param("size", "size", 0.6f, 0.f, 100.f, "%"),
      param("bias", "bias", 0.2f, 0.f, 100.f, "%")}}};

constexpr ModuleInfo kInfo = {"nami.breaker", "Breaker", ModuleKind::Effect, 1, kPages,
                              "Drive. Throws the sound at the sea wall to see what comes back."};

constexpr int kControls = 8;
constexpr float kKindFadeTicks = 90.f;  // 30 ms

// Each kind's gain across the drive control, in dB.
constexpr float kGainLoDb[4] = {-6.f, 0.f, 12.f, -2.f};
constexpr float kGainHiDb[4] = {30.f, 40.f, 50.f, 22.f};
// Bias at the top of its control: in the shaper's units for warm, crunch, and fold; for fuzz
// at the input (times the gain), so a quiet note sits on one side of the curve and starves.
constexpr float kBiasScale[4] = {0.6f, 0.4f, 0.12f, 0.5f};

// The half-band: elliptic, six coefficients, branch 0 takes the even ones and branch 1 the odd
// ones (transition 0.05: flat to 22 kHz, 54 dB down at 26 kHz, 80 dB from 28 kHz).
constexpr float kHalfBand[6] = {0.060297391f, 0.215971445f, 0.412590720f, 0.604358626f, 0.772715654f, 0.923886139f};

// Eight-point Gauss-Hermite rule for the mean of f(z) with z standard normal: points and
// weights, used with both signs (the weights sum to 1). As Sluice's.
constexpr float kGhZ[4] = {0.5390798f, 1.6365190f, 2.8024858f, 4.1445471f};
constexpr float kGhW[4] = {0.3730122f, 0.1172399f, 0.0096352f, 0.0001126f};

// The level detector holds the largest mean square of a control period and lets it fall over
// 80 ms. Held at a sine's crests it reads its peak, on noise somewhat above its RMS: this
// brings both to within half a decibel of the RMS.
constexpr float kLevelCal = 0.75f;

// Tone: the tilt's pivot, and its ends.
constexpr float kTiltHz = 1200.f;

// The cabinet's corners at the small and the big end of size.
constexpr float kCabLo[2] = {260.f, 70.f}, kCabMid[2] = {2200.f, 1300.f}, kCabHi[2] = {3000.f, 6000.f};
constexpr float kCabLoQ = 1.3f, kCabMidQ = 1.2f, kCabMidDb = 4.f;
constexpr float kCabLpQ[2] = {0.5412f, 1.3066f};  // a fourth-order Butterworth

inline float toward(float now, float want, float step) {
    if (now < want) return now + step < want ? now + step : want;
    if (now > want) return now - step > want ? now - step : want;
    return want;
}

inline bool active(const fx::Ramp& r) { return r.value > 0.f || r.target > 0.f; }

// The curves. All are odd, slope 1 at zero, and within +-1.
inline float warmSat(float x) { return x / std::sqrt(1.f + x * x); }
inline float kneeSat(float x) {
    const float x2 = x * x;
    return x / std::sqrt(std::sqrt(1.f + x2 * x2));
}
// sin(pi x / 2), folding back past +-1 (for |x| below about a million).
inline float foldSat(float x) {
    const float t = 0.25f * x + 0.25f;
    const float f = t - fx::floorNb(t);
    return detail::sinQuarter(1.f - 4.f * std::fabs(f - 0.5f));
}
inline float shapeOf(int kind, float x) {
    switch (kind) {
    case Breaker::kWarm: return warmSat(x);
    case Breaker::kFold: return foldSat(x);
    default: return kneeSat(x);
    }
}

// Each kind's curve, slope 1 at zero, as the shaper would put it, times the gain.
inline float slopeAt(int kind, float b) {
    const float h = 1e-3f;
    return (shapeOf(kind, b + h) - shapeOf(kind, b - h)) * (0.5f / h);
}

float biasFor(int kind, float gain, float bias) {
    return kind == Breaker::kFuzz ? gain * kBiasScale[kind] * bias : kBiasScale[kind] * bias;
}

// The cabinet's response squared at a warped frequency w (w = tan(pi f / fs) / g): see
// dsp/filters.h for the prototypes.
inline float hp2(float w, float k) {
    const float a = 1.f - w * w;
    return (w * w * w * w) / (a * a + k * k * w * w);
}
inline float lp2(float w, float k) {
    const float a = 1.f - w * w;
    return 1.f / (a * a + k * k * w * w);
}
inline float peak2(float w, float k, float gain) {
    const float a = 1.f - w * w;
    return (a * a + gain * gain * k * k * w * w) / (a * a + k * k * w * w);
}

}  // namespace

const ModuleInfo& Breaker::moduleInfo() { return kInfo; }
const ModuleInfo& Breaker::info() const { return kInfo; }

float Breaker::gainFor(int kind, float drive) {
    kind = kind < 0 ? 0 : (kind > 3 ? 3 : kind);
    return dbToGain(kGainLoDb[kind] + (kGainHiDb[kind] - kGainLoDb[kind]) * clamp(drive, 0.f, 1.f));
}

float Breaker::curve(int kind, float drive, float bias, float x) {
    kind = kind < 0 ? 0 : (kind > 3 ? 3 : kind);
    const float g = gainFor(kind, drive);
    const float b = biasFor(kind, g, clamp(bias, 0.f, 1.f));
    return shapeOf(kind, g * x + b) - shapeOf(kind, b);
}

void Breaker::Svf2::set(float hz, float q, float sampleRate) {
    gs = prewarp(hz, sampleRate);
    ks = 1.f / q;
    g = fx::lanes(gs);
    kg = fx::lanes(ks + gs);
    d = fx::lanes(1.f / (1.f + gs * (gs + ks)));
}

Breaker::Breaker() {
    ctl_.init(kInfo);
    scope_.clear();
    prepare(kSampleRate);
}

void Breaker::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 1000.0 ? (float)sampleRate : (float)kSampleRate;
    const float sr = sampleRate_;
    paramCoef_ = 1.f - std::exp(-(float)kPeriod / (0.02f * sr));
    heldFall_ = std::exp(-(float)kPeriod / (0.08f * sr));
    holdTicks_ = (int)(0.03f * sr / (float)kPeriod);
    quietNeed_ = (int)(0.1f * sr);
    for (DcBlocker& d : dc_) d.setCutoff(10.f, sr);
    tilt_.setCutoff(kTiltHz, sr);
    reset();
}

void Breaker::reset() {
    oversample_ = oversampleWant_;
    splitA_.clear();
    splitB_.clear();
    for (int s = 0; s < kHalfBandStages; ++s) upX_[s] = upY_[s] = downX_[s] = downY_[s] = fx::lanes(0.f);
    lastOddL_ = lastOddR_ = 0.f;
    for (DcBlocker& d : dc_) d.reset();
    tilt_.clear();
    cabHp_.clear();
    cabMid_.clear();
    cabLp1_.clear();
    cabLp2_.clear();
    const int kind = stepOf(ctl_.target[kKind], 4);
    for (int k = 0; k < 4; ++k) kindW_[k] = k == kind ? 1.f : 0.f;
    sumSq_ = held_ = inPeak_ = level_ = squash_ = push_ = 0.f;
    holdLeft_ = 0;
    lastTight_ = lastSize_ = lastMix_ = lastTone_ = -1.f;
    frames_ = 0;
    scope_.clear();
    peak_ = 0.f;
    untilTick_ = 0;
    quietRun_ = quietNeed_;
    sleeping_ = true;
    through_ = false;
}

void Breaker::setParam(int index, float value) { ctl_.set(index, value); }

void Breaker::setCabinet(float size) {
    const float sr = sampleRate_;
    const float lo = expMap(kCabLo[0], kCabLo[1], size), mid = expMap(kCabMid[0], kCabMid[1], size);
    const float hi = expMap(kCabHi[0], kCabHi[1], size);
    cabHp_.set(lo, kCabLoQ, sr);
    cabMid_.set(mid, kCabMidQ, sr);
    cabLp1_.set(hi, kCabLpQ[0], sr);
    cabLp2_.set(hi, kCabLpQ[1], sr);
    const float midGain = dbToGain(kCabMidDb);
    cabMidGain_ = (midGain - 1.f) * cabMid_.ks;
    // The trim: the cabinet's mean power gain over 16 frequencies spread evenly in octaves
    // from 100 Hz to 8 kHz (equal energy per octave, about how a driven sound's energy lies),
    // divided out.
    float sum = 0.f;
    for (int i = 0; i < 16; ++i) {
        const float hz = 100.f * fastExp2(6.3219f * (float)i / 15.f);  // 100 Hz .. 8 kHz
        const float t = prewarp(hz, sr);
        sum += hp2(t / cabHp_.gs, cabHp_.ks) * peak2(t / cabMid_.gs, cabMid_.ks, midGain) *
               lp2(t / cabLp1_.gs, cabLp1_.ks) * lp2(t / cabLp2_.gs, cabLp2_.ks);
    }
    cabTrim_ = 1.f / std::sqrt(sum * (1.f / 16.f) + 1e-6f);
}

float Breaker::predictRms(float r) const {
    float m1 = 0.f, m2 = 0.f;
    for (int i = 0; i < 4; ++i) {
        const float u = r * kGhZ[i];
        float a = 0.f, b = 0.f;
        for (int k = 0; k < 4; ++k) {
            const float w = weight_[k].target;
            if (!(w > 0.f)) continue;
            const float g = gain_[k].target, bias = bias_[k].target, off = offset_[k].target;
            a += w * (shapeOf(k, g * u + bias) - off);
            b += w * (shapeOf(k, -g * u + bias) - off);
        }
        m1 += kGhW[i] * (a + b);
        m2 += kGhW[i] * (a * a + b * b);
    }
    const float var = m2 - m1 * m1;
    return var > 0.f ? std::sqrt(var) : 0.f;
}

void Breaker::controlTick(bool snap) {
    ctl_.tick(paramCoef_, snap, kControls);
    const float* s = ctl_.smooth;
    const float sr = sampleRate_;

    // The level going in (the driven band): the largest mean square of a control period, held
    // for 30 ms (longer than a cycle of the lowest note, so a steady sound reads steady and the
    // makeup does not ripple with it), then falling over 80 ms. A period within 2% of the held
    // level holds it again.
    const float ms = sumSq_ * (0.5f / (float)kPeriod);
    sumSq_ = 0.f;
    if (snap || ms >= held_) {
        held_ = ms;
        holdLeft_ = holdTicks_;
    } else if (ms >= 0.98f * held_) {
        holdLeft_ = holdTicks_;
    } else if (holdLeft_ > 0) {
        --holdLeft_;
    } else {
        held_ *= heldFall_;
    }
    if (held_ < 1e-20f) held_ = 0.f;
    level_ = kLevelCal * std::sqrt(held_);

    // Kinds, and each one's gain and bias.
    const int kind = stepOf(ctl_.target[kKind], 4);
    float gMix = 0.f;
    slope0_ = 0.f;
    for (int k = 0; k < 4; ++k) {
        const float want = k == kind ? 1.f : 0.f;
        kindW_[k] = snap ? want : toward(kindW_[k], want, 1.f / kKindFadeTicks);
        weight_[k].to(kindW_[k], snap);
        if (active(weight_[k]) || snap) {
            const float g = gainFor(k, s[kDrive]);
            const float b = biasFor(k, g, s[kBias]);
            gain_[k].to(g, snap);
            bias_[k].to(b, snap);
            offset_[k].to(shapeOf(k, b), snap);
        }
        gMix += kindW_[k] * gain_[k].target;
        slope0_ += kindW_[k] * gain_[k].target * slopeAt(k, bias_[k].target);
    }

    // The makeup: the level in over the level the shaper makes of it (never more than 4; the
    // smallest signals get the curve's own slope at the bias).
    const float small = slope0_ > 0.25f ? 1.f / slope0_ : 4.f;
    float m = small;
    if (level_ * gMix > 0.02f) {
        const float out = predictRms(level_);
        m = out > level_ * 0.25f ? level_ / out : 4.f;
    }
    makeupNow_ = m;
    makeupR_.to(m, snap);
    squash_ = level_ > 0.f && slope0_ > 0.f ? clamp(1.f - 1.f / (m * slope0_), 0.f, 1.f) : 0.f;
    push_ = level_ * gMix > 0.f ? clamp((fastLog2(level_ * gMix) + 4.f) * 0.1f, 0.f, 1.f) : 0.f;

    // The split.
    if (s[kTight] != lastTight_ || snap) {
        lastTight_ = s[kTight];
        const float hz = expMap(kMinTight, kMaxTight, s[kTight]);
        splitA_.setCutoff(hz, sr);
        splitB_.setCutoff(hz, sr);
    }

    // Tone: a tilt, further down for dark than up for bright.
    if (s[kTone] != lastTone_ || snap) {
        lastTone_ = s[kTone];
        const float t = (s[kTone] - 0.5f) * 2.f;
        const float lowDb = t < 0.f ? -2.f * t : -3.f * t, highDb = t < 0.f ? 12.f * t : 8.f * t;
        lowGain_.to(dbToGain(lowDb), snap);
        highGain_.to(dbToGain(highDb), snap);
    } else {
        lowGain_.to(lowGain_.target, false);
        highGain_.to(highGain_.target, false);
    }

    // The cabinet.
    if (s[kSize] != lastSize_ || snap) {
        lastSize_ = s[kSize];
        setCabinet(s[kSize]);
    }
    cabWet_.to(s[kCabinet], snap);

    if (s[kMix] != lastMix_) {
        lastMix_ = s[kMix];
        fx::mixGains(s[kMix], mixDry_, mixWet_);
    }
    dry_.to(mixDry_, snap);
    wet_.to(mixWet_, snap);
    through_ = dry_.value == 1.f && dry_.step == 0.f && wet_.value == 0.f && wet_.step == 0.f;
}

void Breaker::run(float* left, float* right, int n, int first, float& peak) {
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

// One chunk of a control period, stage by stage: the stages with a chain from one frame to the
// next (the filters) run frame by frame, and the shaper, which has none, over the whole chunk.
template <bool kFull>
void Breaker::chunk(float* left, float* right, int n, int first, float& peak) {
    const int N = kFull ? kPeriod : n;
    float kf[kPeriod];
    fx::periodFrames(kf, first, N);

    // ---- the split: the lows go round, the rest is driven ----
    float loL[kPeriod], loR[kPeriod], hL[kPeriod], hR[kPeriod];
    {
        fx::OnePoleDf2 a = splitA_, b = splitB_;
        for (int t = 0; t < N; ++t) {
            const fx::Lanes lo = b.lowpass(a.lowpass(fx::lanes(left[t], right[t])));
            loL[t] = lo[0];
            loR[t] = lo[1];
        }
        splitA_ = a;
        splitB_ = b;
        float sum = sumSq_;
        for (int t = 0; t < N; ++t) {
            hL[t] = left[t] - loL[t];
            hR[t] = right[t] - loR[t];
            sum += hL[t] * hL[t] + hR[t] * hR[t];
        }
        sumSq_ = sum;
    }

    // ---- up to 96 kHz: lanes {left even, left odd, right even, right odd} ----
    // (Without oversampling, for the tests, the even lanes carry the samples as they are.)
    float u[4 * kPeriod];
    if (oversample_) {
        const fx::Lanes a0 = {kHalfBand[0], kHalfBand[1], kHalfBand[0], kHalfBand[1]};
        const fx::Lanes a1 = {kHalfBand[2], kHalfBand[3], kHalfBand[2], kHalfBand[3]};
        const fx::Lanes a2 = {kHalfBand[4], kHalfBand[5], kHalfBand[4], kHalfBand[5]};
        fx::Lanes x0 = upX_[0], y0 = upY_[0], x1 = upX_[1], y1 = upY_[1], x2 = upX_[2], y2 = upY_[2];
        for (int t = 0; t < N; ++t) {
            const fx::Lanes v = {hL[t], hL[t], hR[t], hR[t]};
            const fx::Lanes w0 = a0 * (v - y0) + x0;
            x0 = v;
            y0 = w0;
            const fx::Lanes w1 = a1 * (w0 - y1) + x1;
            x1 = w0;
            y1 = w1;
            const fx::Lanes w2 = a2 * (w1 - y2) + x2;
            x2 = w1;
            y2 = w2;
            u[4 * t] = w2[0];
            u[4 * t + 1] = w2[1];
            u[4 * t + 2] = w2[2];
            u[4 * t + 3] = w2[3];
        }
        upX_[0] = x0;
        upY_[0] = y0;
        upX_[1] = x1;
        upY_[1] = y1;
        upX_[2] = x2;
        upY_[2] = y2;
    } else {
        for (int t = 0; t < N; ++t) {
            u[4 * t] = u[4 * t + 1] = hL[t];
            u[4 * t + 2] = u[4 * t + 3] = hR[t];
        }
    }

    // ---- the shaper, kind by kind, over every sample of the chunk ----
    float k4[4 * kPeriod], sh[4 * kPeriod];
    for (int i = 0; i < 4 * N; ++i) {
        k4[i] = (float)(first + (i >> 2) + 1);
        sh[i] = 0.f;
    }
    for (int k = 0; k < 4; ++k) {
        if (!active(weight_[k])) continue;
        const fx::Ramp &wr = weight_[k], &gr = gain_[k], &br = bias_[k];
        // The curve's value at the bias, frame by frame, so silence in stays exactly silence.
        float off[kPeriod];
        for (int t = 0; t < N; ++t) off[t] = shapeOf(k, br.at(kf[t]));
        float x[4 * kPeriod], y[4 * kPeriod];
        for (int i = 0; i < 4 * N; ++i) x[i] = gr.at(k4[i]) * u[i] + br.at(k4[i]);
        switch (k) {
        case kWarm:
            for (int i = 0; i < 4 * N; ++i) y[i] = warmSat(x[i]);
            break;
        case kFold:
            for (int i = 0; i < 4 * N; ++i) y[i] = foldSat(x[i]);
            break;
        default:
            for (int i = 0; i < 4 * N; ++i) y[i] = kneeSat(x[i]);
            break;
        }
        for (int i = 0; i < 4 * N; ++i) sh[i] += wr.at(k4[i]) * (y[i] - off[i >> 2]);
    }

    // ---- down to 48 kHz, DC out ----
    float yL[kPeriod], yR[kPeriod];
    if (oversample_) {
        const fx::Lanes a0 = {kHalfBand[0], kHalfBand[1], kHalfBand[0], kHalfBand[1]};
        const fx::Lanes a1 = {kHalfBand[2], kHalfBand[3], kHalfBand[2], kHalfBand[3]};
        const fx::Lanes a2 = {kHalfBand[4], kHalfBand[5], kHalfBand[4], kHalfBand[5]};
        fx::Lanes x0 = downX_[0], y0 = downY_[0], x1 = downX_[1], y1 = downY_[1], x2 = downX_[2], y2 = downY_[2];
        float oddL = lastOddL_, oddR = lastOddR_;
        for (int t = 0; t < N; ++t) {
            // Branch 0 takes this frame's even sample, branch 1 the odd sample before it.
            const fx::Lanes v = {sh[4 * t], oddL, sh[4 * t + 2], oddR};
            oddL = sh[4 * t + 1];
            oddR = sh[4 * t + 3];
            const fx::Lanes w0 = a0 * (v - y0) + x0;
            x0 = v;
            y0 = w0;
            const fx::Lanes w1 = a1 * (w0 - y1) + x1;
            x1 = w0;
            y1 = w1;
            const fx::Lanes w2 = a2 * (w1 - y2) + x2;
            x2 = w1;
            y2 = w2;
            yL[t] = 0.5f * (w2[0] + w2[1]);
            yR[t] = 0.5f * (w2[2] + w2[3]);
        }
        downX_[0] = x0;
        downY_[0] = y0;
        downX_[1] = x1;
        downY_[1] = y1;
        downX_[2] = x2;
        downY_[2] = y2;
        lastOddL_ = oddL;
        lastOddR_ = oddR;
    } else {
        for (int t = 0; t < N; ++t) {
            yL[t] = sh[4 * t];
            yR[t] = sh[4 * t + 2];
        }
    }
    {
        DcBlocker dl = dc_[0], dr = dc_[1];
        for (int t = 0; t < N; ++t) {
            yL[t] = dl.process(yL[t]);
            yR[t] = dr.process(yR[t]);
        }
        dc_[0] = dl;
        dc_[1] = dr;
    }

    // ---- makeup, the clean lows back, tone, cabinet ----
    float wL[kPeriod], wR[kPeriod];
    {
        fx::OnePoleDf2 tilt = tilt_;
        Svf2 hp = cabHp_, mid = cabMid_, lp1 = cabLp1_, lp2 = cabLp2_;
        const fx::Lanes midGain = fx::lanes(cabMidGain_);
        const float trim = cabTrim_;
        const bool cab = active(cabWet_);
        for (int t = 0; t < N; ++t) {
            const float m = makeupR_.at(kf[t]);
            const fx::Lanes x = fx::lanes(m * yL[t] + loL[t], m * yR[t] + loR[t]);
            const fx::Lanes lo = tilt.lowpass(x);
            const fx::Lanes toned = fx::lanes(lowGain_.at(kf[t])) * lo + fx::lanes(highGain_.at(kf[t])) * (x - lo);
            fx::Lanes out = toned;
            if (cab) {
                fx::Lanes l, b, h;
                hp.run(toned, l, b, h);
                const fx::Lanes c1 = h;
                mid.run(c1, l, b, h);
                const fx::Lanes c2 = c1 + midGain * b;
                lp1.run(c2, l, b, h);
                const fx::Lanes c3 = l;
                lp2.run(c3, l, b, h);
                out = toned + fx::lanes(cabWet_.at(kf[t])) * (fx::lanes(trim) * l - toned);
            }
            wL[t] = out[0];
            wR[t] = out[1];
        }
        tilt_ = tilt;
        if (cab) {
            cabHp_ = hp;
            cabMid_ = mid;
            cabLp1_ = lp1;
            cabLp2_ = lp2;
        } else {
            // Out of the circuit: it starts from rest when it comes back.
            cabHp_.clear();
            cabMid_.clear();
            cabLp1_.clear();
            cabLp2_.clear();
        }
    }

    // ---- the output stage: a gentle saturator that holds the wet signal within +-2 (at 0.5
    // it takes off 0.1 dB) ----
    for (int t = 0; t < N; ++t) {
        wL[t] = 2.f * warmSat(0.5f * wL[t]);
        wR[t] = 2.f * warmSat(0.5f * wR[t]);
    }

    // ---- out ----
    bool blank[kPeriod];
    float pkIn = inPeak_;
    for (int t = 0; t < N; ++t) {
        const float al = std::fabs(left[t]), ar = std::fabs(right[t]);
        pkIn = al > pkIn ? al : pkIn;
        pkIn = ar > pkIn ? ar : pkIn;
        blank[t] = left[t] == 0.f && right[t] == 0.f && (std::fabs(wL[t]) + std::fabs(wR[t])) < kQuiet;
    }
    inPeak_ = pkIn;
    if (!through_) {
        for (int t = 0; t < N; ++t) {
            const float dry = dry_.at(kf[t]), wet = wet_.at(kf[t]);
            left[t] = left[t] * dry + wL[t] * wet;
            right[t] = right[t] * dry + wR[t] * wet;
        }
    }
    float pk = peak;
    for (int t = 0; t < N; ++t) {
        const float ol = std::fabs(left[t]), orr = std::fabs(right[t]);
        pk = ol > pk ? ol : pk;
        pk = orr > pk ? orr : pk;
    }
    peak = pk;
    for (int t = (int)(frames_ & 1u); t < N; t += 2) scope_.push(0.5f * (left[t] + right[t]));
    frames_ += (uint32_t)N;
    const int q = fx::quietAfter(quietRun_, blank, N);
    quietRun_ = q < quietNeed_ ? q : quietNeed_;
}

void Breaker::process(float* left, float* right, int frames, const HostClock& clock) {
    (void)clock;
    float peak = 0.f;
    inPeak_ = 0.f;
    int pos = 0;
    while (pos < frames) {
        if (untilTick_ <= 0) {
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

void Breaker::publish(LiveState& out) const {
    out.v[kLiveDrive] = ctl_.smooth[kDrive];
    out.v[kLiveTone] = ctl_.smooth[kTone];
    out.v[kLiveCabinet] = ctl_.smooth[kCabinet];
    out.v[kLivePush] = push_;
    out.v[kLiveKind] = (kindW_[1] + 2.f * kindW_[2] + 3.f * kindW_[3]) * (1.f / 3.f);
    out.v[kLiveTight] = ctl_.smooth[kTight];
    out.v[kLiveSize] = ctl_.smooth[kSize];
    out.v[kLiveBias] = ctl_.smooth[kBias];
    out.v[kLiveSquash] = squash_;
    out.v[kLiveLevel] = fx::level60(inPeak_);
    scope_.copyTo(out.scope, -1.f, 1.f);
    out.level = peak_ < 1.f ? peak_ : 1.f;
    out.voices = 0;
    out.lastNote = 0;
}

}  // namespace nr
