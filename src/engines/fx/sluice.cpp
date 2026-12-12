// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/fx/sluice.h"

#include <cmath>

#include "dsp/fastmath.h"

namespace nr {

namespace {

using fx::kPeriod;
using fx::kQuiet;

constexpr const char* kKindLabels[4] = {"lowpass", "bandpass", "highpass", "notch"};

constexpr float kMinHz = 40.f, kMaxHz = 18000.f;
constexpr float kCutOctaves = 8.81378f;  // log2(18000 / 40)
constexpr float kFollowOctaves = 5.f;
constexpr float kWobbleOctaves = 2.5f;
constexpr float kQMin = 0.55f, kQOctaves = 6.8625f;  // Q 0.55 .. 64

constexpr PageInfo kPages[1] = {
    {"filter",
     {param("cutoff", "cutoff", 0.62f, kMinHz, kMaxHz, "hz", ParamCurve::Exp),
      param("resonance", "resonance", 0.35f, 0.f, 100.f, "%"),
      param("follow", "follow", 0.62f, -100.f, 100.f, "%", ParamCurve::Linear, true),
      param("drive", "drive", 0.3f, 0.f, 100.f, "%")},
     {selector("kind", "kind", 4, 0, kKindLabels),
      param("speed", "speed", 0.4f, 20.f, 2000.f, "ms", ParamCurve::Exp),
      param("wobble", "wobble", 0.f, 0.f, 100.f, "%"),
      param("mix", "mix", 1.f, 0.f, 100.f, "%")}}};

constexpr ModuleInfo kInfo = {"nami.sluice", "Sluice", ModuleKind::Effect, 1, kPages,
                              "Filter and drive. Lets some of it through, roughly."};

constexpr int kControls = 8;
constexpr float kModeFadeTicks = 60.f;  // 20 ms

// Synced wobble steps, in beats per cycle: 1/2, 1/4, 1/8, 1/8 triplet, 1/16.
constexpr float kWobbleBeats[5] = {2.f, 1.f, 0.5f, 1.f / 3.f, 0.25f};

// Eight-point Gauss-Hermite rule for the average of f(z) with z standard normal: points and
// weights (the weights sum to 1). Used to predict how loud the drive stage makes noise-like
// material of a given level.
constexpr float kGhZ[4] = {0.5390798f, 1.6365190f, 2.8024858f, 4.1445471f};
constexpr float kGhW[4] = {0.3730122f, 0.1172399f, 0.0096352f, 0.0001126f};

inline float toward(float now, float want, float step) {
    if (now < want) return now + step < want ? now + step : want;
    if (now > want) return now - step > want ? now - step : want;
    return want;
}

inline float powf01(float x, float e) { return x > 0.f ? fastExp2(e * fastLog2(x)) : 0.f; }

}  // namespace

const ModuleInfo& Sluice::moduleInfo() { return kInfo; }
const ModuleInfo& Sluice::info() const { return kInfo; }

Sluice::Sluice() {
    ctl_.init(kInfo);
    prepare(kSampleRate);
}

void Sluice::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 1000.0 ? (float)sampleRate : (float)kSampleRate;
    const float sr = sampleRate_;
    for (DcBlocker& d : dc_) d.setCutoff(8.f, sr);
    paramCoef_ = 1.f - std::exp(-(float)kPeriod / (0.02f * sr));
    powCoef_ = 1.f - std::exp(-(float)kPeriod / (0.04f * sr));
    quietNeed_ = (int)(0.1f * sr);
    for (int j = 0; j < 128; ++j) {
        double hz = 20.0 * std::pow(1000.0, (double)j / 127.0);
        if (hz > 0.49 * (double)sr) hz = 0.49 * (double)sr;
        tanTable_[j] = (float)std::tan(3.14159265358979 * hz / (double)sr);
    }
    reset();
}

