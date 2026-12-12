// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/fx/barnacle.h"

#include <cmath>

#include "dsp/fastmath.h"

namespace nr {

namespace {

using fx::kPeriod;
using fx::kQuiet;

constexpr const char* kKindLabels[3] = {"crush", "vinyl", "radio"};

constexpr float kMinRate = 500.f, kMaxRate = 48000.f;

constexpr PageInfo kPages[1] = {
    {"lofi",
     {param("rate", "rate", 0.62f, kMinRate, kMaxRate, "hz", ParamCurve::Exp),
      param("bits", "bits", 0.55f, 2.f, 16.f, "bits"),
      param("wear", "wear", 0.35f, 0.f, 100.f, "%"),
      param("mix", "mix", 1.f, 0.f, 100.f, "%")},
     {selector("kind", "kind", 3, 1, kKindLabels),
      param("jitter", "jitter", 0.15f, 0.f, 100.f, "%"),
      param("filter", "filter", 1.f, 200.f, 20000.f, "hz", ParamCurve::Exp),
      param("gate", "gate", 0.f, 0.f, 100.f, "%")}}};

constexpr ModuleInfo kInfo = {"nami.barnacle", "Barnacle", ModuleKind::Effect, 1, kPages,
                              "Lo-fi. As if it spent a winter in a rock pool."};

constexpr int kControls = 8;
constexpr float kKindFadeTicks = 90.f;  // 30 ms
constexpr float kHoldSmoothFrom = 0.45f;  // rate setting below which holds start to be smoothed

inline float toward(float now, float want, float step) {
    if (now < want) return now + step < want ? now + step : want;
    if (now > want) return now - step > want ? now - step : want;
    return want;
}

inline bool active(const fx::Ramp& r) { return r.value > 0.f || r.target > 0.f; }

}  // namespace

const ModuleInfo& Barnacle::moduleInfo() { return kInfo; }
const ModuleInfo& Barnacle::info() const { return kInfo; }

Barnacle::Barnacle() {
    ctl_.init(kInfo);
    scope_.clear();
    prepare(kSampleRate);
}

void Barnacle::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 1000.0 ? (float)sampleRate : (float)kSampleRate;
    const float sr = sampleRate_;
    const int maxWow = (int)(0.0016f * sr) + 8;
    wowLine_[0].prepare(maxWow);
    wowLine_[1].prepare(maxWow);
    for (int ch = 0; ch < 2; ++ch) rumbleLp_[ch].setCutoff(30.f, sr);
    staticLp_.setCutoff(6000.f, sr);
    paramCoef_ = 1.f - std::exp(-(float)kPeriod / (0.02f * sr));
    powCoef_ = 1.f - std::exp(-(float)kPeriod / (0.05f * sr));
    envRelease_ = std::exp(-(float)kPeriod / (0.1f * sr));
    gateRelease_ = std::exp(-(float)kPeriod / (0.06f * sr));
    gateOpen_ = 1.f - std::exp(-(float)kPeriod / (0.001f * sr));
    gateClose_ = 1.f - std::exp(-(float)kPeriod / (0.025f * sr));
    quietNeed_ = (int)(0.1f * sr);
    reset();
}

void Barnacle::reset() {
    wowLine_[0].clear(0);
    wowLine_[1].clear(37);
    for (int k = 0; k < 2; ++k) {
        rumbleLp_[k].clear();
        radioHp_[k].clear();
        radioLp_[k].clear();
    }
    lp1_.clear();
    lp2_.clear();
    staticLp_.clear();
    const uint32_t seeds[6] = {0x9e3779b9u, 0x7f4a7c15u, 0x6c8e9cf5u, 0x1b873593u, 0xcc9e2d51u, 0x85ebca6bu};
    for (int i = 0; i < 6; ++i) rand_[i].seed(seeds[i]);
    const int kind = stepOf(ctl_.target[kKind], 3);
    for (int k = 0; k < 3; ++k) kindW_[k] = k == kind ? 1.f : 0.f;
    holdPhase_ = 0.f;
    holdMul_ = 1.f;
    heldL_ = heldR_ = outL_ = outR_ = 0.f;
    holdLen_ = 1.f;
    envelope_ = gateEnv_ = 0.f;
    gateGain_ = 1.f;
    wowPhase_ = flutterPhase_ = 0.f;
    click_ = pop_ = crackleSeen_ = 0.f;
    fading_ = fadingTarget_ = 0.5f;
    presence_ = 0.f;
    presenceHold_ = 0;
    blockPeak_ = noiseSum_ = noisePow_ = 0.f;
    lastMix_ = lastWear_ = lastRate_ = lastBits_ = lastFilter_ = -1.f;
    frames_ = 0;
    ticks_ = 0;
    scope_.clear();
    peak_ = 0.f;
    untilTick_ = 0;
    quietRun_ = quietNeed_;
    sleeping_ = true;
    through_ = false;
}

