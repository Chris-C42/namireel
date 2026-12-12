// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/fx/spindrift.h"

#include <cmath>
#include <initializer_list>

#include "dsp/fastmath.h"

namespace nr {

namespace {

using fx::kPeriod;
using fx::kQuiet;

constexpr int kIntervalSt[Spindrift::kIntervals] = {-24, -12, -7, -5, 0, 3, 4, 5, 7, 12, 19, 24};
constexpr const char* kIntervalLabels[Spindrift::kIntervals] = {"-24 st", "-12 st", "-7 st", "-5 st", "0 st",  "+3 st",
                                                                 "+4 st",  "+5 st",  "+7 st", "+12 st", "+19 st", "+24 st"};

constexpr float kMinDecay = 0.3f, kMaxDecay = 20.f;

constexpr PageInfo kPages[1] = {
    {"shimmer",
     {selector("interval", "interval", Spindrift::kIntervals, 9, kIntervalLabels),
      param("detune", "detune", 0.2f, 0.f, 25.f, "ct"),
      param("shimmer", "shimmer", 0.6f, 0.f, 100.f, "%"),
      param("mix", "mix", 0.4f, 0.f, 100.f, "%")},
     {param("decay", "decay", 0.55f, kMinDecay, kMaxDecay, "s", ParamCurve::Exp),
      param("tone", "tone", 0.6f, 0.f, 100.f, "%"),
      param("rise", "rise", 0.5f, 0.f, 100.f, "%"),
      param("spread", "spread", 0.7f, 0.f, 100.f, "%")}}};

constexpr ModuleInfo kInfo = {"nami.spindrift", "Spindrift", ModuleKind::Effect, 1, kPages,
                              "Pitch and shimmer. The spray off the top, still climbing."};

constexpr int kControls = 8;

// The shifters: a 21 ms window; the search for a splice reaches 4 ms either way and compares
// 1.3 ms (every other sample); the shortest tap is far enough back for the search and for a
// whole chunk to be read before it is written.
constexpr float kWindow = 1024.f;
constexpr int kSearch = 192, kCorr = 64;
constexpr float kMinDelay = (float)(kSearch + 32);
constexpr float kMaxDetune = 0.25f;   // semitones each way
constexpr float kMaxRise = 0.8f;

// The tail's lines at 48 kHz (32 to 58 ms), and its two input allpasses.
constexpr int kLineBase[Spindrift::kTankLines] = {1553, 1913, 2347, 2789};
constexpr int kDiffBase[2] = {139, 379};
constexpr float kDiffG = 0.6f;
constexpr float kRefDecay = 2.5f;
constexpr float kTankIn = 0.35f, kTankOut = 2.f;
constexpr float kLog2Of1000 = 9.96578428f;

inline bool active(const fx::Ramp& r) { return r.value > 0.f || r.target > 0.f; }

inline float frac(float x) { return x - fx::floorNb(x); }

// The feedback clip, as Swell's: a cubic, slope 1 at zero and never past +-1.5.
inline float fbClip(float x) {
    x = fx::clampSym(x, 2.25f);
    return x - 0.0658436f * x * x * x;
}

// The gain per pass that makes a loop `length` samples long fall 60 dB in 1 / invT seconds.
inline float loopGain(float length, float invT) { return fastExp2(-kLog2Of1000 * length * invT); }
inline float dampingPole(float length, float invT, float invThf) {
    const float g = loopGain(length, invT), h = loopGain(length, invThf);
    return (g - h) / (g + h);
}

}  // namespace

const ModuleInfo& Spindrift::moduleInfo() { return kInfo; }
const ModuleInfo& Spindrift::info() const { return kInfo; }

int Spindrift::semitonesOf(int step) { return kIntervalSt[step < 0 ? 0 : (step >= kIntervals ? kIntervals - 1 : step)]; }

float Spindrift::decaySeconds() const { return expMap(kMinDecay, kMaxDecay, ctl_.smooth[kDecay]); }

float Spindrift::voiceLatency() { return kMinDelay + 0.5f * kWindow; }

Spindrift::Spindrift() {
    ctl_.init(kInfo);
    scope_.clear();
    prepare(kSampleRate);
}

void Spindrift::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 1000.0 ? (float)sampleRate : (float)kSampleRate;
    srScale_ = sampleRate_ / 48000.f;
    const float sr = sampleRate_;
    window_ = std::floor(kWindow * srScale_);
    minDelay_ = kMinDelay;
    const int maxShift = (int)(minDelay_ + window_) + kSearch + kCorr + 8;
    in_.prepare(maxShift);
    tailLine_.prepare(maxShift);
    for (int k = 0; k < 2; ++k) {
        const int d = (int)((float)kDiffBase[k] * srScale_ + 0.5f);
        diffDelay_[k] = d < kPeriod ? kPeriod : d;
        diff_[k].prepare(diffDelay_[k] + kPeriod);
    }
    for (int j = 0; j < kTankLines; ++j) {
        const int len = (int)((float)kLineBase[j] * srScale_ + 0.5f);
        lineLen_[j] = len < 2 * kPeriod ? 2 * kPeriod : len;
        line_[j].prepare(lineLen_[j] + kPeriod);
    }
    climbHp_.setCutoff(50.f, sr);
    paramCoef_ = 1.f - std::exp(-(float)kPeriod / (0.03f * sr));
    powCoef_ = 1.f - std::exp(-(float)kPeriod / (0.05f * sr));
    tankNeed_ = line_[kTankLines - 1].size() + diff_[1].size();
    quietNeed_ = in_.size() + tailLine_.size() + tankNeed_;
    reset();
}

