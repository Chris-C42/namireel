// SPDX-License-Identifier: GPL-3.0-or-later
// Small pieces shared by the effects in engines/fx: the control grid, smoothed controls,
// ramps, the dry/wet law, branch-free shapers, a delay line with chunk-at-a-time reads,
// one-pole filters (also two channels in one vector), tempo locking for LFOs, noise, and the
// scope ring. (Kept here rather than in dsp/, which belongs to the toolkit.)
//
// Every effect here follows the same timing rule as Cove: control-rate work happens on a
// fixed 16-frame grid counted from reset(), and everything between two grid points moves in
// straight per-sample ramps, evaluated in closed form, that land exactly on their targets.
// The output then depends only on which frame each call and parameter change lands on,
// never on how the host cuts the stream into process() calls.
//
// Effects do their work a grid period (a "chunk") at a time, in short loops over the chunk.
// With a whole period the loop counts are constants, which lets GCC vectorise them at -O2;
// several helpers take the count as a template argument for that reason.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "core/types.h"
#include "dsp/delay.h"
#include "dsp/fastmath.h"
#include "engines/module.h"

namespace nr {
namespace fx {

constexpr int kPeriod = 16;        // frames between control ticks
constexpr float kQuiet = 1e-7f;    // -140 dB: anything below counts as nothing

inline float wrap01(float x) {
    if (x >= 1.f) return x - 1.f;
    if (x < 0.f) return x + 1.f;
    return x;
}

// Wraps any phase difference into [-0.5, 0.5).
inline float wrapHalf(float x) {
    int i = (int)(x + 0.5f);
    if ((float)i > x + 0.5f) --i;
    return x - (float)i;
}

// Branch-free shapers. The compiler will not vectorise a loop with a clamp in it (a clamp
// is a branch at -O2), and a clamp that is hit half the time costs a mispredicted branch on
// every other sample, so the hot loops use these instead.
//
// A smooth saturator, x / sqrt(1 + x^2): odd, slope 1 at zero, never past +-1, close to tanh
// (0.71 at 1, 0.95 at 3). For |x| up to about 1e19.
inline float smoothSat(float x) { return x / std::sqrt(1.f + x * x); }

// clamp(x, -c, c) as (|x + c| - |x - c|) / 2. Exact at and beyond the limits; inside them
// it can be off by one rounding of c (about 1e-7 c).
inline float clampSym(float x, float c) { return 0.5f * (std::fabs(x + c) - std::fabs(x - c)); }

// floor(x) for |x| below 2^31, with the correction for negative numbers done as arithmetic.
inline float floorNb(float x) {
    const int i = (int)x;
    return (float)(i - (int)((float)i > x));
}

// A level (linear, >= 0) on a 60 dB scale for scenes: 0 at -60 dBFS or below, 1 at 0 dBFS.
inline float level60(float linear) {
    if (!(linear > 0.001f)) return 0.f;
    return clamp(1.f + gainToDb(linear) * (1.f / 60.f), 0.f, 1.f);
}

// The equal-power dry/wet law used by every effect: mix 0 is the input alone (dry exactly 1,
// wet exactly 0), mix 1 is the effect alone.
inline void mixGains(float mix, float& dry, float& wet) {
    if (!(mix > 0.f)) {
        dry = 1.f;
        wet = 0.f;
        return;
    }
    if (mix >= 1.f) {
        dry = 0.f;
        wet = 1.f;
        return;
    }
    dry = fastSin01(0.25f - 0.25f * mix);
    if (dry > 1.f) dry = 1.f;
    wet = fastSin01(0.25f * mix);
}

// A value that runs in a straight line from the last target to the next over one control
// period. `value` is where it starts the period; at(k) is its value on the period's k-th frame
// (k = 1..16), worked out in closed form so it is the same however the period is cut into
// calls. to() starts the next period exactly on the previous target, so nothing drifts and a
// value that stops moving is exactly its target.
struct Ramp {
    float value = 0.f, step = 0.f, target = 0.f;
    void snap(float v) { value = target = v; step = 0.f; }
    void to(float t, bool snapNow) {
        if (snapNow) {
            snap(t);
            return;
        }
        value = target;
        target = t;
        step = (t - value) * (1.f / (float)kPeriod);
    }
    float at(float k) const { return value + k * step; }
    bool still() const { return step == 0.f; }
};

// Frame numbers within the period, 1-based, for Ramp::at(): k[t] = first + t + 1.
inline void periodFrames(float* k, int first, int n) {
    for (int t = 0; t < n; ++t) k[t] = (float)(first + t + 1);
}

// The controls as set by the host and as smoothed at control rate.
struct Controls {
    float target[kParamsPerModule];
    float smooth[kParamsPerModule];

