// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/fx/eddy.h"

#include <cmath>

#include "dsp/fastmath.h"

namespace nr {

namespace {

using fx::kPeriod;
using fx::kQuiet;

constexpr const char* kSyncLabels[Eddy::kSyncs] = {"free", "1/16", "1/8 t", "1/8", "1/8.", "1/4 t", "1/4", "1/4.", "1/2"};
constexpr double kSyncBeats[Eddy::kSyncs] = {0.0, 0.25, 1.0 / 3.0, 0.5, 0.75, 2.0 / 3.0, 1.0, 1.5, 2.0};
constexpr const char* kClockLabels[Eddy::kClocks] = {"free", "1/4", "1/4 t", "1/8", "1/8 t", "1/16", "1/16 t", "1/32", "1/32 t"};
constexpr double kClockBeats[Eddy::kClocks] = {0.0, 1.0, 2.0 / 3.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125, 1.0 / 12.0};
constexpr const char* kFreezeLabels[2] = {"off", "on"};
constexpr const char* kIntervalLabels[Eddy::kIntervals] = {"off", "-12", "-7", "+7", "+12", "+-12", "+7 +12", "any"};
// Four equally likely moves for each choice.
constexpr float kMoves[Eddy::kIntervals][4] = {
    {0.f, 0.f, 0.f, 0.f},     {-12.f, -12.f, -12.f, -12.f}, {-7.f, -7.f, -7.f, -7.f}, {7.f, 7.f, 7.f, 7.f},
    {12.f, 12.f, 12.f, 12.f}, {-12.f, 12.f, -12.f, 12.f},   {7.f, 12.f, 7.f, 12.f},   {-12.f, -7.f, 7.f, 12.f}};

constexpr float kMinTimeMs = 30.f, kMaxTimeMs = 2000.f;
constexpr float kMinSizeMs = 20.f, kMaxSizeMs = 500.f;
constexpr float kMinDensity = 0.5f, kMaxDensity = 8.f;
constexpr float kMaxScatterSec = 0.5f;
constexpr float kLineSec = 2.7f;
constexpr float kEdgeSec = 0.003f;          // the shortest rise and fall of a grain
constexpr float kLoopSec = 0.5f;            // a held loop is at least this long
constexpr float kHoldFade = 1.f / 256.f;    // per frame, into and out of the held loop
constexpr float kNearest = 64.f;            // the shortest read back: a period is read before it is written

constexpr PageInfo kPages[2] = {
    {"echo",
     {param("time", "time", 0.62f, kMinTimeMs, kMaxTimeMs, "ms", ParamCurve::Exp),        // 405 ms
      param("feedback", "feedback", 0.45f, 0.f, 100.f, "%"),
      param("size", "size", 0.68f, kMinSizeMs, kMaxSizeMs, "ms", ParamCurve::Exp),        // 178 ms
      param("mix", "mix", 0.35f, 0.f, 100.f, "%")},
     {selector("sync", "sync", Eddy::kSyncs, 0, kSyncLabels),
      param("tone", "tone", 0.75f, 300.f, 20000.f, "hz", ParamCurve::Exp),
      param("density", "density", 0.6462f, kMinDensity, kMaxDensity, "", ParamCurve::Exp),  // 3 at once
      selector("freeze", "freeze", 2, 0, kFreezeLabels)}},
    {"grains",
     {selector("interval", "interval", Eddy::kIntervals, 0, kIntervalLabels),
      param("share", "share", 0.5f, 0.f, 100.f, "%"),
      param("reverse", "reverse", 0.f, 0.f, 100.f, "%"),
      param("spread", "spread", 0.5f, 0.f, 100.f, "%")},
     {selector("clock", "clock", Eddy::kClocks, 0, kClockLabels),
      param("scatter", "scatter", 0.2f, 0.f, 100.f, "%"),
      param("shape", "shape", 1.f, 0.f, 100.f, "%"),
      param("gaps", "gaps", 0.f, 0.f, 100.f, "%")}}};

constexpr ModuleInfo kInfo = {"nami.eddy", "Eddy", ModuleKind::Effect, 2, kPages,
                              "Granular delay. What drifted past comes round again, in pieces."};

// What each choice of a grain is for: its own stream of the hash.
enum Choice : uint32_t { kWhere = 1, kMoved = 2, kWhich = 3, kWay = 4, kPan = 5, kSkip = 6, kWhen = 7 };

inline uint32_t hashOf(uint32_t key, Choice what) {
    uint32_t h = key * 0x9e3779b1u + (uint32_t)what * 0x85ebca6bu;
    h = (h ^ (h >> 15)) * 0x2c1b3c6du;
    h = (h ^ (h >> 13)) * 0x297a2d39u;
    return h ^ (h >> 16);
}
// 0 .. just under 1.
inline float choose(uint32_t key, Choice what) { return (float)(hashOf(key, what) >> 8) * (1.f / 16777216.f); }

inline float smooth(float x) { return x * x * (3.f - 2.f * x); }

inline int64_t floorOf(double x) {
    const int64_t i = (int64_t)x;
    return (double)i > x ? i - 1 : i;
}

// Holds a signal within +-2; at 0.5 it takes off 0.1 dB.
inline float hold2(float x) { return 2.f * x / std::sqrt(4.f + x * x); }

}  // namespace

const ModuleInfo& Eddy::moduleInfo() { return kInfo; }
const ModuleInfo& Eddy::info() const { return kInfo; }
double Eddy::syncBeats(int step) { return kSyncBeats[clamp(step, 0, kSyncs - 1)]; }
double Eddy::clockBeats(int step) { return kClockBeats[clamp(step, 0, kClocks - 1)]; }

Eddy::Eddy() {
    ctl_.init(kInfo);
    scope_.clear();
    prepare(kSampleRate);
}

void Eddy::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 1000.0 ? (float)sampleRate : (float)kSampleRate;
    uint32_t size = 1024;
    while ((float)size < kLineSec * sampleRate_) size <<= 1;
    buf_.assign((size_t)size * 2, 0.f);
    mask_ = size - 1;
    paramCoef_ = 1.f - std::exp(-(float)kPeriod / (0.02f * sampleRate_));
    powCoef_ = 1.f - std::exp(-(float)kPeriod / (0.05f * sampleRate_));
    high_.setCutoff(25.f, sampleRate_);
    quietNeed_ = (int)size;
    reset();
}

