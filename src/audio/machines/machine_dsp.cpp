// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/machines/machine_dsp.h"

namespace nr {
namespace machines {

namespace {
const double kTwoPiD = 6.283185307179586;
}

void Biquad2::set(double nb0, double nb1, double nb2, double na0, double na1, double na2) {
    b0 = pair(float(nb0 / na0));
    b1 = pair(float(nb1 / na0));
    b2 = pair(float(nb2 / na0));
    a1 = pair(float(na1 / na0));
    a2 = pair(float(na2 / na0));
}

void Biquad2::lowpass(double hz, double q) {
    const double w = kTwoPiD * hz / double(kSampleRate), cs = std::cos(w), alpha = std::sin(w) / (2.0 * q);
    set((1.0 - cs) * 0.5, 1.0 - cs, (1.0 - cs) * 0.5, 1.0 + alpha, -2.0 * cs, 1.0 - alpha);
}

void Biquad2::highpass(double hz, double q) {
    const double w = kTwoPiD * hz / double(kSampleRate), cs = std::cos(w), alpha = std::sin(w) / (2.0 * q);
    set((1.0 + cs) * 0.5, -(1.0 + cs), (1.0 + cs) * 0.5, 1.0 + alpha, -2.0 * cs, 1.0 - alpha);
}

void Biquad2::peaking(double hz, double q, double db) {
    const double A = std::pow(10.0, db / 40.0);
    const double w = kTwoPiD * hz / double(kSampleRate), cs = std::cos(w), alpha = std::sin(w) / (2.0 * q);
    set(1.0 + alpha * A, -2.0 * cs, 1.0 - alpha * A, 1.0 + alpha / A, -2.0 * cs, 1.0 - alpha / A);
}

void Biquad2::highShelf(double hz, double q, double db) {
    const double A = std::pow(10.0, db / 40.0);
    const double w = kTwoPiD * hz / double(kSampleRate), cs = std::cos(w), alpha = std::sin(w) / (2.0 * q);
    const double sq = 2.0 * std::sqrt(A) * alpha;
    set(A * ((A + 1.0) + (A - 1.0) * cs + sq), -2.0 * A * ((A - 1.0) + (A + 1.0) * cs), A * ((A + 1.0) + (A - 1.0) * cs - sq),
        (A + 1.0) - (A - 1.0) * cs + sq, 2.0 * ((A - 1.0) - (A + 1.0) * cs), (A + 1.0) - (A - 1.0) * cs - sq);
}

double Biquad2::magnitude(double hz) const {
    const double w = kTwoPiD * hz / double(kSampleRate);
    const double c1 = std::cos(w), s1 = std::sin(w), c2 = std::cos(2.0 * w), s2 = std::sin(2.0 * w);
    const double nr = b0[0] + b1[0] * c1 + b2[0] * c2, ni = -(b1[0] * s1 + b2[0] * s2);
    const double dr = 1.0 + a1[0] * c1 + a2[0] * c2, di = -(a1[0] * s1 + a2[0] * s2);
    return std::sqrt((nr * nr + ni * ni) / (dr * dr + di * di));
}

}  // namespace machines
}  // namespace nr