    void init(const ModuleInfo& info) {
        for (int i = 0; i < kParamsPerModule; ++i) {
            const ParamInfo* p = paramAt(info, i);
            target[i] = smooth[i] = p ? p->def : 0.f;
        }
    }
    void set(int index, float value) {
        if (index < 0 || index >= kParamsPerModule) return;
        if (!(value >= 0.f)) value = 0.f;  // also catches NaN
        if (value > 1.f) value = 1.f;
        target[index] = value;
    }
    // One control tick for the first `count` controls: continuous controls follow their
    // targets (coef per tick); with snap they jump. Stepped controls are read from target[]
    // directly by the effects.
    void tick(float coef, bool snapNow, int count = kParamsPerModule) {
        for (int i = 0; i < count; ++i) {
            const float d = target[i] - smooth[i];
            if (snapNow || (d < 1e-5f && d > -1e-5f)) smooth[i] = target[i];
            else smooth[i] += d * coef;
        }
    }
};

// A delay line with whole, linear, and Hermite reads. The buffer is a power of two long.
// Delays count back from the write position as in DelayLine: read(1) is the newest sample.
//
// The reads take an optional whole-sample `shift` that moves the head they count from: +s
// reads as if s fewer samples had been written (for reading a chunk ahead before writing
// it), -s as if s more had. Keeping it apart from the fractional delay keeps the rounding of
// the delay the same however a stream is cut into chunks.
//
// Lines written in step all have the same write index, and lines whose lengths are powers
// of two then write into the same cache set every sample, which thrashes a small cache. Give
// each line of an effect its own `start` in clear() to spread them out.
class Line {
public:
    void prepare(int maxDelaySamples) {
        if (maxDelaySamples < 8) maxDelaySamples = 8;
        maxDelay_ = maxDelaySamples;
        maxDelayF_ = (float)maxDelaySamples;
        size_t size = 16;
        while (size < (size_t)maxDelaySamples + 8) size <<= 1;
        buf_.assign(size, 0.f);
        mask_ = (uint32_t)(size - 1);
        w_ = 0;
    }
    void clear(uint32_t start = 0) {
        if (!buf_.empty()) std::memset(buf_.data(), 0, buf_.size() * sizeof(float));
        w_ = start;
    }
    int maxDelay() const { return maxDelay_; }
    int size() const { return (int)buf_.size(); }

    void write(float x) {
        buf_[w_ & mask_] = x;
        ++w_;
    }
    // Writes n samples in order.
    void writeBlock(const float* x, int n) {
        const uint32_t at = w_ & mask_;
        const uint32_t room = mask_ + 1u - at;
        fetchAhead(at, n, true);
        if ((uint32_t)n <= room) {
            std::memcpy(&buf_[at], x, (size_t)n * sizeof(float));
        } else {
            std::memcpy(&buf_[at], x, (size_t)room * sizeof(float));
            std::memcpy(&buf_[0], x + room, ((size_t)n - room) * sizeof(float));
        }
        w_ += (uint32_t)n;
    }
    float readInt(int delay) const { return buf_[(w_ - (uint32_t)delay) & mask_]; }

    // n consecutive samples, the first `delay` back from the head moved by `shift` (so
    // element t is readInt(delay) with the head at w + shift + t). Points into the buffer,
    // or copies into `scratch` (room for n) when the run wraps round its end.
    const float* run(int delay, int shift, int n, float* scratch) const {
        const uint32_t at = (w_ + (uint32_t)shift - (uint32_t)delay) & mask_;
        fetchAhead(at, n, false);
        if (at + (uint32_t)n <= mask_ + 1u) return &buf_[at];
        const uint32_t first = mask_ + 1u - at;
        std::memcpy(scratch, &buf_[at], (size_t)first * sizeof(float));
        std::memcpy(scratch + first, &buf_[0], ((size_t)n - first) * sizeof(float));
        return scratch;
    }

