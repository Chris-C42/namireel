// SPDX-License-Identifier: GPL-3.0-or-later
// Measurement helpers for the effect tests: signals, an FFT, decay times, correlation,
// spectral centroid, band envelopes, and click detection.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include <memory>

#include "../engine_test_util.h"
#include "core/types.h"
#include "engines/module.h"
#include "engines/registry.h"

namespace nrtest {

constexpr double kFs = 48000.0;

// A fresh effect from the built-in registry, prepared, with every control at its default.
inline std::unique_ptr<nr::Effect> makeFx(const char* id) {
    static nr::ModuleRegistry reg;
    static bool done = false;
    if (!done) {
        nr::registerBuiltinModules(reg);
        done = true;
    }
    std::unique_ptr<nr::Effect> fx(reg.makeEffect(id));
    if (!fx) return fx;
    fx->prepare(nr::kSampleRate);
    float defs[nr::kParamsPerModule];
    nr::defaultParams(fx->info(), defs);
    for (int i = 0; i < nr::kParamsPerModule; ++i) fx->setParam(i, defs[i]);
    return fx;
}

// The index of a parameter by its id, or -1.
inline int paramIndexOf(const nr::ModuleInfo& info, const char* id) {
    for (int i = 0; i < nr::kParamsPerModule; ++i) {
        const nr::ParamInfo* p = nr::paramAt(info, i);
        if (p && std::string(p->id) == id) return i;
    }
    return -1;
}

// Harmonic distortion of a tone at `hz`: the amplitude of harmonics 2..10 against the
// fundamental (root of the sum of squares).
inline double harmonicRatio(const std::vector<float>& x, size_t from, size_t to, double hz) {
    const double f = toneAmplitude(x, from, to, hz);
    double h = 0.0;
    for (int k = 2; k <= 10; ++k) {
        const double a = toneAmplitude(x, from, to, hz * k);
        h += a * a;
    }
    return std::sqrt(h) / (f + 1e-30);
}

// ---- signals -------------------------------------------------------------------------

inline void addSine(Stereo& s, double hz, float amp, size_t from = 0, size_t to = SIZE_MAX) {
    if (to > s.frames()) to = s.frames();
    for (size_t i = from; i < to; ++i) {
        const float v = amp * (float)std::sin(2.0 * kTestPi * hz * (double)i / kFs);
        s.l[i] += v;
        s.r[i] += v;
    }
}

inline void addNoise(Stereo& s, size_t at, size_t length, float amp, uint32_t seed = 1, bool stereo = false) {
    Rng rng(seed), rng2(seed * 7u + 3u);
    for (size_t i = at; i < at + length && i < s.frames(); ++i) {
        const float v = amp * rng.bipolar();
        s.l[i] += v;
        s.r[i] += stereo ? amp * rng2.bipolar() : v;
    }
}

// A snare-like hit: noise with a fast exponential decay (about 60 ms to -60 dB), plus a
// short 190 Hz body (or without it: just the rattle).
inline void addSnare(Stereo& s, size_t at, float amp, uint32_t seed = 5, bool body190 = true) {
    Rng rng(seed);
    for (size_t i = 0; i < 4800 && at + i < s.frames(); ++i) {
        const double t = (double)i / kFs;
        const double env = std::exp(-t / 0.009);
        const double body = body190 ? 0.6 * std::exp(-t / 0.02) * std::sin(2.0 * kTestPi * 190.0 * t) : 0.0;
        const float v = amp * (float)(env * rng.bipolar() + body);
        s.l[at + i] += v;
        s.r[at + i] += v;
    }
}

// Runs a whole buffer through an effect in calls of `block` frames (any size).
inline void processIn(nr::Effect& fx, Stereo& io, int block, const nr::HostClock& clock = nr::HostClock()) {
    const int frames = (int)io.frames();
    for (int at = 0; at < frames; at += block) {
        const int n = frames - at < block ? frames - at : block;
        fx.process(&io.l[(size_t)at], &io.r[(size_t)at], n, clock);
    }
}

inline Stereo slice(const Stereo& s, size_t from, size_t to) {
    Stereo out;
    if (to > s.frames()) to = s.frames();
    out.l.assign(s.l.begin() + (long)from, s.l.begin() + (long)to);
    out.r.assign(s.r.begin() + (long)from, s.r.begin() + (long)to);
    return out;
}

// ---- measurements --------------------------------------------------------------------

inline float biggestStep(const std::vector<float>& x, size_t from, size_t to) {
    float worst = 0.f;
    if (to > x.size()) to = x.size();
    for (size_t i = from + 1; i < to; ++i) worst = std::fmax(worst, std::fabs(x[i] - x[i - 1]));
    return worst;
}

inline double mean(const std::vector<float>& x, size_t from, size_t to) {
    if (to > x.size()) to = x.size();
    double s = 0.0;
    for (size_t i = from; i < to; ++i) s += x[i];
    return to > from ? s / (double)(to - from) : 0.0;
}

inline double correlation(const std::vector<float>& a, const std::vector<float>& b, size_t from, size_t to) {
    if (to > a.size()) to = a.size();
    double sab = 0.0, saa = 0.0, sbb = 0.0;
    for (size_t i = from; i < to; ++i) {
        sab += (double)a[i] * b[i];
        saa += (double)a[i] * a[i];
        sbb += (double)b[i] * b[i];
    }
    return sab / std::sqrt(saa * sbb + 1e-300);
}

// In-place radix-2 FFT; n must be a power of two.
inline void fft(std::vector<double>& re, std::vector<double>& im) {
    const size_t n = re.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * kTestPi / (double)len;
        const double wr = std::cos(ang), wi = std::sin(ang);
        for (size_t i = 0; i < n; i += len) {
            double cr = 1.0, ci = 0.0;
            for (size_t k = 0; k < len / 2; ++k) {
                const size_t a = i + k, b = i + k + len / 2;
                const double tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
                const double nr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = nr;
            }
        }
    }
}