void Eddy::reset() {
    std::memset(buf_.data(), 0, buf_.size() * sizeof(float));
    w_ = 0;
    frozen_ = false;
    hold_ = 0.f;
    loop_ = 1;
    for (Grain& g : grains_) g = Grain();
    untilGrain_ = 0.0;
    count_ = seed_ = 0;
    playing_ = bornLast_ = false;
    sizeFor_ = timeFor_ = densityFor_ = scatterFor_ = toneFor_ = lastMix_ = -1.f;
    low_.clear();
    high_.clear();
    wetAcc_ = wetPow_ = 0.f;
    frames_ = 0;
    scope_.clear();
    peak_ = 0.f;
    untilTick_ = 0;
    quietRun_ = quietNeed_;
    sleeping_ = true;
    through_ = false;
}

void Eddy::setParam(int index, float value) { ctl_.set(index, value); }

int Eddy::grainsSounding() const {
    int n = 0;
    for (const Grain& g : grains_) n += g.on ? 1 : 0;
    return n;
}

// ---- once a control period ----

// The delay, the grain's length and period, and the window, from the controls and the tempo.
void Eddy::readTiming(const HostClock& clock, bool snap) {
    const float sr = sampleRate_;
    const float* s = ctl_.smooth;
    if (ctl_.target[kTime] != timeFor_) {
        timeFor_ = ctl_.target[kTime];
        timeFrames_ = expMap(kMinTimeMs, kMaxTimeMs, timeFor_) * 0.001f * sr;
    }
    if (s[kSize] != sizeFor_) {
        sizeFor_ = s[kSize];
        len_ = expMap(kMinSizeMs, kMaxSizeMs, sizeFor_) * 0.001f * sr;
    }
    if (s[kDensity] != densityFor_) {
        densityFor_ = s[kDensity];
        density_ = expMap(kMinDensity, kMaxDensity, densityFor_);
    }
    if (s[kScatter] != scatterFor_) {
        scatterFor_ = s[kScatter];
        scatter_ = scatterFor_ * scatterFor_ * kMaxScatterSec * sr;
    }
    if (s[kTone] != toneFor_ || snap) {
        toneFor_ = s[kTone];
        low_.setCutoff(expMap(300.f, 20000.f, toneFor_), sr);
    }

    // A beat in frames, as the tape runs: at half speed its notes are twice as long.
    double rate = clock.playing ? std::fabs((double)clock.tapeRate) : 1.0;
    if (!(rate > 0.05)) rate = 1.0;
    const double beat = 60.0 * (double)sr / ((double)fx::safeBpm(clock.bpm) * rate);

    const int sync = stepOf(ctl_.target[kSync], kSyncs);
    synced_ = sync > 0;
    double delay = synced_ ? kSyncBeats[sync] * beat : (double)timeFrames_;
    const double longest = (double)(kMaxTimeMs * 0.001f * sr);
    while (delay > longest) delay *= 0.5;   // too long for the line: an octave of time shorter
    if (delay < (double)kNearest) delay = (double)kNearest;
    delay_ = (float)(int)(delay + 0.5);     // whole frames: a grain at its own pitch is then a copy

    const int step = stepOf(ctl_.target[kClock], kClocks);
    period_ = step > 0 ? (float)(kClockBeats[step] * beat) : len_ / density_;
    const float edge = clamp(kEdgeSec * sr / len_, 0.f, 0.5f);
    edge_ = edge + (0.5f - edge) * s[kShape];
}