    // readLinear(delay, shift + t) for t = 0..n-1 with one fixed delay, added into out[]
    // scaled by `gain`. n <= kMaxRun.
    static constexpr int kMaxRun = 16;
    template <int kN = 0>
    void addLinearRun(float delay, int shift, int count, float gain, float* out) const {
        const int n = kN > 0 ? kN : count;
        delay = clamp(delay, 1.f, maxDelayF_);
        const int di = (int)delay;
        const float f = delay - (float)di;
        float scratch[kMaxRun + 1], res[kMaxRun];
        const float* s = run(di + 1, shift, n + 1, scratch);  // s[t] is one older than s[t + 1]
        // Into a local first: the compiler then knows the result cannot overlap the line.
        for (int t = 0; t < n; ++t) res[t] = s[t + 1] + f * (s[t] - s[t + 1]);
        for (int t = 0; t < n; ++t) out[t] += gain * res[t];
    }

    // Linear interpolation; delay held to [1, maxDelay]. A whole-number delay reads exactly.
    float readLinear(float delay, int shift = 0) const {
        delay = clamp(delay, 1.f, maxDelayF_);
        const int di = (int)delay;
        const float t = delay - (float)di;
        const uint32_t i = w_ + (uint32_t)shift - (uint32_t)di;
        const float a = buf_[i & mask_];
        const float b = buf_[(i - 1u) & mask_];
        return a + t * (b - a);
    }

    // readHermite(delay[t], t) for t = 0..n-1, into out[]: a run of moving taps read with
    // the head t ahead at frame t (a chunk read before it is written). The positions, the
    // gathering, and the interpolation each go in their own loop, so the arithmetic can run
    // several frames at once.
    //
    // The caller keeps every delay within [2, maxDelay] (there is no clamp here, which would
    // stop the loops being vectorised); a delay outside reads the wrong samples, never
    // outside the buffer. kN > 0 fixes the count at compile time (pass kN = n).
    template <int kN = 0>
    void hermiteRun(const float* delay, int count, float* out) const {
        const int n = kN > 0 ? kN : count;
        if (n <= 0) return;
        int idx[kMaxRun];
        float frac[kMaxRun], ym1[kMaxRun], y0[kMaxRun], y1[kMaxRun], y2[kMaxRun];
        for (int t = 0; t < n; ++t) {
            const int di = (int)delay[t];
            frac[t] = delay[t] - (float)di;
            idx[t] = t - di;
        }
        int drift = 0;  // zero when the whole-sample part of the delay holds for the whole run
        for (int t = 0; t < n; ++t) drift |= idx[t] - idx[0] - t;
        if (drift == 0) {
            // The usual case for a slow sweep: one contiguous stretch, s[t] = y2 of frame t.
            float scratch[kMaxRun + 3], res[kMaxRun];
            const float* s = run(0, idx[0] - 2, n + 3, scratch);
            for (int t = 0; t < n; ++t) res[t] = hermite4(s[t + 3], s[t + 2], s[t + 1], s[t], frac[t]);
            for (int t = 0; t < n; ++t) out[t] = res[t];
            return;
        }
        int lo = idx[0], hi = idx[0];
        for (int t = 1; t < n; ++t) {
            lo = idx[t] < lo ? idx[t] : lo;
            hi = idx[t] > hi ? idx[t] : hi;
        }
        const int span = hi - lo + 4;
        if (span <= kMaxSpan) {
            // A slowly moving tap: every sample it needs lies in one short stretch, read
            // once (s[j] is the sample at head + lo - 2 + j).
            float scratch[kMaxSpan];
            const float* s = run(0, lo - 2, span, scratch);
            for (int t = 0; t < n; ++t) {
                const int j = idx[t] - lo + 2;
                ym1[t] = s[j + 1];
                y0[t] = s[j];
                y1[t] = s[j - 1];
                y2[t] = s[j - 2];
            }
        } else {
            const float* buf = buf_.data();
            for (int t = 0; t < n; ++t) {
                const uint32_t i = w_ + (uint32_t)idx[t];
                ym1[t] = buf[(i + 1u) & mask_];
                y0[t] = buf[i & mask_];
                y1[t] = buf[(i - 1u) & mask_];
                y2[t] = buf[(i - 2u) & mask_];
            }
        }
        float res[kMaxRun];
        for (int t = 0; t < n; ++t) res[t] = hermite4(ym1[t], y0[t], y1[t], y2[t], frac[t]);
        for (int t = 0; t < n; ++t) out[t] = res[t];
    }
    static constexpr int kMaxSpan = 48;