void Sluice::reset() {
    for (int ch = 0; ch < 2; ++ch) {
        dc_[ch].reset();
        st_[ch] = fx::RampSvf::State();
    }
    inSum_ = inPow_ = 0.f;
    blockPeak_ = follower_ = env01_ = 0.f;
    lfoPhase_ = lfoValue_ = lfoDepth_ = 0.f;
    lastDrive_ = lastSpeed_ = lastMix_ = lastRes_ = makeupLevel_ = -1.f;
    lastOct_ = -1e9f;
    const int kind = stepOf(ctl_.target[kKind], 4);
    for (int m = 0; m < 4; ++m) modeW_[m] = m == kind ? 1.f : 0.f;
    peak_ = 0.f;
    untilTick_ = 0;
    quietRun_ = quietNeed_;
    sleeping_ = true;
    through_ = false;
}

void Sluice::setParam(int index, float value) { ctl_.set(index, value); }

void Sluice::controlTick(const HostClock& clock, int offset, bool snap) {
    ctl_.tick(paramCoef_, snap, kControls);
    const float* s = ctl_.smooth;
    const float sr = sampleRate_;

    // Drive: the gain into the clipper, its lean (which makes even harmonics), the clip
    // after the filter, and the small-signal gain of the stage.
    const bool driveMoved = s[kDrive] != lastDrive_;
    if (driveMoved) {
        lastDrive_ = s[kDrive];
        const float d = s[kDrive];
        clean_ = !(d > 0.f);
        gain_ = dbToGain(-6.f + 44.f * powf01(d, 1.3f));
        bias_ = 0.3f * powf01(d, 0.7f);
        biasOut_ = fx::smoothSat(bias_);
        const float h = 1e-3f;
        const float slope = gain_ * (fx::smoothSat(bias_ + h) - fx::smoothSat(bias_ - h)) * (0.5f / h);
        smallMakeup_ = 1.f / slope;
        post_ = 0.35f + 0.85f * d;
        postInv_ = 1.f / post_;
    }

    // Loudness in, and the makeup that brings the drive stage's output back to it: the
    // stage's output level is predicted for noise-like material at the measured level, so
    // the makeup follows the drive control at once instead of lagging behind it.
    inPow_ += (inSum_ * (0.5f / (float)kPeriod) - inPow_) * powCoef_;
    inSum_ = 0.f;
    const float r = std::sqrt(inPow_ > 0.f ? inPow_ : 0.f);
    const bool rMoved = !(r > 0.99f * makeupLevel_ && r < 1.01f * makeupLevel_);
    if (clean_) {
        makeup_ = 1.f;
    } else if (driveMoved || rMoved || snap) {
        makeupLevel_ = r;
        if (r > 1e-5f) {
            float m1 = 0.f, m2 = 0.f;
            for (int i = 0; i < 4; ++i) {
                const float u = gain_ * r * kGhZ[i];
                const float a = fx::smoothSat(u + bias_) - biasOut_, b = fx::smoothSat(-u + bias_) - biasOut_;
                m1 += kGhW[i] * (a + b);
                m2 += kGhW[i] * (a * a + b * b);
            }
            const float var = m2 - m1 * m1;
            makeup_ = var > 1e-12f ? clamp(r / std::sqrt(var), 0.01f, 4.f) : smallMakeup_;
            // Quiet material is not squashed at all: there the makeup is the small-signal one.
            if (r * gain_ < 0.05f) makeup_ = smallMakeup_;
        } else {
            makeup_ = smallMakeup_;
        }
    }
    gainR_.to(clean_ ? 1.f : gain_, snap);
    makeupR_.to(makeup_, snap);

    // The follower: the louder channel's peak over the last period, smoothed.
    if (s[kSpeed] != lastSpeed_) {
        lastSpeed_ = s[kSpeed];
        const float rel = expMap(0.02f, 2.f, s[kSpeed]);
        const float att = rel * (1.f / 12.f);
        release_ = 1.f - fastExp2(-1.442695f * (float)kPeriod / (rel * sr));
        attack_ = 1.f - fastExp2(-1.442695f * (float)kPeriod / (att * sr));
    }
    const float pk = blockPeak_;
    blockPeak_ = 0.f;
    const float before = follower_;
    follower_ += (pk - follower_) * (pk > follower_ ? attack_ : release_);
    if (snap) follower_ = pk;
    if (follower_ != before || snap)
        env01_ = follower_ > 0.00398f ? clamp(1.f + gainToDb(follower_) * (1.f / 48.f), 0.f, 1.f) : 0.f;

    // Wobble.
    const float w = s[kWobble];
    float rateHz = 0.f, depth = 0.f, beats = 1.f;
    bool synced = false;
    if (w >= 0.6f) {
        int step = (int)((w - 0.6f) * (1.f / 0.08f));
        step = step > 4 ? 4 : step;
        beats = kWobbleBeats[step];
        rateHz = fx::safeBpm(clock.bpm) / (60.f * beats);
        depth = kWobbleOctaves;
        synced = true;
    } else if (w >= 0.02f) {
        rateHz = 0.04f * fastExp2(5.2288f * (w - 0.02f) * (1.f / 0.58f));  // 0.04 .. 1.5 Hz
        depth = kWobbleOctaves * clamp((w - 0.02f) * 5.f, 0.f, 1.f);
    }
    if (depth > 0.f || lfoDepth_ > 0.f) {
        lfoPhase_ = fx::chasePhase(lfoPhase_, rateHz * (float)kPeriod / sr, synced && clock.playing,
                                   fx::beatAt(clock, offset, sr), (double)beats, 0.003f);
        lfoValue_ = fastSin01(lfoPhase_);
    }
    lfoDepth_ = depth;

    // The cutoff after everything, and the resonance with the scaling it brings: low- and
    // high-pass down, band-pass up.
    if (s[kResonance] != lastRes_ || snap) {
        lastRes_ = s[kResonance];
        q_ = kQMin * fastExp2(s[kResonance] * kQOctaves);
        cPass_ = fastExp2(-0.5f * fastLog2(1.f + clamp(q_ - 0.7071f, 0.f, 1000.f)));
        cBand_ = fastExp2(0.4f * fastLog2(q_ * 1.41421356f));
        kq_ = 1.f / q_;
    }
    const float follow = (s[kFollow] - 0.5f) * 2.f;
    float oct = s[kCutoff] * kCutOctaves + follow * kFollowOctaves * env01_ + lfoDepth_ * lfoValue_;
    oct = clamp(oct, -1.f, kCutOctaves + 0.15f);  // 20 Hz .. about 20 kHz
    if (oct != lastOct_ || snap) {
        lastOct_ = oct;
        cutoffHz_ = kMinHz * fastExp2(oct);
        svf_.g.to(prewarp(cutoffHz_, sr), snap);
    } else {
        svf_.g.to(svf_.g.target, false);
    }
    svf_.k.to(kq_, snap);

    const int kind = stepOf(ctl_.target[kKind], 4);
    for (int m = 0; m < 4; ++m) {
        const float want = m == kind ? 1.f : 0.f;
        modeW_[m] = snap ? want : toward(modeW_[m], want, 1.f / kModeFadeTicks);
    }
    mixA_.to(modeW_[kLowPass] * cPass_ + modeW_[kNotch], snap);
    mixB_.to(modeW_[kBandPass] * kq_ * cBand_, snap);
    mixC_.to(modeW_[kHighPass] * cPass_ + modeW_[kNotch], snap);

    if (s[kMix] != lastMix_) {
        lastMix_ = s[kMix];
        fx::mixGains(s[kMix], mixDry_, mixWet_);
    }
    dry_.to(mixDry_, snap);
    wet_.to(mixWet_, snap);
    through_ = dry_.value == 1.f && dry_.step == 0.f && wet_.value == 0.f && wet_.step == 0.f;
}