void Spindrift::reset() {
    uint32_t start = 0;
    in_.clear(start += 61);
    tailLine_.clear(start += 61);
    for (fx::Line& d : diff_) d.clear(start += 61);
    for (int j = 0; j < kTankLines; ++j) {
        line_[j].clear(start += 61);
        dampS_[j] = 0.f;
    }
    climbHp_.clear();
    for (Shifter& s : voice_) s = Shifter();
    climb_ = Shifter();
    voice_[1].phase = 0.25f;   // the two voices' taps cross at different moments
    climb_.phase = 0.5f;
    lastInterval_ = -1;
    lastDetune_ = lastDecay_ = lastTone_ = lastMix_ = -1.f;
    tailAcc_ = voiceAcc_ = climbAcc_ = tailPow_ = voicePow_ = climbPow_ = 0.f;
    riseNow_ = 0.f;
    frames_ = 0;
    scope_.clear();
    peak_ = 0.f;
    untilTick_ = 0;
    quietRun_ = quietNeed_;
    tankQuiet_ = tankNeed_;
    sleeping_ = true;
    through_ = voicesOn_ = tankOn_ = false;
}

void Spindrift::setParam(int index, float value) { ctl_.set(index, value); }

void Spindrift::updateTank(bool force) {
    const float* s = ctl_.smooth;
    if (!force && s[kDecay] == lastDecay_ && s[kTone] == lastTone_) return;
    lastDecay_ = s[kDecay];
    lastTone_ = s[kTone];
    const float sr = sampleRate_;
    decayT_ = expMap(kMinDecay, kMaxDecay, s[kDecay]);
    const float ratio = expMap(0.06f, 0.85f, s[kTone]);   // how long the highs last, as a share of the decay
    const float invT = 1.f / (sr * decayT_), invThf = 1.f / (sr * decayT_ * ratio);
    float mean = 0.f;
    for (int j = 0; j < kTankLines; ++j) mean += (float)lineLen_[j];
    mean *= 1.f / (float)kTankLines;
    const float a = dampingPole(mean, invT, invThf);
    for (int j = 0; j < kTankLines; ++j) {
        dampA_[j] = a;
        dampB_[j] = loopGain((float)lineLen_[j], invT) * (1.f - a);
    }
    // What goes in: less for a longer decay (as Grotto takes it in), so a long wash's steady
    // level stays within a few dB of a short one's. What is fed back round to climb: scaled by
    // how much the tail holds (each pass keeps g^2 of the energy, so its steady gain is
    // tankIn^2 / (1 - g^2)), which keeps the climbing loop at no more than kMaxRise of unity
    // whatever the decay.
    const float g = loopGain(mean, invT);
    tankIn_ = kTankIn * fastExp2(-0.25f * fastLog2(decayT_ * (1.f / kRefDecay)));
    climbNorm_ = std::sqrt(std::fmax(1.f - g * g, 1e-6f)) / tankIn_;
    tankOut_ = kTankOut;
}