float Eddy::window(float x) const {
    if (x <= 0.f || x >= 1.f) return 0.f;
    const float left = x < 0.5f ? x : 1.f - x;
    return left < edge_ ? smooth(left / edge_) : 1.f;
}

// A grain's gain, so that the cloud is as loud as what went in: grains that are copies in step
// add up as sound does, others as noise does. A cloud thinner than one grain at a time is left
// alone: each piece comes back as loud as it was.
float Eddy::level() const {
    const float* s = ctl_.smooth;
    float at = len_ / period_ * (1.f - s[kGaps]);
    if (at > kMaxDensity) at = kMaxDensity;
    const float mean = 1.f - edge_, square = 1.f - 1.258f * edge_;   // of the window
    float same = fastExp2(-scatter_ / (0.001f * sampleRate_)) * (1.f - s[kReverse]);
    if (stepOf(ctl_.target[kInterval], kIntervals) > 0) same *= 1.f - s[kShare];
    const float power = lerp(at * square, at * mean * at * mean, same);
    return power > 1.f ? 1.f / std::sqrt(power) : 1.f;
}

// A grain that is `age` frames old at the start of the period under way.
void Eddy::spawn(uint32_t key, float age) {
    const float* s = ctl_.smooth;
    if (choose(key, kSkip) < s[kGaps]) return;
    Grain* slot = nullptr;
    for (Grain& g : grains_) {
        if (!g.on) {
            slot = &g;
            break;
        }
    }
    if (!slot) return;   // a grain too many: the cloud is thick enough
    Grain g;
    const int interval = stepOf(ctl_.target[kInterval], kIntervals);
    float ratio = 1.f;
    if (interval > 0 && choose(key, kMoved) < s[kShare]) {
        const float st = kMoves[interval][hashOf(key, kWhich) >> 30];
        ratio = semitonesToRatio(st);
        g.moved = st > 0.f ? 1 : -1;
    }
    const bool back = choose(key, kWay) < s[kReverse];
    float len = len_;
    if (len > 8.f * period_) len = 8.f * period_;
    if (len < 4.f * (float)kPeriod) len = 4.f * (float)kPeriod;
    if (age >= len) return;

    // How far back: one delay, or as far as the grain needs to find all of itself recorded.
    float back0 = delay_;
    const float need = (back ? ratio * len : (ratio > 1.f ? (ratio - 1.f) * len : 0.f)) + kNearest;
    if (need > back0) back0 = synced_ ? delay_ * (float)(int)(need / delay_ + 0.999f) : need;
    const float top = (float)(mask_ + 1u) - len - kNearest;
    float reach = scatter_;
    if (back0 + reach > top) reach = top > back0 ? top - back0 : 0.f;
    if (back0 > top) back0 = top;
    back0 += reach * choose(key, kWhere);
    // Read back by this much at the period's first frame, against the head there.
    float d = back ? back0 - ratio * len + (1.f + ratio) * age : back0 + (1.f - ratio) * age;
    if (ratio == 1.f) d = (float)(int)(d + 0.5f);   // whole frames: read as it is
    const int di = (int)d;
    g.frac = d > (float)di ? 1.f - (d - (float)di) : 0.f;
    g.at = w_ - (uint32_t)di - (g.frac > 0.f ? 1u : 0u);
    g.inc = back ? -ratio : ratio;
    g.age = age;
    g.len = len;
    g.invLen = 1.f / len;
    const float angle = (s[kSpread] * (2.f * choose(key, kPan) - 1.f) + 1.f) * 0.125f;   // turns, 0..0.25
    const float gain = 1.41421356f * level();
    g.gl = gain * fastSin01(0.25f - angle);
    g.gr = gain * fastSin01(angle);
    g.w0 = window(age * g.invLen);
    g.w1 = window((age + (float)kPeriod) * g.invLen);
    g.last = age + (float)kPeriod >= len;
    g.on = true;
    *slot = g;
}