void Sluice::run(float* left, float* right, int n, int first, float& peak) {
    if (sleeping_) {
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

template <bool kFull>
void Sluice::chunk(float* left, float* right, int n, int first, float& peak) {
    const int N = kFull ? kPeriod : n;
    float kf[kPeriod];
    fx::periodFrames(kf, first, N);

    // The filter for every frame, written as a state-space update. With hp, bp, lp the
    // trapezoidal filter's outputs from input x and states s1, s2:
    //   hp = d (x - (k + g) s1 - s2),  bp = g hp + s1,  lp = g bp + s2,
    //   s1' = 2 bp - s1,  s2' = 2 lp - s2,  y = A lp + B bp + C hp,
    // each of s1', s2', and y is a fixed blend of x, s1, and s2 for the frame. Working the
    // blends out first, side by side for all frames, leaves only two multiply-adds between
    // one frame's states and the next.
    float u1[kPeriod], u2[kPeriod], u3[kPeriod], v1[kPeriod], v2[kPeriod], v3[kPeriod], w1[kPeriod], w2[kPeriod], w3[kPeriod];
    for (int t = 0; t < N; ++t) {
        const float g = svf_.g.at(kf[t]), k = svf_.k.at(kf[t]);
        const float A = mixA_.at(kf[t]), B = mixB_.at(kf[t]), C = mixC_.at(kf[t]);
        const float kg = k + g;
        const float d = 1.f / (1.f + g * kg);
        const float gd = g * d, c = 1.f - gd * kg, ggd = g * gd;
        u1[t] = 2.f * gd;  // s1' = u1 x + u2 s1 + u3 s2
        u2[t] = 2.f * c - 1.f;
        u3[t] = -2.f * gd;
        v1[t] = 2.f * ggd;  // s2' = v1 x + v2 s1 + v3 s2
        v2[t] = 2.f * g * c;
        v3[t] = 1.f - 2.f * ggd;
        w1[t] = A * ggd + B * gd + C * d;  // y = w1 x + w2 s1 + w3 s2
        w2[t] = (A * g + B) * c - C * d * kg;
        w3[t] = A * (1.f - ggd) - B * gd - C * d;
    }

    // Measure, then drive.
    float inSum = inSum_, pk = blockPeak_;
    for (int t = 0; t < N; ++t) {
        const float l = left[t], r = right[t];
        inSum += l * l + r * r;
        const float al = std::fabs(l), ar = std::fabs(r);
        pk = al > pk ? al : pk;
        pk = ar > pk ? ar : pk;
    }
    inSum_ = inSum;
    blockPeak_ = pk;
    float xL[kPeriod], xR[kPeriod];
    if (clean_ && gainR_.still()) {
        for (int t = 0; t < N; ++t) {
            xL[t] = left[t];
            xR[t] = right[t];
        }
    } else {
        const float bias = bias_, biasOut = biasOut_;
        for (int t = 0; t < N; ++t) {
            const float G = gainR_.at(kf[t]), M = makeupR_.at(kf[t]);
            xL[t] = (fx::smoothSat(G * left[t] + bias) - biasOut) * M;
            xR[t] = (fx::smoothSat(G * right[t] + bias) - biasOut) * M;
        }
    }
    // DC out, then the filter, both channels side by side.
    float yL[kPeriod], yR[kPeriod], stateMax[kPeriod];
    {
        DcBlocker dcL = dc_[0], dcR = dc_[1];
        float a1 = st_[0].s1, a2 = st_[0].s2, b1 = st_[1].s1, b2 = st_[1].s2;
        for (int t = 0; t < N; ++t) {
            const float xl = dcL.process(xL[t]), xr = dcR.process(xR[t]);
            yL[t] = (w1[t] * xl + w3[t] * a2) + w2[t] * a1;
            yR[t] = (w1[t] * xr + w3[t] * b2) + w2[t] * b1;
            const float na1 = (u1[t] * xl + u3[t] * a2) + u2[t] * a1;
            const float nb1 = (u1[t] * xr + u3[t] * b2) + u2[t] * b1;
            a2 = (v1[t] * xl + v2[t] * a1) + v3[t] * a2;
            b2 = (v1[t] * xr + v2[t] * b1) + v3[t] * b2;
            a1 = na1;
            b1 = nb1;
            stateMax[t] = (std::fabs(a1) + std::fabs(a2)) + (std::fabs(b1) + std::fabs(b2));
        }
        dc_[0] = dcL;
        dc_[1] = dcR;
        st_[0].s1 = a1;
        st_[0].s2 = a2;
        st_[1].s1 = b1;
        st_[1].s2 = b2;
    }

    // The clip after the filter, then the mix.
    const float post = post_, postInv = postInv_;
    for (int t = 0; t < N; ++t) {
        yL[t] = fx::smoothSat(yL[t] * post) * postInv;
        yR[t] = fx::smoothSat(yR[t] * post) * postInv;
    }
    bool blank[kPeriod];
    float pkOut = peak;
    const bool through = through_;
    for (int t = 0; t < N; ++t) {
        const float inL = left[t], inR = right[t];
        float outL = inL, outR = inR;
        if (!through) {
            const float dry = dry_.at(kf[t]), wet = wet_.at(kf[t]);
            outL = inL * dry + yL[t] * wet;
            outR = inR * dry + yR[t] * wet;
            left[t] = outL;
            right[t] = outR;
        }
        const float ol = std::fabs(outL), orr = std::fabs(outR);
        pkOut = ol > pkOut ? ol : pkOut;
        pkOut = orr > pkOut ? orr : pkOut;
        blank[t] = inL == 0.f && inR == 0.f && stateMax[t] < kQuiet && std::fabs(yL[t]) < kQuiet && std::fabs(yR[t]) < kQuiet;
    }
    peak = pkOut;
    const int q = fx::quietAfter(quietRun_, blank, N);
    quietRun_ = q < quietNeed_ ? q : quietNeed_;
}

void Sluice::process(float* left, float* right, int frames, const HostClock& clock) {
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

void Sluice::publish(LiveState& out) const {
    out.v[kLiveCutoff] = clamp(fastLog2(cutoffHz_ * (1.f / kMinHz)) * (1.f / kCutOctaves), 0.f, 1.f);
    out.v[kLiveResonance] = ctl_.smooth[kResonance];
    out.v[kLiveEnvelope] = env01_;
    out.v[kLiveDrive] = ctl_.smooth[kDrive];
    out.v[kLiveKind] = (modeW_[1] + 2.f * modeW_[2] + 3.f * modeW_[3]) * (1.f / 3.f);
    out.v[kLiveWobblePhase] = lfoPhase_;
    out.v[kLiveFollow] = ctl_.smooth[kFollow];
    out.v[kLiveWobble] = lfoDepth_ > 0.f ? lfoValue_ : 0.f;

    // The response: the analogue prototype at the warped frequency, which is exactly what the
    // trapezoidal filter does. H = (A - C W^2 + j B W) / (1 - W^2 + j k W).
    const float invG = 1.f / svf_.g.target, kv = svf_.k.target;
    const float A = mixA_.target, B = mixB_.target, C = mixC_.target;
    for (int j = 0; j < 128; ++j) {
        const float w = tanTable_[j] * invG, w2 = w * w;
        const float nr = A - C * w2, ni = B * w;
        const float dr = 1.f - w2, di = kv * w;
        const float mag2 = (nr * nr + ni * ni) / (dr * dr + di * di + 1e-30f);
        const float db = 3.0103f * fastLog2(mag2 + 1e-12f);
        out.scope[j] = clamp((db + 36.f) * (1.f / 48.f), 0.f, 1.f);
    }
    out.level = peak_ < 1.f ? peak_ : 1.f;
    out.voices = 0;
    out.lastNote = 0;
}

}  // namespace nr