void Barnacle::setParam(int index, float value) { ctl_.set(index, value); }

void Barnacle::controlTick(bool snap) {
    ctl_.tick(paramCoef_, snap, kControls);
    const float* s = ctl_.smooth;
    const float sr = sampleRate_;
    ++ticks_;

    // The input's level over the last period: noise follows it, and so do the dither, the
    // radio's compressor, and the gate.
    const float pk = blockPeak_;
    blockPeak_ = 0.f;
    const float tickSec = (float)kPeriod / sr;
    if (pk > 1e-4f) {
        presenceHold_ = (int)(1.f / tickSec);
        presence_ = snap ? 1.f : std::fmin(1.f, presence_ + tickSec / 0.02f);
    } else if (presenceHold_ > 0) {
        --presenceHold_;
    } else {
        presence_ = std::fmax(0.f, presence_ - tickSec / 0.5f);
    }
    noiseAmp_.to(presence_, snap);
    envelope_ = pk > envelope_ * envRelease_ ? pk : envelope_ * envRelease_;
    gateEnv_ = pk > gateEnv_ * gateRelease_ ? pk : gateEnv_ * gateRelease_;

    const int kind = stepOf(ctl_.target[kKind], 3);
    for (int k = 0; k < 3; ++k) {
        const float want = k == kind ? 1.f : 0.f;
        kindW_[k] = snap ? want : toward(kindW_[k], want, 1.f / kKindFadeTicks);
        weight_[k].to(kindW_[k], snap);
    }
    const float w = s[kWear];
    wear_.to(w, snap);
    const bool wearMoved = w != lastWear_ || snap;
    lastWear_ = w;

    // Sample and hold.
    const float rv = s[kRate];
    holdOn_ = rv < 0.999f;
    if (rv != lastRate_ || snap) {
        lastRate_ = rv;
        incNow_ = std::fmin(1.f, expMap(kMinRate, kMaxRate, rv) / sr);
        const float smooth = clamp((kHoldSmoothFrom - rv) * (1.f / 0.35f), 0.f, 1.f);
        const float arrive = 1.f - fastExp2(-3.5f * 1.442695f * incNow_);  // ~97% of the way by the end of a hold
        slew_ = 1.f - smooth * (1.f - arrive);
    }
    inc_.to(incNow_, snap);
    jitter_ = 1.5f * s[kJitter];

    // Quantiser, and dither scaled by how loud the input is against one step.
    const float bv = s[kBits];
    bitsOn_ = bv < 0.999f;
    if (bv != lastBits_ || snap) {
        lastBits_ = bv;
        step_ = fastExp2(1.f - (2.f + 14.f * bv));
        invStep_ = 1.f / step_;
    }
    // Full dither while the input reaches a quarter of a step; below that it shrinks with the
    // input, so the noise ends when the sound does (with less than half a step of dither, a
    // silent input always rounds to exactly zero).
    dither_.to(bitsOn_ ? std::fmin(1.f, 4.f * envelope_ * invStep_) : 0.f, snap);

    // Vinyl: wow at 33 1/3 rpm and a little flutter, as a moving read position that never
    // goes below one sample (so with no wear it reads the input exactly).
    wowPhase_ = fx::wrap01(wowPhase_ + 0.5556f * tickSec);
    flutterPhase_ = fx::wrap01(flutterPhase_ + 6.5f * tickSec);
    const bool vinylOn = active(weight_[kVinyl]), radioOn = active(weight_[kRadio]);
    if (vinylOn || snap) {
        const float wowDepth = w * 0.0005f * sr;
        wow_.to(1.f + wowDepth * (1.f + 0.9f * fastSin01(wowPhase_) + 0.1f * fastSin01(flutterPhase_)), snap);
    }
    if (wearMoved) {
        crackleChance_ = (uint32_t)std::fmin(4.0e9f, (3.f + 40.f * w * w) / sr * 4294967296.f);
        crackleAmp_ = 0.3f * w;
        // Radio's band, and crush's drive and its trim.
        const float hpHz = 20.f + 480.f * w, lpHz = expMap(20000.f, 2400.f, w);
        for (int k = 0; k < 2; ++k) {
            radioHp_[k].setCutoff(hpHz, sr);
            radioLp_[k].setCutoff(lpHz, sr);
        }
        crushG_ = 1.f + 7.f * w * w;
        crushT_ = fastExp2(-0.5f * fastLog2(crushG_));
    }
    rumble_.to(0.6f * w, snap);

    // Radio: the image, the squeeze, the static.
    width_.to(1.f - w, snap);
    if (radioOn || snap) {
        const float envDb = envelope_ > 1e-6f ? gainToDb(envelope_) : -120.f;
        const float reduce = std::fmax(0.f, envDb + 30.f) * 0.75f * w;
        squeeze_.to(dbToGain(8.f * w - reduce), snap);
    }
    if ((ticks_ & 127u) == 0u) fadingTarget_ = 0.15f + 0.85f * rand_[2].unit();
    fading_ += (fadingTarget_ - fading_) * 0.02f;
    static_.to(0.06f * w * fading_, snap);

    // Crush: into a hard clip, level-compensated.
    crushGain_.to(crushG_, snap);
    crushTrim_.to(crushT_, snap);

    // Filter: out of the circuit at the top.
    const float fv = s[kFilter];
    filterMix_.to(clamp((1.f - fv) * 50.f, 0.f, 1.f), snap);
    if (fv != lastFilter_ || snap) {
        lastFilter_ = fv;
        const float fHz = expMap(200.f, 20000.f, fv);
        lp1_.setCutoff(fHz, sr);
        lp2_.setCutoff(fHz, sr);
    }

    // Gate: below the threshold, cut by (ratio - 1) dB per dB; opens fast, closes in 25 ms.
    const float gv = s[kGate];
    float want = 1.f;
    if (gv > 0.f) {
        const float thr = -70.f + 40.f * gv, ratio = 1.f + 15.f * gv;
        const float lvl = gateEnv_ > 1e-7f ? gainToDb(gateEnv_) : -140.f;
        if (lvl < thr) {
            const float db = (lvl - thr) * (ratio - 1.f);
            want = db <= -90.f ? 0.f : dbToGain(db);
        }
    }
    gateGain_ = snap ? want : gateGain_ + (want - gateGain_) * (want > gateGain_ ? gateOpen_ : gateClose_);
    if (gv <= 0.f && gateGain_ > 0.9999f) gateGain_ = 1.f;
    gate_.to(gateGain_, snap);

    if (s[kMix] != lastMix_) {
        lastMix_ = s[kMix];
        fx::mixGains(s[kMix], mixDry_, mixWet_);
    }
    dry_.to(mixDry_, snap);
    wet_.to(mixWet_, snap);
    through_ = dry_.value == 1.f && dry_.step == 0.f && wet_.value == 0.f && wet_.step == 0.f;

    noisePow_ += (noiseSum_ * (0.5f / (float)kPeriod) - noisePow_) * powCoef_;
    noiseSum_ = 0.f;
    crackleSeen_ *= 0.9947f;  // about 100 ms
}