// The grains that begin in the period just gone by, each as old as it is by now.
void Eddy::bearGrains(const HostClock& clock, int offset) {
    if (clock.playing != playing_) {
        // Where the tape starts, the count starts: a tape played from here is always the same.
        playing_ = clock.playing;
        count_ = 0;
        seed_ = playing_ ? (uint32_t)(uint64_t)floorOf(clock.beat * 8.0 + 0.5) * 0x3b1f9c27u : 0x51170000u;
        untilGrain_ = 0.0;
    }
    const int step = stepOf(ctl_.target[kClock], kClocks);
    if (step > 0 && playing_ && std::fabs((double)clock.tapeRate) > 0.05) {
        // On the tape's grid: a line passed less than a period ago (whichever way it runs).
        const double line = kClockBeats[step];
        const double perFrame = clock.bpm * (double)clock.tapeRate / (60.0 * (double)sampleRate_);
        const double x = fx::beatAt(clock, offset, sampleRate_) / line;
        int64_t index = floorOf(x);
        double past = x - (double)index;
        if (perFrame < 0.0 && past > 0.0) {
            ++index;
            past = 1.0 - past;
        }
        const double age = past * line / std::fabs(perFrame);
        const bool born = age < (double)kPeriod && !bornLast_;
        if (born) spawn((uint32_t)(uint64_t)index * 0x3b1f9c27u + 0x7a3d5e1bu, (float)age);
        bornLast_ = born;
        untilGrain_ = 0.0;
        return;
    }
    bornLast_ = false;
    const float uneven = step > 0 ? 0.f : 0.9f * ctl_.smooth[kScatter];
    while (untilGrain_ <= 0.0) {
        const uint32_t key = seed_ + count_++ * 0x9e3779b9u;
        spawn(key, (float)-untilGrain_);
        const double next = (double)(period_ * (1.f + uneven * (2.f * choose(key, kWhen) - 1.f)));
        untilGrain_ += next > 16.0 ? next : 16.0;
    }
    untilGrain_ -= (double)kPeriod;
}

