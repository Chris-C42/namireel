// SPDX-License-Identifier: GPL-3.0-or-later
#include <cmath>
#include <cstdio>
#include <vector>

#include "doctest.h"
#include "dsp/osc.h"
#include "dsp_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

// Frequency from the phase itself: whole wraps plus the fraction, over `n` samples.
double phaseFrequency(float hz, int n) {
    Oscillator osc;
    osc.setFrequency(hz, kSr);
    osc.reset(0.f);
    long wraps = 0;
    float last = osc.phase();
    for (int i = 0; i < n; ++i) {
        osc.saw();
        if (osc.phase() < last) ++wraps;
        last = osc.phase();
    }
    return ((double)wraps + (double)osc.phase()) * 48000.0 / (double)n;
}

// Frequency from the sound: rising zero crossings of the sine, each placed between samples
// by linear interpolation.
double crossingFrequency(float hz, int n) {
    Oscillator osc;
    osc.setFrequency(hz, kSr);
    osc.reset(0.1f);
    double first = -1.0, last = -1.0;
    long crossings = 0;
    float prev = osc.sine();
    for (int i = 1; i < n; ++i) {
        const float y = osc.sine();
        if (prev < 0.f && y >= 0.f) {
            const double at = (double)(i - 1) + (double)(-prev) / (double)(y - prev);
            if (first < 0.0) first = at;
            last = at;
            ++crossings;
        }
        prev = y;
    }
    return (double)(crossings - 1) * 48000.0 / (last - first);
}

template <typename F>
std::vector<double> render(int n, F&& next) {
    std::vector<double> out((size_t)n);
    for (int i = 0; i < n; ++i) out[(size_t)i] = (double)next();
    return out;
}

double rms(const std::vector<double>& x) {
    double s = 0.0;
    for (double v : x) s += v * v;
    return std::sqrt(s / (double)x.size());
}

double mean(const std::vector<double>& x) {
    double s = 0.0;
    for (double v : x) s += v;
    return s / (double)x.size();
}

double peak(const std::vector<double>& x) {
    double p = 0.0;
    for (double v : x) p = std::fmax(p, std::fabs(v));
    return p;
}

}  // namespace

TEST_CASE("oscillator frequency is accurate to a small fraction of a cent") {
    const float notes[] = {27.5f, 55.f, 110.f, 261.6256f, 440.f, 1000.f, 4186.009f, 12000.f};
    for (float hz : notes) {
        const double got = phaseFrequency(hz, 480000);  // ten seconds
        const double cents = 1200.0 * std::log2(got / (double)hz);
        std::printf("osc %9.3f Hz: measured %10.4f Hz (%+.4f cents)\n", (double)hz, got, cents);
        CHECK(std::fabs(cents) < 0.2);
    }
    for (float hz : {110.f, 440.f, 1000.f, 4186.009f}) {
        const double got = crossingFrequency(hz, 192000);
        CHECK(std::fabs(1200.0 * std::log2(got / (double)hz)) < 0.2);
    }
}

TEST_CASE("the polyBLEP saw aliases far less than a naive saw at a high note") {
    // 4321 Hz: its harmonics above Nyquist fold back to frequencies that are not harmonics
    // (4321 and 48000 share no factor), so everything off the harmonic series is aliasing.
    const int f0 = 4321;
    const float dt = (float)f0 / kSr;
    float phase = 0.f;
    std::vector<double> naive(48000), blep(48000);
    for (int i = 0; i < 48000; ++i) {
        naive[(size_t)i] = (double)naiveSaw(phase);
        blep[(size_t)i] = (double)blepSaw(phase, dt);
        phase += dt;
        if (phase >= 1.f) phase -= 1.f;
    }
    const double naiveAlias = inharmonicFraction(naive, f0);
    const double blepAlias = inharmonicFraction(blep, f0);
    std::printf("saw at %d Hz: aliased energy naive %.1f dB, polyBLEP %.1f dB\n", f0, toDb(naiveAlias), toDb(blepAlias));
    CHECK(naiveAlias > 0.05);              // about a tenth of a naive saw's energy is aliasing
    CHECK(blepAlias < naiveAlias * 0.05);  // at least 13 dB better
    // The fundamental survives: a saw's first harmonic has amplitude 2 / pi.
    std::vector<double> x = blep;
    const double fund = 2.0 * std::sqrt(binPower(x, f0)) / 48000.0;
    CHECK(fund == doctest::Approx(2.0 / kTestPi).epsilon(0.03));
}

