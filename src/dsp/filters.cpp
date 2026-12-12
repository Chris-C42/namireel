// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp/filters.h"

#include <cmath>

namespace nr {

namespace {
constexpr double kPiD = 3.14159265358979323846;

struct Rbj {
    double A, cosw, alpha;
};

// The cookbook's shared intermediate values. A is the square root of the linear gain.
Rbj rbj(float hz, float q, float gainDb, float sampleRate) {
    const double f = clamp((double)hz / (double)sampleRate, 1e-5, 0.49);
    const double w0 = 2.0 * kPiD * f;
    Rbj r;
    r.A = std::pow(10.0, (double)gainDb / 40.0);
    r.cosw = std::cos(w0);
    r.alpha = std::sin(w0) / (2.0 * clamp((double)q, 0.05, 100.0));
    return r;
}
}  // namespace

void Biquad::normalise(double b0, double b1, double b2, double a0, double a1, double a2) {
    const double inv = 1.0 / a0;
    b0_ = (float)(b0 * inv);
    b1_ = (float)(b1 * inv);
    b2_ = (float)(b2 * inv);
    a1_ = (float)(a1 * inv);
    a2_ = (float)(a2 * inv);
}

void Biquad::setIdentity() {
    b0_ = 1.f;
    b1_ = b2_ = a1_ = a2_ = 0.f;
}

void Biquad::setPeaking(float hz, float q, float gainDb, float sampleRate) {
    const Rbj r = rbj(hz, q, gainDb, sampleRate);
    normalise(1.0 + r.alpha * r.A, -2.0 * r.cosw, 1.0 - r.alpha * r.A,
              1.0 + r.alpha / r.A, -2.0 * r.cosw, 1.0 - r.alpha / r.A);
}

void Biquad::setLowShelf(float hz, float q, float gainDb, float sampleRate) {
    const Rbj r = rbj(hz, q, gainDb, sampleRate);
    const double A = r.A, c = r.cosw, s = 2.0 * std::sqrt(A) * r.alpha;
    normalise(A * ((A + 1.0) - (A - 1.0) * c + s),
              2.0 * A * ((A - 1.0) - (A + 1.0) * c),
              A * ((A + 1.0) - (A - 1.0) * c - s),
              (A + 1.0) + (A - 1.0) * c + s,
              -2.0 * ((A - 1.0) + (A + 1.0) * c),
              (A + 1.0) + (A - 1.0) * c - s);
}

void Biquad::setHighShelf(float hz, float q, float gainDb, float sampleRate) {
    const Rbj r = rbj(hz, q, gainDb, sampleRate);
    const double A = r.A, c = r.cosw, s = 2.0 * std::sqrt(A) * r.alpha;
    normalise(A * ((A + 1.0) + (A - 1.0) * c + s),
              -2.0 * A * ((A - 1.0) + (A + 1.0) * c),
              A * ((A + 1.0) + (A - 1.0) * c - s),
              (A + 1.0) - (A - 1.0) * c + s,
              2.0 * ((A - 1.0) - (A + 1.0) * c),
              (A + 1.0) - (A - 1.0) * c - s);
}

float Biquad::magnitude(float hz, float sampleRate) const {
    // |H(e^jw)| with z^-1 = cos w - j sin w.
    const double w = 2.0 * kPiD * (double)hz / (double)sampleRate;
    const double c1 = std::cos(w), s1 = std::sin(w), c2 = std::cos(2.0 * w), s2 = std::sin(2.0 * w);
    const double nr = b0_ + b1_ * c1 + b2_ * c2, ni = -(b1_ * s1 + b2_ * s2);
    const double dr = 1.0 + a1_ * c1 + a2_ * c2, di = -(a1_ * s1 + a2_ * s2);
    return (float)std::sqrt((nr * nr + ni * ni) / (dr * dr + di * di));
}

}  // namespace nr