void Eddy::controlTick(const HostClock& clock, int offset, bool snap) {
    ctl_.tick(paramCoef_, snap, 16);
    const float* s = ctl_.smooth;
    readTiming(clock, snap);

    if (snap) {
        // Asleep: nothing sounds, and what sounds next starts afresh.
        for (Grain& g : grains_) g.on = false;
        untilGrain_ = 0.0;
        bornLast_ = playing_ = false;
    } else {
        for (Grain& g : grains_) {
            if (!g.on) continue;
            if (g.last) {
                g.on = false;
                continue;
            }
            const float x = g.frac + g.inc * (float)kPeriod;
            const int whole = (int)fx::floorNb(x);
            g.at += (uint32_t)whole;
            g.frac = x - (float)whole;
            g.age += (float)kPeriod;
            g.w0 = g.w1;
            g.w1 = window((g.age + (float)kPeriod) * g.invLen);
            if (g.age + (float)kPeriod >= g.len) {
                g.last = true;
                g.w1 = 0.f;
            }
        }
        bearGrains(clock, offset);
    }

    const bool frozen = stepOf(ctl_.target[kFreeze], 2) == 1;
    if (frozen != frozen_) {
        frozen_ = frozen;
        if (frozen) {
            // Whole delays, so that a rhythm in the line goes on as it was.
            const uint32_t d = (uint32_t)delay_;
            const uint32_t least = (uint32_t)(kLoopSec * sampleRate_);
            loop_ = d * ((least + d - 1u) / d);
            if (loop_ > mask_ - 64u) loop_ = d;
        }
    }
    if (snap) hold_ = frozen_ ? 1.f : 0.f;

    fb_.to(s[kFeedback], snap);
    if (s[kMix] != lastMix_) {
        lastMix_ = s[kMix];
        fx::mixGains(s[kMix], mixDry_, mixWet_);
    }
    dry_.to(mixDry_, snap);
    wet_.to(mixWet_, snap);
    through_ = dry_.value == 1.f && dry_.step == 0.f && wet_.value == 0.f && wet_.step == 0.f;

    wetPow_ += (wetAcc_ * (0.5f / (float)kPeriod) - wetPow_) * powCoef_;
    wetAcc_ = 0.f;
}

// ---- the audio ----

