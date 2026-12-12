// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp/bus_eq.h"

#include <cmath>

#include "core/types.h"

namespace nr {

namespace {

constexpr double kPiD = 3.14159265358979323846;

// One section over a block, both channels in the same loop: two independent recursions give
// the processor something to do while each waits on its own previous sample.
inline void runBand(float b0, float b1, float b2, float a1, float a2, float* zl, float* zr, float* l, float* r,
                    int n) {
    float l1 = zl[0], l2 = zl[1], r1 = zr[0], r2 = zr[1];
    for (int i = 0; i < n; ++i) {
        const float xl = l[i], xr = r[i];
        const float yl = b0 * xl + l1;
        const float yr = b0 * xr + r1;
        l1 = b1 * xl - a1 * yl + l2;
        r1 = b1 * xr - a1 * yr + r2;
        l2 = b2 * xl - a2 * yl;
        r2 = b2 * xr - a2 * yr;
        l[i] = yl;
        r[i] = yr;
    }
    zl[0] = l1;
    zl[1] = l2;
    zr[0] = r1;
    zr[1] = r2;
}

}  // namespace

void BusEq::prepare(float sampleRate) {
    sampleRate_ = sampleRate > 0.f ? sampleRate : 48000.f;
    for (int i = 0; i < 4; ++i) target_[i] = i == 2 ? 9.96578428f : 0.f;   // flat, the bell at 1 kHz
    reset();
}

void BusEq::reset() {
    for (int i = 0; i < 4; ++i) {
        cur_[i] = target_[i];
        step_[i] = 0.f;
    }
    left_ = 0;
    design();
    active_ = false;
    for (int k = 0; k < 3; ++k) {
        on_[k] = gainOf(k, cur_) != 0.f;
        active_ = active_ || on_[k];
        for (int ch = 0; ch < 2; ++ch) z_[k][ch][0] = z_[k][ch][1] = 0.f;
    }
}

BusEq::Coefs BusEq::band(int which, float db, float hz, float sampleRate) {
    const double f = clamp((double)hz / (double)sampleRate, 1e-5, 0.49);
    const double w0 = 2.0 * kPiD * f;
    const double A = std::pow(10.0, (double)db / 40.0);
    const double c = std::cos(w0);
    const double q = which == 1 ? (double)kBellQ : (double)kShelfQ;
    const double alpha = std::sin(w0) / (2.0 * q);
    double b0, b1, b2, a0, a1, a2;
    if (which == 1) {
        b0 = 1.0 + alpha * A;
        b1 = -2.0 * c;
        b2 = 1.0 - alpha * A;
        a0 = 1.0 + alpha / A;
        a1 = -2.0 * c;
        a2 = 1.0 - alpha / A;
    } else {
        const double s = 2.0 * std::sqrt(A) * alpha;
        const double sign = which == 0 ? 1.0 : -1.0;   // the high shelf mirrors the low one
        b0 = A * ((A + 1.0) - sign * (A - 1.0) * c + s);
        b1 = sign * 2.0 * A * ((A - 1.0) - sign * (A + 1.0) * c);
        b2 = A * ((A + 1.0) - sign * (A - 1.0) * c - s);
        a0 = (A + 1.0) + sign * (A - 1.0) * c + s;
        a1 = -sign * 2.0 * ((A - 1.0) + sign * (A + 1.0) * c);
        a2 = (A + 1.0) + sign * (A - 1.0) * c - s;
    }
    const double inv = 1.0 / a0;
    Coefs k;
    k.a1 = (float)(a1 * inv);
    k.a2 = (float)(a2 * inv);
    if (db == 0.f) {
        // Exactly flat: numerator and denominator are the same polynomial, so make them the
        // same floats. Then y - x is the held state alone, and the band empties itself.
        k.b0 = 1.f;
        k.b1 = k.a1;
        k.b2 = k.a2;
    } else {
        k.b0 = (float)(b0 * inv);
        k.b1 = (float)(b1 * inv);
        k.b2 = (float)(b2 * inv);
    }
    return k;
}

void BusEq::design() {
    const float hz = std::exp2(cur_[2]);
    c_[0] = band(0, cur_[0], kLowShelfHz, sampleRate_);
    c_[1] = band(1, cur_[1], hz, sampleRate_);
    c_[2] = band(2, cur_[3], kHighShelfHz, sampleRate_);
}

void BusEq::set(float lowDb, float midDb, float midHz, float highDb, bool jump) {
    const float t[4] = {lowDb, midDb, std::log2(clamp(midHz, 20.f, 20000.f)), highDb};
    if (!jump && t[0] == target_[0] && t[1] == target_[1] && t[2] == target_[2] && t[3] == target_[3]) return;
    for (int i = 0; i < 4; ++i) target_[i] = t[i];
    const bool flatNow = cur_[0] == 0.f && cur_[1] == 0.f && cur_[3] == 0.f;
    const bool flatThen = t[0] == 0.f && t[1] == 0.f && t[3] == 0.f;
    if (jump || (flatNow && flatThen)) {
        // At once; and where every gain is 0 dB a new bell frequency changes nothing that can
        // be heard, so it needs no glide either.
        for (int i = 0; i < 4; ++i) {
            cur_[i] = target_[i];
            step_[i] = 0.f;
        }
        left_ = 0;
    } else {
        for (int i = 0; i < 4; ++i) step_[i] = (target_[i] - cur_[i]) * (1.f / (float)kGlideCalls);
        left_ = kGlideCalls;
    }
    design();
    for (int k = 0; k < 3; ++k)
        if (gainOf(k, cur_) != 0.f || gainOf(k, target_) != 0.f) on_[k] = true;
    active_ = on_[0] || on_[1] || on_[2];
}

void BusEq::process(float* left, float* right, int frames) {
    if (!active_ || frames <= 0) return;
    if (left_ > 0) {
        --left_;
        for (int i = 0; i < 4; ++i) cur_[i] = left_ == 0 ? target_[i] : cur_[i] + step_[i];
        design();
    }
    for (int k = 0; k < 3; ++k) {
        if (!on_[k]) continue;
        const Coefs& c = c_[k];
        runBand(c.b0, c.b1, c.b2, c.a1, c.a2, z_[k][0], z_[k][1], left, right, frames);
    }
    // A band that has come to rest at 0 dB drops out once it has emptied.
    active_ = false;
    for (int k = 0; k < 3; ++k) {
        if (on_[k] && gainOf(k, cur_) == 0.f && gainOf(k, target_) == 0.f) {
            float m = 0.f;
            for (int ch = 0; ch < 2; ++ch)
                for (int s = 0; s < 2; ++s) m = std::fmax(m, std::fabs(z_[k][ch][s]));
            if (!(m >= kQuietState)) {   // also catches a state that is not a number
                on_[k] = false;
                z_[k][0][0] = z_[k][0][1] = z_[k][1][0] = z_[k][1][1] = 0.f;
            }
        }
        active_ = active_ || on_[k];
    }
}

void BusEq::responseDb(float lowDb, float midDb, float midHz, float highDb, const float* hz, float* outDb, int n,
                       float sampleRate) {
    const Coefs k[3] = {band(0, lowDb, kLowShelfHz, sampleRate), band(1, midDb, midHz, sampleRate),
                        band(2, highDb, kHighShelfHz, sampleRate)};
    for (int i = 0; i < n; ++i) {
        // |H(e^jw)| with z^-1 = cos w - j sin w, for each band.
        const double w = 2.0 * kPiD * (double)hz[i] / (double)sampleRate;
        const double c1 = std::cos(w), s1 = std::sin(w), c2 = std::cos(2.0 * w), s2 = std::sin(2.0 * w);
        double db = 0.0;
        for (const Coefs& c : k) {
            const double nr = c.b0 + c.b1 * c1 + c.b2 * c2, ni = -(c.b1 * s1 + c.b2 * s2);
            const double dr = 1.0 + c.a1 * c1 + c.a2 * c2, di = -(c.a1 * s1 + c.a2 * s2);
            db += 10.0 * std::log10((nr * nr + ni * ni) / (dr * dr + di * di));
        }
        outDb[i] = (float)db;
    }
}

float BusEq::responseDb(float lowDb, float midDb, float midHz, float highDb, float hz, float sampleRate) {
    float out = 0.f;
    responseDb(lowDb, midDb, midHz, highDb, &hz, &out, 1, sampleRate);
    return out;
}

}  // namespace nr