void Spindrift::controlTick(bool snap) {
    ctl_.tick(paramCoef_, snap, kControls);
    const float* s = ctl_.smooth;

    // The shifters: each phase moves on by the whole period just played, then the speed for
    // the next period is set from the interval and detune now.
    for (Shifter* sh : {&voice_[0], &voice_[1], &climb_}) sh->phase = frac(sh->phase + (float)kPeriod * sh->inc);
    const int step = stepOf(ctl_.target[kInterval], kIntervals);
    const float st = (float)kIntervalSt[step], dc = kMaxDetune * s[kDetune];
    if (step != lastInterval_ || s[kDetune] != lastDetune_ || snap) {
        lastInterval_ = step;
        lastDetune_ = s[kDetune];
        const float rA = semitonesToRatio(st + dc), rB = semitonesToRatio(st - dc);
        voice_[0].inc = (1.f - rA) / window_;
        voice_[1].inc = (1.f - rB) / window_;
        climb_.inc = voice_[0].inc;
    }

    // The tail, and the loop round it: off at unison, where it would only feed the tail's
    // own modes, fading in between a quarter and half a semitone away.
    updateTank(snap);
    const float away = std::fabs(st + dc);
    riseNow_ = s[kRise] * clamp((away - 0.25f) * 4.f, 0.f, 1.f);
    rise_.to(kMaxRise * riseNow_ * climbNorm_, snap);

    // The balance of the voices and the tail, at equal power; the tail is fed only while it
    // can be heard.
    const float sh = s[kShimmer];
    voiceGain_.to(sh >= 1.f ? 0.f : fastSin01(0.25f - 0.25f * sh), snap);
    tailGain_.to(sh > 0.f ? fastSin01(0.25f * sh) * tankOut_ : 0.f, snap);
    tankInR_.to(sh > 0.f ? tankIn_ : 0.f, snap);
    panA_.to(0.5f + 0.5f * s[kSpread], snap);
    width_.to(s[kSpread], snap);

    if (s[kMix] != lastMix_) {
        lastMix_ = s[kMix];
        fx::mixGains(s[kMix], mixDry_, mixWet_);
    }
    dry_.to(mixDry_, snap);
    wet_.to(mixWet_, snap);
    through_ = dry_.value == 1.f && dry_.step == 0.f && wet_.value == 0.f && wet_.step == 0.f;

    // Meters.
    tailPow_ += (tailAcc_ * (0.5f / (float)kPeriod) - tailPow_) * powCoef_;
    voicePow_ += (voiceAcc_ * (0.5f / (float)kPeriod) - voicePow_) * powCoef_;
    climbPow_ += (climbAcc_ * (1.f / (float)kPeriod) - climbPow_) * powCoef_;
    tailAcc_ = voiceAcc_ = climbAcc_ = 0.f;

    voicesOn_ = active(voiceGain_);
    tankOn_ = active(tankInR_) || tankQuiet_ < tankNeed_;
}