void Barnacle::run(float* left, float* right, int n, int first, float& peak) {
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

// One chunk of a control period, stage by stage across the chunk. With kFull the counts are
// constants, so the stages without a chain from frame to frame can run several at once.
template <bool kFull>
void Barnacle::chunk(float* left, float* right, int n0, int first, float& peak) {
    const int n = kFull ? kPeriod : n0;
    float kf[kPeriod];
    fx::periodFrames(kf, first, n);

    const bool wearOn = active(wear_);
    const bool vinyl = wearOn && active(weight_[kVinyl]);
    const bool radio = wearOn && active(weight_[kRadio]);
    const bool crush = wearOn && active(weight_[kCrush]);
    const bool noisy = vinyl || radio;
    const int only = !wearOn ? -1
                     : (weight_[kCrush].value == 1.f && weight_[kCrush].still()) ? kCrush
                     : (weight_[kVinyl].value == 1.f && weight_[kVinyl].still()) ? kVinyl
                     : (weight_[kRadio].value == 1.f && weight_[kRadio].still()) ? kRadio
                                                                                  : -1;
    const bool filterOn = active(filterMix_);
    const bool gateOn = !(gate_.still() && gate_.value == 1.f);
    const bool through = through_;

    float noiseSum = noiseSum_;

    // ---- in: measure, and keep the wow lines filled ----
    {
        float pkIn = blockPeak_;
        for (int t = 0; t < n; ++t) {
            const float a = std::fabs(left[t]), b = std::fabs(right[t]);
            const float m = a > b ? a : b;
            pkIn = m > pkIn ? m : pkIn;
        }
        blockPeak_ = pkIn;
    }
    wowLine_[0].writeBlock(left, n);
    wowLine_[1].writeBlock(right, n);

    // ---- noise: runs while a kind that uses it is in play (decided per control period, so
    // the same frames get the same noise however the stream is cut) ----
    float crackle[kPeriod], rumble[kPeriod], hiss[kPeriod];
    if (noisy) {
        fx::Rand rc = rand_[0], rr = rand_[1], rs = rand_[2];
        float click = click_, pop = pop_, seen = crackleSeen_;
        const uint32_t chance = crackleChance_;
        const float crackleAmp = crackleAmp_;
        fx::OnePoleDf r0 = rumbleLp_[0], r1 = rumbleLp_[1], sl = staticLp_;
        for (int t = 0; t < n; ++t) {
            if (rc.bits() < chance) {
                const float u = rc.unit();
                const float size = crackleAmp * u * u * u * ((rc.bits() & 1u) ? 1.f : -1.f);
                if ((rc.bits() & 7u) == 0u) pop += 1.6f * size;
                else click += size;
                const float as = std::fabs(size) * (1.f / 0.3f);
                seen = as > seen ? as : seen;
            }
            crackle[t] = click + pop;
            click *= 0.55f;
            pop *= 0.985f;
        }
        if (vinyl)
            for (int t = 0; t < n; ++t) rumble[t] = r1.lowpass(r0.lowpass(rr.bipolar()));
        if (radio)
            for (int t = 0; t < n; ++t) hiss[t] = sl.lowpass(rs.bipolar());
        rand_[0] = rc;
        rand_[1] = rr;
        rand_[2] = rs;
        click_ = click;
        pop_ = pop;
        crackleSeen_ = seen;
        rumbleLp_[0] = r0;
        rumbleLp_[1] = r1;
        staticLp_ = sl;
    }

    // ---- wear ----
    float yL[kPeriod], yR[kPeriod];
    if (!wearOn) {
        for (int t = 0; t < n; ++t) {
            yL[t] = left[t];
            yR[t] = right[t];
        }
    } else {
        float vL[kPeriod], vR[kPeriod], rL[kPeriod], rR[kPeriod], cL[kPeriod], cR[kPeriod];
        if (vinyl) {
            // The lines were written for the whole chunk: frame t reads n - 1 - t further back.
            for (int t = 0; t < n; ++t) {
                const float d = wow_.at(kf[t]);
                const float noise = noiseAmp_.at(kf[t]) * (crackle[t] + rumble_.at(kf[t]) * rumble[t]);
                vL[t] = wowLine_[0].readLinear(d, t + 1 - n) + noise;
                vR[t] = wowLine_[1].readLinear(d, t + 1 - n) + noise;
                noiseSum += noise * noise;
            }
        }
        if (radio) {
            // The band: two high-passes and two low-passes, both channels in each.
            fx::OnePoleDf2 h0 = radioHp_[0], h1 = radioHp_[1], l0 = radioLp_[0], l1 = radioLp_[1];
            for (int t = 0; t < n; ++t) {
                const float st = noiseAmp_.at(kf[t]) * static_.at(kf[t]) * (hiss[t] + 0.5f * crackle[t]);
                const float mid = 0.5f * (left[t] + right[t]), side = 0.5f * (left[t] - right[t]) * width_.at(kf[t]);
                const fx::Lanes y = l1.lowpass(l0.lowpass(h1.highpass(h0.highpass(fx::lanes(mid + side + st, mid - side + st)))));
                const float sq = squeeze_.at(kf[t]);
                rL[t] = sq * y[0];
                rR[t] = sq * y[1];
                noiseSum += st * st;
            }
            radioHp_[0] = h0;
            radioHp_[1] = h1;
            radioLp_[0] = l0;
            radioLp_[1] = l1;
        }
        if (crush) {
            for (int t = 0; t < n; ++t) {
                const float G = crushGain_.at(kf[t]), trim = crushTrim_.at(kf[t]);
                cL[t] = fx::clampSym(G * left[t], 1.f) * trim;
                cR[t] = fx::clampSym(G * right[t], 1.f) * trim;
            }
        }
        if (only == kVinyl) {
            for (int t = 0; t < n; ++t) {
                yL[t] = vL[t];
                yR[t] = vR[t];
            }
        } else if (only == kRadio) {
            for (int t = 0; t < n; ++t) {
                yL[t] = rL[t];
                yR[t] = rR[t];
            }
        } else if (only == kCrush) {
            for (int t = 0; t < n; ++t) {
                yL[t] = cL[t];
                yR[t] = cR[t];
            }
        } else {
            for (int t = 0; t < n; ++t) {
                const float wc = crush ? weight_[kCrush].at(kf[t]) : 0.f;
                const float wv = vinyl ? weight_[kVinyl].at(kf[t]) : 0.f;
                const float wr = radio ? weight_[kRadio].at(kf[t]) : 0.f;
                yL[t] = (crush ? wc * cL[t] : 0.f) + (vinyl ? wv * vL[t] : 0.f) + (radio ? wr * rL[t] : 0.f);
                yR[t] = (crush ? wc * cR[t] : 0.f) + (vinyl ? wv * vR[t] : 0.f) + (radio ? wr * rR[t] : 0.f);
            }
        }
    }

    // ---- quantise: round to the step, with triangular dither of up to one step ----
    // (Before the hold, as a sampler does it, so each held value is one quantised sample.)
    if (bitsOn_) {
        // Each channel's dither is the difference of the two 16-bit halves of one random word.
        float dL[kPeriod], dR[kPeriod];
        fx::Rand ra = rand_[3], rb = rand_[5];
        for (int t = 0; t < n; ++t) {
            const uint32_t bl = ra.bits(), br = rb.bits();
            const float amt = dither_.at(kf[t]) * (1.f / 65536.f);
            dL[t] = amt * (float)((int32_t)(bl & 0xffffu) - (int32_t)(bl >> 16));
            dR[t] = amt * (float)((int32_t)(br & 0xffffu) - (int32_t)(br >> 16));
        }
        rand_[3] = ra;
        rand_[5] = rb;
        // The levels run from -1 to +1: invStep of them either side of zero (the dither must
        // not push past the end).
        const float step = step_, invStep = invStep_;
        for (int t = 0; t < n; ++t) {
            yL[t] = step * fx::clampSym(fx::floorNb(fx::clampSym(yL[t], 1.f) * invStep + 0.5f + dL[t]), invStep);
            yR[t] = step * fx::clampSym(fx::floorNb(fx::clampSym(yR[t], 1.f) * invStep + 0.5f + dR[t]), invStep);
        }
        for (int t = 0; t < n; ++t) noiseSum += dL[t] * dL[t] * step * step;
    }

    // ---- sample and hold, each hold's length varied by the jitter ----
    if (holdOn_) {
        fx::Rand rj = rand_[4];
        float phase = holdPhase_, mul = holdMul_, hL = heldL_, hR = heldR_, oL = outL_, oR = outR_, holdLen = holdLen_;
        const float slew = slew_, jitter = jitter_;
        for (int t = 0; t < n; ++t) {
            const float inc = inc_.at(kf[t]);
            phase += inc * mul;
            if (phase >= 1.f) {
                phase -= 1.f;
                if (phase >= 1.f) phase = 0.f;
                hL = yL[t];
                hR = yR[t];
                mul = jitter > 0.f ? fastExp2(jitter * rj.bipolar()) : 1.f;
                holdLen = 1.f / (inc * mul);
            }
            if (slew >= 1.f) {
                oL = hL;
                oR = hR;
            } else {
                oL += (hL - oL) * slew;
                oR += (hR - oR) * slew;
            }
            yL[t] = oL;
            yR[t] = oR;
        }
        rand_[4] = rj;
        holdPhase_ = phase;
        holdMul_ = mul;
        heldL_ = hL;
        heldR_ = hR;
        outL_ = oL;
        outR_ = oR;
        holdLen_ = holdLen;
    } else {
        heldL_ = outL_ = yL[n - 1];
        heldR_ = outR_ = yR[n - 1];
        holdPhase_ = 0.f;
        holdLen_ = 1.f;
    }

    // ---- filter and gate ----
    if (filterOn) {
        fx::OnePoleDf2 a0 = lp1_, a1 = lp2_;
        for (int t = 0; t < n; ++t) {
            const float fm = filterMix_.at(kf[t]);
            const fx::Lanes y = a1.lowpass(a0.lowpass(fx::lanes(yL[t], yR[t])));
            yL[t] += fm * (y[0] - yL[t]);
            yR[t] += fm * (y[1] - yR[t]);
        }
        lp1_ = a0;
        lp2_ = a1;
    }
    if (gateOn) {
        for (int t = 0; t < n; ++t) {
            const float g = gate_.at(kf[t]);
            yL[t] *= g;
            yR[t] *= g;
        }
    }
    noiseSum_ = noiseSum;

    // ---- out ----
    // Short loops, each simple enough to run several frames at once.
    bool blank[kPeriod];
    const bool quiet = presence_ == 0.f;  // no noise fading out
    for (int t = 0; t < n; ++t)
        blank[t] = quiet && ((std::fabs(left[t]) + std::fabs(right[t])) + (std::fabs(yL[t]) + std::fabs(yR[t]))) < kQuiet;
    if (!through) {
        for (int t = 0; t < n; ++t) {
            const float dry = dry_.at(kf[t]), wet = wet_.at(kf[t]);
            left[t] = left[t] * dry + yL[t] * wet;
            right[t] = right[t] * dry + yR[t] * wet;
        }
    }
    float pk = peak;
    for (int t = 0; t < n; ++t) {
        const float ol = std::fabs(left[t]), orr = std::fabs(right[t]);
        pk = ol > pk ? ol : pk;
        pk = orr > pk ? orr : pk;
    }
    for (int t = (int)(frames_ & 1u); t < n; t += 2) scope_.push(0.5f * (left[t] + right[t]));
    peak = pk;
    frames_ += (uint32_t)n;
    const int q = fx::quietAfter(quietRun_, blank, n);
    quietRun_ = q < quietNeed_ ? q : quietNeed_;
}

void Barnacle::process(float* left, float* right, int frames, const HostClock& clock) {
    (void)clock;
    float peak = 0.f;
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

void Barnacle::publish(LiveState& out) const {
    out.v[kLiveHold] = clamp(fastLog2(holdLen_ > 1.f ? holdLen_ : 1.f) * (1.f / 6.5849626f), 0.f, 1.f);  // log2(96)
    out.v[kLiveBits] = ctl_.smooth[kBits];
    out.v[kLiveWear] = ctl_.smooth[kWear];
    out.v[kLiveNoise] = fx::level60(std::sqrt(noisePow_ > 0.f ? noisePow_ : 0.f));
    out.v[kLiveKind] = 0.5f * kindW_[kVinyl] + kindW_[kRadio];
    out.v[kLiveJitter] = ctl_.smooth[kJitter];
    out.v[kLiveGate] = clamp(1.f - gateGain_, 0.f, 1.f);
    out.v[kLiveCrackle] = clamp(crackleSeen_, 0.f, 1.f);
    scope_.copyTo(out.scope, -1.f, 1.f);
    out.level = peak_ < 1.f ? peak_ : 1.f;
    out.voices = 0;
    out.lastNote = 0;
}

}  // namespace nr