TEST_CASE("the polyBLEP pulse and polyBLAMP triangle alias less than their naive forms") {
    const int f0 = 4321;
    const float dt = (float)f0 / kSr;
    float phase = 0.f;
    std::vector<double> naivePulse(48000), blepP(48000), naiveTri(48000), blampTri(48000);
    for (int i = 0; i < 48000; ++i) {
        naivePulse[(size_t)i] = phase < 0.3f ? 1.0 : -1.0;
        blepP[(size_t)i] = (double)blepPulse(phase, dt, 0.3f);
        naiveTri[(size_t)i] = phase < 0.5f ? 4.0 * (double)phase - 1.0 : 3.0 - 4.0 * (double)phase;
        blampTri[(size_t)i] = (double)blampTriangle(phase, dt);
        phase += dt;
        if (phase >= 1.f) phase -= 1.f;
    }
    const double np = inharmonicFraction(naivePulse, f0), bp = inharmonicFraction(blepP, f0);
    const double nt = inharmonicFraction(naiveTri, f0), bt = inharmonicFraction(blampTri, f0);
    std::printf("pulse at %d Hz: aliased energy naive %.1f dB, polyBLEP %.1f dB\n", f0, toDb(np), toDb(bp));
    std::printf("triangle at %d Hz: aliased energy naive %.1f dB, polyBLAMP %.1f dB\n", f0, toDb(nt), toDb(bt));
    CHECK(bp < np * 0.05);
    CHECK(bt < nt * 0.2);
}

TEST_CASE("wave shapes have the right levels at a low note") {
    Oscillator osc;
    osc.setFrequency(110.f, kSr);

    osc.reset();
    auto saw = render(48000, [&] { return osc.saw(); });
    CHECK(rms(saw) == doctest::Approx(1.0 / std::sqrt(3.0)).epsilon(0.01));
    CHECK(std::fabs(mean(saw)) < 0.01);
    CHECK(peak(saw) <= 1.0);

    osc.reset();
    auto tri = render(48000, [&] { return osc.triangle(); });
    CHECK(rms(tri) == doctest::Approx(1.0 / std::sqrt(3.0)).epsilon(0.01));
    CHECK(std::fabs(mean(tri)) < 0.01);
    CHECK(peak(tri) == doctest::Approx(1.0).epsilon(0.01));
    CHECK(peak(tri) <= 1.0);

    osc.reset();
    auto sq = render(48000, [&] { return osc.square(); });
    CHECK(rms(sq) == doctest::Approx(1.0).epsilon(0.01));
    CHECK(std::fabs(mean(sq)) < 0.01);

    // A 25% pulse spends a quarter of its time high: mean 2 * 0.25 - 1.
    osc.reset();
    auto pulse = render(48000, [&] { return osc.pulse(0.25f); });
    CHECK(mean(pulse) == doctest::Approx(-0.5).epsilon(0.02));

    osc.reset();
    auto sine = render(48000, [&] { return osc.sine(); });
    CHECK(rms(sine) == doctest::Approx(std::sqrt(0.5)).epsilon(0.001));
    CHECK(peak(sine) <= 1.00001);
}

TEST_CASE("phase reset") {
    Oscillator osc;
    osc.setFrequency(100.f, kSr);
    osc.reset(0.25f);
    CHECK(osc.phase() == 0.25f);
    CHECK(osc.sine() == doctest::Approx(1.f).epsilon(1e-5));
    osc.reset(0.f);
    CHECK(osc.sine() == doctest::Approx(0.f).epsilon(1e-5));
    osc.reset(3.75f);  // only the fraction counts
    CHECK(osc.phase() == doctest::Approx(0.75f));
    osc.reset(-0.25f);
    CHECK(osc.phase() == doctest::Approx(0.75f));
    // Two oscillators reset alike stay alike.
    Oscillator a, b;
    a.setFrequency(333.f, kSr);
    b.setFrequency(333.f, kSr);
    for (int i = 0; i < 100; ++i) a.saw();
    a.reset(0.1f);
    b.reset(0.1f);
    int different = 0;
    for (int i = 0; i < 1000; ++i)
        if (a.saw() != b.saw()) ++different;
    CHECK(different == 0);
    // The increment is held below Nyquist.
    a.setFrequency(40000.f, kSr);
    CHECK(a.increment() < 0.5f);
}

TEST_CASE("white noise is centred, full range, and repeatable") {
    Noise n;
    n.seed(1234);
    auto x = render(200000, [&] { return n.next(); });
    CHECK(std::fabs(mean(x)) < 0.01);
    CHECK(rms(x) == doctest::Approx(1.0 / std::sqrt(3.0)).epsilon(0.02));
    CHECK(peak(x) <= 1.0);
    CHECK(peak(x) > 0.99);
    // Neighbouring samples are uncorrelated.
    double corr = 0.0;
    for (size_t i = 1; i < x.size(); ++i) corr += x[i] * x[i - 1];
    CHECK(std::fabs(corr / (double)x.size()) < 0.01);

    Noise a, b, c;
    a.seed(77);
    b.seed(77);
    c.seed(78);
    int same = 0, differs = 0;
    for (int i = 0; i < 1000; ++i) {
        const float va = a.next();
        if (va == b.next()) ++same;
        if (va != c.next()) ++differs;
    }
    CHECK(same == 1000);
    CHECK(differs > 990);
    Noise z;
    z.seed(0);  // a zero seed must not stick at zero
    CHECK(z.next() != 0.f);
}