// Power spectrum (|X|^2) of n samples from `from`, Hann windowed (or not, for an impulse
// response that starts at `from`); n a power of two. Bin k is k * fs / n Hz.
inline std::vector<double> powerSpectrum(const std::vector<float>& x, size_t from, size_t n, bool hann = true) {
    std::vector<double> re(n, 0.0), im(n, 0.0);
    for (size_t i = 0; i < n && from + i < x.size(); ++i) {
        const double w = hann ? 0.5 - 0.5 * std::cos(2.0 * kTestPi * (double)i / (double)n) : 1.0;
        re[i] = w * x[from + i];
    }
    fft(re, im);
    std::vector<double> p(n / 2);
    for (size_t k = 0; k < n / 2; ++k) p[k] = re[k] * re[k] + im[k] * im[k];
    return p;
}

inline double spectralCentroid(const std::vector<float>& x, size_t from, size_t n) {
    const std::vector<double> p = powerSpectrum(x, from, n);
    double num = 0.0, den = 0.0;
    for (size_t k = 1; k < p.size(); ++k) {
        const double hz = (double)k * kFs / (double)n;
        num += hz * p[k];
        den += p[k];
    }
    return den > 0.0 ? num / den : 0.0;
}

// Decay time from a decaying signal: Schroeder's backward integral of the energy of both
// channels from `from`, the slope fitted between -5 dB and -5 - span dB, extended to 60 dB.
// The integral stops at `to` (pick a stop before the noise floor matters).
inline double decayTime(const Stereo& s, size_t from, size_t to, double span = 20.0) {
    if (to > s.frames()) to = s.frames();
    std::vector<double> edc(to - from);
    double acc = 0.0;
    for (size_t i = to; i-- > from;) {
        acc += (double)s.l[i] * s.l[i] + (double)s.r[i] * s.r[i];
        edc[i - from] = acc;
    }
    const double total = edc[0];
    if (total <= 0.0) return 0.0;
    // Least-squares line through the dB curve between the two levels.
    double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
    long count = 0;
    for (size_t i = 0; i < edc.size(); ++i) {
        const double db = 10.0 * std::log10(edc[i] / total + 1e-300);
        if (db > -5.0) continue;
        if (db < -5.0 - span) break;
        const double t = (double)i / kFs;
        sx += t;
        sy += db;
        sxx += t * t;
        sxy += t * db;
        ++count;
    }
    if (count < 10) return 0.0;
    const double slope = ((double)count * sxy - sx * sy) / ((double)count * sxx - sx * sx);  // dB per second
    return slope < 0.0 ? -60.0 / slope : 1e9;
}