// One grain over frames [first, first + n) of the period, added to the output. The line is read
// before the chunk is written, and no grain reads nearer the head than that allows.
template <bool kFull>
void Eddy::play(const Grain& g, int first, int n0, float* outL, float* outR) const {
    const int n = kFull ? kPeriod : n0;
    const float dw = (g.w1 - g.w0) * (1.f / (float)kPeriod);
    float w[kPeriod], yl[kPeriod], yr[kPeriod];
    for (int t = 0; t < n; ++t) w[t] = g.w0 + dw * (float)(first + t + 1);

    // The stretch of line the whole period needs, in one piece: [low - 1, low + kSpan).
    constexpr int kSpan = 2 * kPeriod + 4;
    float scratch[2 * kSpan];
    const float reach = g.inc * (float)(kPeriod - 1);
    const int low = g.inc < 0.f ? (int)fx::floorNb(g.frac + reach) : 0;
    const uint32_t from = (g.at + (uint32_t)(low - 1)) & mask_;
    const float* line;
    if (from + (uint32_t)kSpan <= mask_ + 1u) {
        line = &buf_[2u * (size_t)from];
    } else {
        for (uint32_t k = 0; k < (uint32_t)kSpan; ++k) {
            const uint32_t i = (from + k) & mask_;
            scratch[2 * k] = buf_[2u * (size_t)i];
            scratch[2 * k + 1] = buf_[2u * (size_t)i + 1u];
        }
        line = scratch;
    }
#if defined(__GNUC__)
    __builtin_prefetch(&buf_[2u * (size_t)((from + (uint32_t)(int)(g.inc * 24.f)) & mask_)], 0, 3);
#endif

    if (g.inc == 1.f) {
        const float* p = line + 2 * (1 + first);
        for (int t = 0; t < n; ++t) {
            yl[t] = p[2 * t];
            yr[t] = p[2 * t + 1];
        }
    } else if (g.inc == -1.f) {
        const float* p = line + 2 * (1 - low - first);
        for (int t = 0; t < n; ++t) {
            yl[t] = p[-2 * t];
            yr[t] = p[1 - 2 * t];
        }
    } else {
        int32_t at[kPeriod];
        float f[kPeriod], a[2][kPeriod], b[2][kPeriod], c[2][kPeriod], d[2][kPeriod];
        const float x0 = g.frac - (float)low;   // so that every place is at or above 0
        for (int t = 0; t < n; ++t) {
            const float x = x0 + g.inc * (float)(first + t);
            at[t] = (int32_t)x;
            f[t] = x - (float)at[t];
        }
        for (int t = 0; t < n; ++t) {
            const float* q = line + 2 * at[t];
            a[0][t] = q[0];
            a[1][t] = q[1];
            b[0][t] = q[2];
            b[1][t] = q[3];
            c[0][t] = q[4];
            c[1][t] = q[5];
            d[0][t] = q[6];
            d[1][t] = q[7];
        }
        float* const y[2] = {yl, yr};
        for (int ch = 0; ch < 2; ++ch) {
            float res[kPeriod];
            for (int t = 0; t < n; ++t) res[t] = hermite4(a[ch][t], b[ch][t], c[ch][t], d[ch][t], f[t]);
            for (int t = 0; t < n; ++t) y[ch][t] = res[t];
        }
    }
    const float gl = g.gl, gr = g.gr;
    for (int t = 0; t < n; ++t) outL[t] += yl[t] * w[t] * gl;
    for (int t = 0; t < n; ++t) outR[t] += yr[t] * w[t] * gr;
}

