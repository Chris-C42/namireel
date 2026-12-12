// SPDX-License-Identifier: GPL-3.0-or-later
// Helpers shared by the tests of Shingle, Halyard, and Drift.
#pragma once

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "../engine_test_util.h"
#include "core/types.h"
#include "engines/module.h"

namespace nrtest {

// Where the bundled starter samples live in the source tree.
inline std::string bundledSamplesDir() { return std::string(NR_TEST_DATA_DIR) + "/../../assets/samples"; }

// Loads the bundled samples into the shared library once, before any test runs (see
// test_drift.cpp). The generic tests in test_modules.cpp then find a library like the app's.
int loadBundledSamples();

// Sets every parameter of an instrument to its default.
inline void setDefaults(nr::Instrument& inst) {
    for (int i = 0; i < nr::kParamsPerModule; ++i) {
        const nr::ParamInfo* p = nr::paramAt(inst.info(), i);
        inst.setParam(i, p ? p->def : 0.f);
    }
}

// The normalised value that shows `shown` on a parameter (inverse of shownValue).
inline float valueFor(const nr::ParamInfo& p, double shown) {
    if (p.curve == nr::ParamCurve::Exp) return (float)(std::log(shown / p.lo) / std::log((double)p.hi / p.lo));
    return (float)((shown - p.lo) / ((double)p.hi - p.lo));
}

// A step-by-step value for a stepped parameter.
inline float stepValue(int step, int steps) { return steps > 1 ? (float)step / (float)(steps - 1) : 0.f; }

inline double noteHz(double note) { return 440.0 * std::pow(2.0, (note - 69.0) / 12.0); }

inline double cents(double hz, double ref) { return 1200.0 * std::log2(hz / ref); }

// The largest change between neighbouring samples within [from, to).
inline float maxStep(const std::vector<float>& x, size_t from, size_t to) {
    if (to > x.size()) to = x.size();
    float m = 0.f;
    for (size_t i = from + 1; i < to; ++i) m = std::fmax(m, std::fabs(x[i] - x[i - 1]));
    return m;
}

// A four-pole low-pass (two critically damped two-pole sections) for test analysis.
inline std::vector<float> lowpass(const std::vector<float>& x, double hz, double sampleRate = 48000.0) {
    std::vector<float> y(x.size());
    const double a = std::exp(-2.0 * kTestPi * hz / sampleRate);
    double s1 = 0, s2 = 0, s3 = 0, s4 = 0;
    for (size_t i = 0; i < x.size(); ++i) {
        s1 = x[i] + a * (s1 - x[i]);
        s2 = s1 + a * (s2 - s1);
        s3 = s2 + a * (s3 - s2);
        s4 = s3 + a * (s4 - s3);
        y[i] = (float)s4;
    }
    return y;
}

// The fundamental of a periodic stretch, refined from an expected frequency: the lag of the
// largest normalised autocorrelation near the expected period, with parabolic interpolation.
inline double periodHz(const std::vector<float>& x, size_t from, size_t to, double expectHz, double sampleRate = 48000.0) {
    if (to > x.size()) to = x.size();
    const double expect = sampleRate / expectHz;
    const int lo = (int)(expect * 0.94), hi = (int)(expect * 1.06) + 2;
    const size_t n = to - from - (size_t)hi;
    auto corr = [&](int lag) {
        double s = 0, ea = 0, eb = 0;
        for (size_t i = 0; i < n; ++i) {
            const double a = x[from + i], b = x[from + i + (size_t)lag];
            s += a * b;
            ea += a * a;
            eb += b * b;
        }
        return s / std::sqrt(ea * eb + 1e-30);
    };
    int best = lo;
    double bestC = -2.0;
    std::vector<double> c((size_t)(hi - lo + 2));
    for (int lag = lo - 1; lag <= hi; ++lag) {
        c[(size_t)(lag - lo + 1)] = corr(lag);
    }
    for (int lag = lo; lag < hi; ++lag) {
        const double v = c[(size_t)(lag - lo + 1)];
        if (v > bestC) {
            bestC = v;
            best = lag;
        }
    }
    const double ym = c[(size_t)(best - lo)], y0 = c[(size_t)(best - lo + 1)], yp = c[(size_t)(best - lo + 2)];
    const double den = ym - 2.0 * y0 + yp;
    const double shift = den != 0.0 ? 0.5 * (ym - yp) / den : 0.0;
    return sampleRate / ((double)best + shift);
}

// Spectral centroid (Hz) of a stretch, from a Hann-windowed DFT up to `maxHz`.
inline double centroid(const std::vector<float>& x, size_t from, size_t to, double maxHz = 12000.0, double sampleRate = 48000.0) {
    if (to > x.size()) to = x.size();
    const size_t n = to - from;
    const int bins = (int)(maxHz * (double)n / sampleRate);
    double num = 0.0, den = 0.0;
    std::vector<double> w(n);
    for (size_t i = 0; i < n; ++i) w[i] = (0.5 - 0.5 * std::cos(2.0 * kTestPi * (double)i / (double)n)) * x[from + i];
    for (int k = 1; k < bins; ++k) {
        double re = 0.0, im = 0.0;
        const double step = 2.0 * kTestPi * (double)k / (double)n;
        // Rotate a phasor instead of calling sin/cos per sample.
        double cr = 1.0, ci = 0.0;
        const double sr = std::cos(step), si = -std::sin(step);
        for (size_t i = 0; i < n; ++i) {
            re += w[i] * cr;
            im += w[i] * ci;
            const double t = cr * sr - ci * si;
            ci = cr * si + ci * sr;
            cr = t;
        }
        const double mag = std::sqrt(re * re + im * im);
        num += mag * (double)k * sampleRate / (double)n;
        den += mag;
    }
    return den > 0.0 ? num / den : 0.0;
}

// Time (seconds) after the loudest 5 ms window for the level to fall `db` decibels, in 5 ms
// RMS windows; -1 when it never does.
inline double fallTime(const std::vector<float>& x, double db, double sampleRate = 48000.0) {
    const size_t win = (size_t)(0.005 * sampleRate);
    std::vector<double> lv;
    for (size_t at = 0; at + win <= x.size(); at += win) lv.push_back(rms(x, at, at + win));
    size_t top = 0;
    for (size_t i = 0; i < lv.size(); ++i)
        if (lv[i] > lv[top]) top = i;
    const double floorLevel = lv[top] * std::pow(10.0, -db / 20.0);
    for (size_t i = top; i < lv.size(); ++i)
        if (lv[i] < floorLevel) return (double)(i - top) * 0.005;
    return -1.0;
}

// Renders in calls of whatever lengths `cuts` gives (1..64), for the block-split property.
template <typename Cut>
inline Stereo renderCut(nr::Instrument& inst, int frames, Cut&& cut) {
    Stereo out = silence(frames);
    int at = 0;
    while (at < frames) {
        int n = cut();
        if (n > frames - at) n = frames - at;
        inst.render(&out.l[(size_t)at], &out.r[(size_t)at], n, nr::HostClock());
        at += n;
    }
    return out;
}

}  // namespace nrtest