    // Four-point Hermite; delay held to [2, maxDelay].
    float readHermite(float delay, int shift = 0) const {
        delay = clamp(delay, 2.f, maxDelayF_);
        const int di = (int)delay;
        const float t = delay - (float)di;
        const uint32_t i = w_ + (uint32_t)shift - (uint32_t)di;
        return hermite4(buf_[(i + 1u) & mask_], buf_[i & mask_], buf_[(i - 1u) & mask_], buf_[(i - 2u) & mask_], t);
    }

private:
    // A run of n samples from `at` has just been asked for; the next chunk will want the n
    // after it. An effect reads and writes dozens of lines a chunk, each a little further
    // on than last time, and together they are far bigger than a small processor's cache:
    // without a hint every one of those is a wait for memory (on the Brick Pro's Cortex-A53
    // about half of a reverb's time). Asking for the next stretch now lets it arrive while
    // this chunk is worked on. It changes no value.
    void fetchAhead(uint32_t at, int n, bool forWrite) const {
#if defined(__GNUC__)
        const float* next = &buf_[(at + 2u * (uint32_t)n - 1u) & mask_];
        if (forWrite) __builtin_prefetch(next, 1, 3);
        else __builtin_prefetch(next, 0, 3);
#else
        (void)at;
        (void)n;
        (void)forWrite;
#endif
    }