template <bool kFull>
void Eddy::chunk(float* left, float* right, int n0, int first, float& peak) {
    const int n = kFull ? kPeriod : n0;
    float kf[kPeriod];
    fx::periodFrames(kf, first, n);

    // ---- the grains ----
    float wl[kPeriod], wr[kPeriod];
    for (int t = 0; t < n; ++t) wl[t] = wr[t] = 0.f;
    for (const Grain& g : grains_)
        if (g.on) play<kFull>(g, first, n, wl, wr);
    {
        fx::OnePoleDf2 low = low_, high = high_;
        for (int t = 0; t < n; ++t) {
            const fx::Lanes y = high.highpass(low.lowpass(fx::lanes(wl[t], wr[t])));
            wl[t] = y[0];
            wr[t] = y[1];
        }
        low_ = low;
        high_ = high;
    }
    for (int t = 0; t < n; ++t) wl[t] = hold2(wl[t]);
    for (int t = 0; t < n; ++t) wr[t] = hold2(wr[t]);

    // ---- the line ----
    float rl[kPeriod], rr[kPeriod];
    for (int t = 0; t < n; ++t) {
        const float fb = fb_.at(kf[t]);
        rl[t] = hold2(left[t] + fb * wl[t]);
        rr[t] = hold2(right[t] + fb * wr[t]);
    }
    if (frozen_ || hold_ > 0.f) {
        const float step = frozen_ ? kHoldFade : -kHoldFade;
        float h = hold_;
        for (int t = 0; t < n; ++t) {
            h = clamp(h + step, 0.f, 1.f);
            const size_t i = 2u * (size_t)((w_ + (uint32_t)t - loop_) & mask_);
            if (h >= 1.f) {
                rl[t] = buf_[i];
                rr[t] = buf_[i + 1u];
            } else {
                rl[t] += h * (buf_[i] - rl[t]);
                rr[t] += h * (buf_[i + 1u] - rr[t]);
            }
        }
        hold_ = h;
    }
    float acc = wetAcc_;
    bool blank[kPeriod];
    for (int t = 0; t < n; ++t) {
        // Nothing that is not a number goes into the line, where it would go round for good.
        if (!(rl[t] == rl[t])) rl[t] = 0.f;
        if (!(rr[t] == rr[t])) rr[t] = 0.f;
        const size_t i = 2u * (size_t)((w_ + (uint32_t)t) & mask_);
        buf_[i] = rl[t];
        buf_[i + 1u] = rr[t];
        acc += wl[t] * wl[t] + wr[t] * wr[t];
        blank[t] = left[t] == 0.f && right[t] == 0.f && std::fabs(rl[t]) + std::fabs(rr[t]) < kQuiet &&
                   std::fabs(wl[t]) + std::fabs(wr[t]) < kQuiet;
    }
    wetAcc_ = acc;
    w_ += (uint32_t)n;

    // ---- out ----
    if (!through_) {
        for (int t = 0; t < n; ++t) {
            const float dry = dry_.at(kf[t]), wet = wet_.at(kf[t]);
            left[t] = left[t] * dry + wl[t] * wet;
            right[t] = right[t] * dry + wr[t] * wet;
        }
    }
    float pk = peak;
    for (int t = 0; t < n; ++t) {
        const float al = std::fabs(left[t]), ar = std::fabs(right[t]);
        pk = al > pk ? al : pk;
        pk = ar > pk ? ar : pk;
    }
    peak = pk;
    for (int t = (int)(frames_ & 1u); t < n; t += 2) scope_.push(0.5f * (left[t] + right[t]));
    frames_ += (uint32_t)n;
    const int q = fx::quietAfter(quietRun_, blank, n);
    quietRun_ = q < quietNeed_ ? q : quietNeed_;
}

void Eddy::run(float* left, float* right, int n, int first, float& peak) {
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

void Eddy::process(float* left, float* right, int frames, const HostClock& clock) {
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

void Eddy::publish(LiveState& out) const {
    const float ms = delay_ * 1000.f / sampleRate_;
    out.v[kLiveTime] = clamp(fastLog2(ms / kMinTimeMs) / fastLog2(kMaxTimeMs / kMinTimeMs), 0.f, 1.f);
    out.v[kLiveCount] = (float)grainsSounding() * (1.f / (float)kGrains);
    out.v[kLiveFrozen] = hold_;
    out.v[kLiveWet] = fx::level60(std::sqrt(wetPow_ > 0.f ? wetPow_ : 0.f));
    int shown = 0;
    for (const Grain& g : grains_) {
        if (!g.on || shown >= kLiveGrainCount) continue;
        const float where = clamp((float)((w_ - g.at) & mask_) / (float)(mask_ + 1u), 0.001f, 1.f);
        const float cls = g.moved > 0 ? 1.f : (g.moved < 0 ? 2.f : 0.f);
        out.v[kLiveGrains + 2 * shown] = g.inc < 0.f ? -where : where;
        out.v[kLiveGrains + 2 * shown + 1] = (cls + 0.99f * clamp(g.w0, 0.f, 1.f)) * (1.f / 3.f);
        ++shown;
    }
    for (; shown < kLiveGrainCount; ++shown) out.v[kLiveGrains + 2 * shown] = out.v[kLiveGrains + 2 * shown + 1] = 0.f;
    scope_.copyTo(out.scope, -1.f, 1.f);
    out.level = peak_ < 1.f ? peak_ : 1.f;
    out.voices = 0;
    out.lastNote = 0;
}

}  // namespace nr
