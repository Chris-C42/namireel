// SPDX-License-Identifier: GPL-3.0-or-later
// Helpers shared by the engine tests.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "core/types.h"
#include "engines/module.h"

namespace nrtest {

constexpr double kTestPi = 3.14159265358979323846;

struct Stereo {
    std::vector<float> l, r;
    size_t frames() const { return l.size(); }
    void append(const Stereo& o) {
        l.insert(l.end(), o.l.begin(), o.l.end());
        r.insert(r.end(), o.r.begin(), o.r.end());
    }
    bool sameAs(const Stereo& o) const {
        return l.size() == o.l.size() && r.size() == o.r.size() &&
               (l.empty() || std::memcmp(l.data(), o.l.data(), l.size() * sizeof(float)) == 0) &&
               (r.empty() || std::memcmp(r.data(), o.r.data(), r.size() * sizeof(float)) == 0);
    }
};

// Renders `frames` frames in host-sized blocks (the last one may be short).
inline Stereo render(nr::Instrument& inst, int frames, const nr::HostClock& clock = nr::HostClock()) {
    Stereo out;
    out.l.assign((size_t)frames, 123.f);  // rubbish, to prove render replaces what is there
    out.r.assign((size_t)frames, -123.f);
    for (int at = 0; at < frames; at += nr::kBlock) {
        const int n = frames - at < nr::kBlock ? frames - at : nr::kBlock;
        inst.render(&out.l[(size_t)at], &out.r[(size_t)at], n, clock);
    }
    return out;
}

// Runs a stereo buffer through an effect in place, in host-sized blocks.
inline void process(nr::Effect& fx, Stereo& io, const nr::HostClock& clock = nr::HostClock()) {
    const int frames = (int)io.frames();
    for (int at = 0; at < frames; at += nr::kBlock) {
        const int n = frames - at < nr::kBlock ? frames - at : nr::kBlock;
        fx.process(&io.l[(size_t)at], &io.r[(size_t)at], n, clock);
    }
}

inline Stereo silence(int frames) {
    Stereo s;
    s.l.assign((size_t)frames, 0.f);
    s.r.assign((size_t)frames, 0.f);
    return s;
}

inline float peak(const std::vector<float>& x, size_t from = 0, size_t to = SIZE_MAX) {
    float p = 0.f;
    if (to > x.size()) to = x.size();
    for (size_t i = from; i < to; ++i) {
        const float a = std::fabs(x[i]);
        if (a > p) p = a;
    }
    return p;
}

inline float peak(const Stereo& s, size_t from = 0, size_t to = SIZE_MAX) {
    const float a = peak(s.l, from, to), b = peak(s.r, from, to);
    return a > b ? a : b;
}

inline double rms(const std::vector<float>& x, size_t from = 0, size_t to = SIZE_MAX) {
    if (to > x.size()) to = x.size();
    if (to <= from) return 0.0;
    double s = 0.0;
    for (size_t i = from; i < to; ++i) s += (double)x[i] * (double)x[i];
    return std::sqrt(s / (double)(to - from));
}

inline bool allFinite(const Stereo& s) {
    for (size_t i = 0; i < s.l.size(); ++i)
        if (!std::isfinite(s.l[i]) || !std::isfinite(s.r[i])) return false;
    return true;
}

// Frequency of a clean periodic signal between two frames, from its rising zero crossings.
inline double crossingHz(const std::vector<float>& x, size_t from, size_t to, double sampleRate = 48000.0) {
    double first = -1.0, last = -1.0;
    long count = 0;
    for (size_t i = from + 1; i < to && i < x.size(); ++i) {
        if (x[i - 1] < 0.f && x[i] >= 0.f) {
            const double at = (double)(i - 1) + (double)(-x[i - 1]) / (double)(x[i] - x[i - 1]);
            if (first < 0.0) first = at;
            last = at;
            ++count;
        }
    }
    if (count < 2) return 0.0;
    return (double)(count - 1) * sampleRate / (last - first);
}

// Amplitude of the component at `hz` between two frames (Hann windowed).
inline double toneAmplitude(const std::vector<float>& x, size_t from, size_t to, double hz, double sampleRate = 48000.0) {
    if (to > x.size()) to = x.size();
    const double n = (double)(to - from);
    double re = 0.0, im = 0.0, wsum = 0.0;
    for (size_t i = from; i < to; ++i) {
        const double k = (double)(i - from);
        const double w = 0.5 - 0.5 * std::cos(2.0 * kTestPi * k / n);
        const double ph = 2.0 * kTestPi * hz * k / sampleRate;
        re += w * x[i] * std::cos(ph);
        im += w * x[i] * std::sin(ph);
        wsum += w;
    }
    return 2.0 * std::sqrt(re * re + im * im) / wsum;
}

// The share of a signal's energy above `hz`, from a first-difference/one-pole split. Crude,
// but enough to say "brighter" or "duller".
inline double brightness(const std::vector<float>& x, size_t from, size_t to, double hz, double sampleRate = 48000.0) {
    if (to > x.size()) to = x.size();
    const double a = 1.0 - std::exp(-2.0 * kTestPi * hz / sampleRate);
    double lp = 0.0, low = 0.0, high = 0.0;
    for (size_t i = from; i < to; ++i) {
        lp += a * ((double)x[i] - lp);
        const double hp = (double)x[i] - lp;
        low += lp * lp;
        high += hp * hp;
    }
    return high / (low + high + 1e-30);
}

// A small repeatable random source for test scripts.
struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed ? seed : 1u) {}
    uint32_t next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    float unit() { return (float)(next() >> 8) * (1.f / 16777216.f); }  // 0..1
    float bipolar() { return 2.f * unit() - 1.f; }
    int below(int n) { return (int)(next() % (uint32_t)n); }
};

// The value a parameter shows for a normalised setting (what formatParam prints).
inline double shownValue(const nr::ParamInfo& p, float v) {
    if (p.curve == nr::ParamCurve::Exp) return (double)p.lo * std::pow((double)p.hi / (double)p.lo, (double)v);
    return (double)p.lo + ((double)p.hi - (double)p.lo) * (double)v;
}

}  // namespace nrtest