    std::vector<float> buf_;
    uint32_t mask_ = 0, w_ = 0;
    int maxDelay_ = 0;
    float maxDelayF_ = 0.f;
};

// A Schroeder allpass, v = x + g d, y = d - g v with d the line `delay` samples back, run
// over n <= delay samples at once: everything it reads was written before the chunk, so the
// reads come first and the arithmetic has no chain from one sample to the next. In place.
inline void allpassChunk(Line& line, int delay, float g, float* x, int n) {
    float scratch[kPeriod], v[kPeriod];
    const float* d = line.run(delay, 0, n, scratch);
    for (int t = 0; t < n; ++t) {
        v[t] = x[t] + g * d[t];
        x[t] = d[t] - g * v[t];
    }
    line.writeBlock(v, n);
}

// How many blank frames in a row there are once a chunk has run: the run so far grows by the
// whole chunk if every frame was blank, else restarts after the last frame that was not.
inline int quietAfter(int run, const bool* blank, int n) {
    for (int t = n - 1; t >= 0; --t)
        if (!blank[t]) return n - 1 - t;
    return run + n;
}

// The coefficients of a trapezoidal state-variable filter (as in dsp/filters.h), moving in
// per-sample ramps between control ticks: g = tan(pi fc / fs) and k = 1 / Q. The user works
// the normalising factor out per sample from them, so the filter stays exactly solved
// however fast the cutoff moves.
struct RampSvf {
    struct State {
        float s1 = 0.f, s2 = 0.f;
    };
    Ramp g, k;
};

// The bilinear (trapezoidal) one-pole, written in direct form, which leaves a short chain of
// operations from one sample to the next: low-pass y = b (x + x') + a y', high-pass
// y = c (x - x') + a y'. One object per output.
struct OnePoleDf {
    float b = 0.5f, c = 1.f, a = 0.f, x1 = 0.f, y1 = 0.f;
    void setCutoff(float hz, float sampleRate) {
        const float g = prewarp(hz, sampleRate);
        const float inv = 1.f / (1.f + g);
        b = g * inv;
        c = inv;
        a = (1.f - g) * inv;
    }
    void clear() { x1 = y1 = 0.f; }
    float lowpass(float x) {
        const float y = b * (x + x1) + a * y1;
        x1 = x;
        y1 = y;
        return y;
    }
    float highpass(float x) {
        const float y = c * (x - x1) + a * y1;
        x1 = x;
        y1 = y;
        return y;
    }
};

// Left and right side by side in one vector register (lanes 0 and 1; 2 and 3 idle), with
// GCC's vector extension, which all three of our compilers have and which becomes SSE on a
// PC and NEON on the handheld. Each lane does exactly the arithmetic a float would, so a
// filter run this way gives the same numbers as two run separately.
typedef float Lanes __attribute__((vector_size(16)));
inline Lanes lanes(float l, float r) {
    const Lanes v = {l, r, 0.f, 0.f};
    return v;
}
inline Lanes lanes(float x) {
    const Lanes v = {x, x, x, x};
    return v;
}

// OnePoleDf for two channels at once (one cutoff).
struct OnePoleDf2 {
    Lanes b = lanes(0.5f), c = lanes(1.f), a = lanes(0.f), x1 = lanes(0.f), y1 = lanes(0.f);
    void setCutoff(float hz, float sampleRate) {
        const float g = prewarp(hz, sampleRate);
        const float inv = 1.f / (1.f + g);
        b = lanes(g * inv);
        c = lanes(inv);
        a = lanes((1.f - g) * inv);
    }
    void clear() { x1 = y1 = lanes(0.f); }
    Lanes lowpass(Lanes x) {
        const Lanes y = b * (x + x1) + a * y1;
        x1 = x;
        y1 = y;
        return y;
    }
    Lanes highpass(Lanes x) {
        const Lanes y = c * (x - x1) + a * y1;
        x1 = x;
        y1 = y;
        return y;
    }
};

// First-order allpass coefficient that puts the -90 degree point at `hz`.
// H(z) = (a + z^-1) / (1 + a z^-1).
inline float allpassCoef(float hz, float sampleRate) {
    // (t - 1) / (t + 1) with t = tan(x) = n / d from the same continued fraction as fastTan:
    // (n - d) / (n + d), one division.
    const float x = kPi * clamp(hz / sampleRate, 0.00002f, 0.45f);
    const float y = x * x;
    const float n = x * (945.f + y * (y - 105.f)), d = 945.f + y * (15.f * y - 420.f);
    return (n - d) / (n + d);
}

// Keeps an LFO's phase locked to the tape while it plays.
//
// Free running, the phase advances by `inc` per tick. While the transport plays, the phase
// the tape says it should have (beat / beatsPerCycle) is chased: small errors are closed at
// once, a large one (a locate, a loop, a change of sync length) is closed at no more than
// `catchUp` cycles per tick, so a jump in the tape never makes the LFO jump.
inline float chasePhase(float phase, float inc, bool locked, double beat, double beatsPerCycle, float catchUp) {
    float next = wrap01(phase + inc);
    if (!locked) return next;
    double x = beat / beatsPerCycle;
    x -= (double)(int64_t)x;
    if (x < 0.0) x += 1.0;
    const float want = (float)x;
    const float err = wrapHalf(want - next);
    if (err > -0.002f && err < 0.002f) return want >= 1.f ? 0.f : want;
    return wrap01(next + clamp(err, -catchUp, catchUp));
}

// The beat at a frame `offset` frames into a call whose first frame is at clock.beat.
inline double beatAt(const HostClock& clock, int offset, float sampleRate) {
    return clock.beat + (double)offset * clock.bpm * (double)clock.tapeRate / (60.0 * (double)sampleRate);
}

// A sane tempo from whatever the host says.
inline float safeBpm(double bpm) {
    float b = (float)bpm;
    if (!(b >= 20.f)) b = 20.f;
    if (b > 400.f) b = 400.f;
    return b;
}

// 128 values, oldest first when read out.
struct ScopeRing {
    float v[128];
    uint32_t pos = 0;
    void clear() {
        for (float& x : v) x = 0.f;
        pos = 0;
    }
    void push(float x) {
        v[pos & 127u] = x;
        ++pos;
    }
    void copyTo(float* out, float lo, float hi) const {
        for (int k = 0; k < 128; ++k) out[k] = clamp(v[(pos + (uint32_t)k) & 127u], lo, hi);
    }
};

// A small white-noise source (xorshift32), separate from dsp/osc.h's so each effect can keep
// several independent streams with fixed seeds.
struct Rand {
    uint32_t s = 0x6d2b79f5u;
    void seed(uint32_t x) { s = x ? x : 0x6d2b79f5u; }
    uint32_t bits() {
        uint32_t x = s;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        s = x;
        return x;
    }
    float bipolar() { return (float)(int32_t)bits() * (1.f / 2147483648.f); }  // [-1, 1)
    float unit() { return (float)(bits() >> 8) * (1.f / 16777216.f); }          // [0, 1)
};

}  // namespace fx
}  // namespace nr