// A two-pole resonator band-pass (constant 0 dB peak) run over a signal, for band envelopes.
inline std::vector<double> bandPass(const std::vector<float>& x, double hz, double q) {
    const double w = 2.0 * kTestPi * hz / kFs, alpha = std::sin(w) / (2.0 * q), cw = std::cos(w);
    const double a0 = 1.0 + alpha;
    const double b0 = alpha / a0, b2 = -alpha / a0, a1 = -2.0 * cw / a0, a2 = (1.0 - alpha) / a0;
    std::vector<double> y(x.size());
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (size_t i = 0; i < x.size(); ++i) {
        const double v = b0 * x[i] + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1;
        x1 = x[i];
        y2 = y1;
        y1 = v;
        y[i] = v;
    }
    return y;
}

// The frame (after `from`) at which the smoothed energy of a signal peaks.
inline size_t energyPeakAt(const std::vector<double>& x, size_t from, size_t to, int smooth = 96) {
    double best = -1.0, acc = 0.0;
    size_t at = from;
    std::vector<double> e(x.size(), 0.0);
    for (size_t i = from; i < to && i < x.size(); ++i) {
        acc += x[i] * x[i];
        if (i >= from + (size_t)smooth) acc -= x[i - (size_t)smooth] * x[i - (size_t)smooth];
        if (acc > best) {
            best = acc;
            at = i - (size_t)smooth / 2;
        }
    }
    return at;
}

// Welch's averaged power spectrum: Hann-windowed segments of n samples, half overlapping,
// from `from` to `to`. Bin k is k * fs / n Hz.
inline std::vector<double> averagedSpectrum(const std::vector<float>& x, size_t from, size_t to, size_t n) {
    std::vector<double> sum(n / 2, 0.0);
    int count = 0;
    for (size_t at = from; at + n <= to && at + n <= x.size(); at += n / 2) {
        const std::vector<double> p = powerSpectrum(x, at, n);
        for (size_t k = 0; k < sum.size(); ++k) sum[k] += p[k];
        ++count;
    }
    for (double& v : sum) v /= count > 0 ? (double)count : 1.0;
    return sum;
}

// How peaky a spectrum is: the largest of its bins against the median of its neighbours
// (`half` bins either side), over a band. On an averaged spectrum of a smooth, noise-like
// decay this stays small (a few); a dominant ringing mode stands far above its neighbours.
inline double peakiness(const std::vector<double>& p, double fs, size_t n, double loHz, double hiHz, size_t half = 16,
                        double* atHz = nullptr) {
    const size_t lo = (size_t)(loHz * (double)n / fs), hi = (size_t)(hiHz * (double)n / fs);
    double worst = 0.0;
    std::vector<double> win;
    for (size_t k = lo; k < hi && k + half < p.size(); ++k) {
        if (k < half) continue;
        win.assign(p.begin() + (long)(k - half), p.begin() + (long)(k + half + 1));
        std::nth_element(win.begin(), win.begin() + (long)half, win.end());
        const double med = win[half];
        if (med > 0.0 && p[k] / med > worst) {
            worst = p[k] / med;
            if (atHz) *atHz = (double)k * fs / (double)n;
        }
    }
    return worst;
}

}  // namespace nrtest
