// SPDX-License-Identifier: GPL-3.0-or-later
// Measurement helpers shared by the DSP tests.
#pragma once

#include <cmath>
#include <vector>

namespace nrtest {

constexpr double kTestPi = 3.14159265358979323846;
constexpr float kSr = 48000.f;

// Steady-state gain of a per-sample processor at `hz`, by correlating its output with the
// sine and cosine of the input. hz must be a multiple of 10 so the 4800-sample measuring
// window holds a whole number of cycles.
template <typename F>
double measureGain(F&& process, double hz, double amp = 0.05, int settle = 24000, int measure = 4800) {
    double s = 0.0, c = 0.0;
    for (int n = 0; n < settle + measure; ++n) {
        const double ph = 2.0 * kTestPi * hz * (double)n / 48000.0;
        const double y = (double)process((float)(amp * std::sin(ph)));
        if (n >= settle) {
            s += y * std::sin(ph);
            c += y * std::cos(ph);
        }
    }
    return 2.0 * std::sqrt(s * s + c * c) / ((double)measure * amp);
}

// |X[k]|^2 of one DFT bin, the slow and obvious way.
inline double binPower(const std::vector<double>& x, int k) {
    const double w = 2.0 * kTestPi * (double)k / (double)x.size();
    double re = 0.0, im = 0.0;
    for (size_t n = 0; n < x.size(); ++n) {
        re += x[n] * std::cos(w * (double)n);
        im -= x[n] * std::sin(w * (double)n);
    }
    return re * re + im * im;
}

// The share of a one-second, 48 kHz signal's energy that is NOT at DC or at a harmonic of
// f0 (a whole number of Hz) below Nyquist: for an oscillator, its aliasing. The signal is
// Hann windowed, and each harmonic is given the bins within 3 Hz of it.
inline double inharmonicFraction(std::vector<double> x, int f0) {
    const int n = (int)x.size();
    double total = 0.0;
    for (int i = 0; i < n; ++i) {
        x[(size_t)i] *= 0.5 - 0.5 * std::cos(2.0 * kTestPi * (double)i / (double)n);
        total += x[(size_t)i] * x[(size_t)i];
    }
    double harmonic = binPower(x, 0) / (double)n;
    for (int k = 1; k <= 3; ++k) harmonic += 2.0 * binPower(x, k) / (double)n;
    for (int h = f0; h < n / 2 - 3; h += f0)
        for (int k = h - 3; k <= h + 3; ++k) harmonic += 2.0 * binPower(x, k) / (double)n;
    return (total - harmonic) / total;
}

inline double toDb(double ratio) { return 10.0 * std::log10(ratio > 1e-30 ? ratio : 1e-30); }

}  // namespace nrtest