void Spindrift::run(float* left, float* right, int n, int first, float& peak) {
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

// The two taps of a shifter over the chunk: frame t's phase is worked out from the period's
// start (so it is the same however the period is cut), the taps half a window apart, each
// read from the line with the head t ahead (the chunk is read before it is written), weighted
// by sin^2 of its phase.
template <bool kFull>
void Spindrift::shift(const fx::Line& line, Shifter& sh, const float* kf, int n0, float* out, bool align) {
    const int n = kFull ? kPeriod : n0;
    float p[2][kPeriod], d[2][kPeriod] = {};
    for (int j = 0; j < 2; ++j)
        for (int t = 0; t < n; ++t) p[j][t] = frac(sh.phase + sh.inc * kf[t] + 0.5f * (float)j);
    if (align) {
        // Frame by frame, for the wraps: a tap that has just wrapped (its gain is nothing
        // there) is placed to match what the other is playing.
        for (int t = 0; t < n; ++t) {
            for (int j = 0; j < 2; ++j) {
                const float last = sh.lastP[j], now = p[j][t];
                const bool wrapped = last >= 0.f && (now > last + 0.5f || now < last - 0.5f);
                sh.lastP[j] = now;
                if (wrapped) {
                    const int o = 1 - j;
                    sh.off[j] = alignTap(line, t, minDelay_ + p[o][t] * window_ + sh.off[o], minDelay_ + now * window_);
                }
            }
            d[0][t] = minDelay_ + p[0][t] * window_ + sh.off[0];
            d[1][t] = minDelay_ + p[1][t] * window_ + sh.off[1];
        }
    } else {
        for (int j = 0; j < 2; ++j)
            for (int t = 0; t < n; ++t) d[j][t] = minDelay_ + p[j][t] * window_;
    }
    // sin^2 of one tap's phase; the other's, half a turn on, is what is left of 1.
    float w0[kPeriod];
    for (int t = 0; t < n; ++t) w0[t] = 0.5f - 0.5f * fastSin01(frac(p[0][t] + 0.25f));
    float y0[kPeriod], y1[kPeriod];
    line.hermiteRun<kFull ? kPeriod : 0>(d[0], n, y0);
    line.hermiteRun<kFull ? kPeriod : 0>(d[1], n, y1);
    for (int t = 0; t < n; ++t) out[t] += w0[t] * y0[t] + (1.f - w0[t]) * y1[t];
}

float Spindrift::alignTap(const fx::Line& line, int t, float dOther, float dNew) const {
    const int R = kSearch, L = kCorr;
    const int other = (int)(dOther + 0.5f), base = (int)(dNew + 0.5f);
    // a[L - 1 - i] is the sample `other + i` back from frame t; b[R + L - 1 - o - i] the one
    // `base + o + i` back.
    float sa[kCorr], sb[2 * kSearch + kCorr];
    const float* a = line.run(other + L - 1, t, L, sa);
    const float* b = line.run(base + R + L - 1, t, 2 * R + L, sb);
    float ea = 0.f;
    for (int k = 0; k < L; ++k) ea += a[k] * a[k];
    if (!(ea > 1e-12f)) return 0.f;   // nothing to match
    // The normalised correlation at offset o, squared with its sign (no root needed to
    // compare), over every `stride`-th sample.
    auto score = [&](int o, int stride) {
        const float* bb = b + (R - o);
        float dot = 0.f, eb = 0.f;
        for (int k = 0; k < L; k += stride) {
            dot += a[k] * bb[k];
            eb += bb[k] * bb[k];
        }
        return (dot > 0.f ? dot * dot : -dot * dot) / (eb + 1e-12f);
    };
    // Coarse: every fourth offset over every other sample; then every offset near the best,
    // over every sample.
    float best = -1e30f;
    int bestO = 0;
    for (int o = -R; o <= R; o += 4) {
        const float sc = score(o, 2);
        if (sc > best) {
            best = sc;
            bestO = o;
        }
    }
    const int around = bestO;
    best = -1e30f;
    for (int o = around - 3; o <= around + 3; ++o) {
        if (o < -R || o > R) continue;
        const float sc = score(o, 1);
        if (sc > best) {
            best = sc;
            bestO = o;
        }
    }
    return (float)bestO;
}

template <bool kFull>
void Spindrift::chunk(float* left, float* right, int n, int first, float& peak) {
    const int N = kFull ? kPeriod : n;
    float kf[kPeriod];
    fx::periodFrames(kf, first, N);
    const float lim = kTankLimit;

    float m[kPeriod];
    for (int t = 0; t < N; ++t) m[t] = 0.5f * (left[t] + right[t]);

    // ---- the voices ----
    float vA[kPeriod], vB[kPeriod];
    for (int t = 0; t < N; ++t) vA[t] = vB[t] = 0.f;
    if (voicesOn_) {
        shift<kFull>(in_, voice_[0], kf, N, vA, true);
        shift<kFull>(in_, voice_[1], kf, N, vB, true);
    }
    in_.writeBlock(m, N);

    // ---- the tail ----
    float tL[kPeriod], tR[kPeriod], tankMax[kPeriod];
    for (int t = 0; t < N; ++t) tL[t] = tR[t] = tankMax[t] = 0.f;
    if (tankOn_) {
        // What climbs: the tail so far, shifted, its rumble taken off, softly clipped.
        float u[kPeriod], c[kPeriod];
        for (int t = 0; t < N; ++t) c[t] = 0.f;
        const bool climbing = active(rise_);
        if (climbing) {
            shift<kFull>(tailLine_, climb_, kf, N, c, true);
            fx::OnePoleDf hp = climbHp_;
            float acc = climbAcc_;
            for (int t = 0; t < N; ++t) {
                c[t] = rise_.at(kf[t]) * fbClip(hp.highpass(c[t]));
                acc += c[t] * c[t];
            }
            climbHp_ = hp;
            climbAcc_ = acc;
        }
        for (int t = 0; t < N; ++t) u[t] = tankInR_.at(kf[t]) * (m[t] + c[t]);
        fx::allpassChunk(diff_[0], diffDelay_[0], kDiffG, u, N);
        fx::allpassChunk(diff_[1], diffDelay_[1], kDiffG, u, N);

        // Four lines, each read for the whole chunk before it is written.
        float y[kTankLines][kPeriod];
        for (int j = 0; j < kTankLines; ++j) {
            for (int t = 0; t < N; ++t) y[j][t] = 0.f;
            line_[j].addLinearRun<kFull ? kPeriod : 0>((float)lineLen_[j], 0, N, 1.f, y[j]);
        }
        {
            float s0 = dampS_[0], s1 = dampS_[1], s2 = dampS_[2], s3 = dampS_[3];
            const float a0 = dampA_[0], a1 = dampA_[1], a2 = dampA_[2], a3 = dampA_[3];
            const float b0 = dampB_[0], b1 = dampB_[1], b2 = dampB_[2], b3 = dampB_[3];
            for (int t = 0; t < N; ++t) {
                s0 = b0 * y[0][t] + a0 * s0;
                s1 = b1 * y[1][t] + a1 * s1;
                s2 = b2 * y[2][t] + a2 * s2;
                s3 = b3 * y[3][t] + a3 * s3;
                y[0][t] = s0;
                y[1][t] = s1;
                y[2][t] = s2;
                y[3][t] = s3;
            }
            dampS_[0] = s0;
            dampS_[1] = s1;
            dampS_[2] = s2;
            dampS_[3] = s3;
        }
        // Out (two patterns orthogonal to each other and to the input's), then the 4x4
        // Hadamard matrix and the new input back in.
        float mono[kPeriod];
        for (int t = 0; t < N; ++t) {
            tL[t] = 0.5f * ((y[0][t] + y[1][t]) - (y[2][t] + y[3][t]));
            tR[t] = 0.5f * ((y[0][t] - y[1][t]) - (y[2][t] - y[3][t]));
            mono[t] = 0.5f * (tL[t] + tR[t]);
        }
        float h[kTankLines][kPeriod];
        for (int t = 0; t < N; ++t) {
            const float a = y[0][t] + y[1][t], b = y[0][t] - y[1][t], cc = y[2][t] + y[3][t], dd = y[2][t] - y[3][t];
            h[0][t] = 0.5f * (a + cc);
            h[1][t] = 0.5f * (b + dd);
            h[2][t] = 0.5f * (a - cc);
            h[3][t] = 0.5f * (b - dd);
        }
        for (int j = 0; j < kTankLines; ++j) {
            float w[kPeriod];
            for (int t = 0; t < N; ++t) {
                const float v = fx::clampSym(h[j][t] + u[t], lim);
                w[t] = v;
                const float av = std::fabs(v);
                tankMax[t] = av > tankMax[t] ? av : tankMax[t];
            }
            line_[j].writeBlock(w, N);
        }
        tailLine_.writeBlock(mono, N);
    } else {
        float zero[kPeriod];
        for (int t = 0; t < N; ++t) zero[t] = 0.f;
        tailLine_.writeBlock(zero, N);
    }

    // ---- the balance and the stereo picture ----
    float wl[kPeriod], wr[kPeriod];
    {
        float vAcc = voiceAcc_, tAcc = tailAcc_;
        for (int t = 0; t < N; ++t) {
            const float c = panA_.at(kf[t]), s = 1.f - c;
            const float vg = voiceGain_.at(kf[t]), tg = tailGain_.at(kf[t]);
            const float vl = vg * (vA[t] * c + vB[t] * s), vr = vg * (vA[t] * s + vB[t] * c);
            const float mid = 0.5f * (tL[t] + tR[t]), side = 0.5f * (tL[t] - tR[t]) * width_.at(kf[t]);
            const float al = tg * (mid + side), ar = tg * (mid - side);
            wl[t] = vl + al;
            wr[t] = vr + ar;
            vAcc += vl * vl + vr * vr;
            tAcc += al * al + ar * ar;
        }
        voiceAcc_ = vAcc;
        tailAcc_ = tAcc;
    }

    // ---- the output stage: a gentle saturator that holds the wet signal within +-2 (at 0.5
    // it takes off 0.1 dB) ----
    for (int t = 0; t < N; ++t) {
        wl[t] = 2.f * wl[t] / std::sqrt(4.f + wl[t] * wl[t]);
        wr[t] = 2.f * wr[t] / std::sqrt(4.f + wr[t] * wr[t]);
    }

    // ---- out ----
    bool blank[kPeriod], tankBlank[kPeriod];
    for (int t = 0; t < N; ++t) {
        tankBlank[t] = tankMax[t] < kQuiet;
        blank[t] = left[t] == 0.f && right[t] == 0.f && tankBlank[t] && (std::fabs(wl[t]) + std::fabs(wr[t])) < kQuiet &&
                   (std::fabs(vA[t]) + std::fabs(vB[t])) < kQuiet;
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
    for (int t = (int)(frames_ & 1u); t < N; t += 2) scope_.push(0.5f * (left[t] + right[t]));
    frames_ += (uint32_t)N;
    const int q = fx::quietAfter(quietRun_, blank, N);
    quietRun_ = q < quietNeed_ ? q : quietNeed_;
    if (tankOn_) {
        const int k = fx::quietAfter(tankQuiet_, tankBlank, N);
        tankQuiet_ = k < tankNeed_ ? k : tankNeed_;
    }
}

void Spindrift::process(float* left, float* right, int frames, const HostClock& clock) {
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

void Spindrift::publish(LiveState& out) const {
    const int step = stepOf(ctl_.target[kInterval], kIntervals);
    out.v[kLiveInterval] = ((float)kIntervalSt[step] + 24.f) * (1.f / 48.f);
    out.v[kLiveDetune] = ctl_.smooth[kDetune];
    out.v[kLiveShimmer] = ctl_.smooth[kShimmer];
    out.v[kLiveTail] = fx::level60(std::sqrt(tailPow_ > 0.f ? tailPow_ : 0.f));
    out.v[kLiveVoices] = fx::level60(std::sqrt(voicePow_ > 0.f ? voicePow_ : 0.f));
    out.v[kLiveDecay] = ctl_.smooth[kDecay];
    out.v[kLiveTone] = ctl_.smooth[kTone];
    out.v[kLiveRise] = clamp(riseNow_, 0.f, 1.f);
    out.v[kLiveSpread] = ctl_.smooth[kSpread];
    out.v[kLivePhase] = clamp(voice_[0].phase, 0.f, 1.f);
    out.v[kLiveClimb] = fx::level60(std::sqrt(climbPow_ > 0.f ? climbPow_ : 0.f));
    scope_.copyTo(out.scope, -1.f, 1.f);
    out.level = peak_ < 1.f ? peak_ : 1.f;
    out.voices = 0;
    out.lastNote = 0;
}

}  // namespace nr
