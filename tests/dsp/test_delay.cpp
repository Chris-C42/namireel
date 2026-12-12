// SPDX-License-Identifier: GPL-3.0-or-later
#include <cmath>
#include <cstdio>

#include "doctest.h"
#include "dsp/delay.h"
#include "dsp/osc.h"
#include "dsp_test_util.h"

using namespace nr;
using namespace nrtest;

TEST_CASE("hermite4 passes through its middle points and is exact for straight lines and parabolas") {
    CHECK(hermite4(3.f, -1.f, 2.f, 7.f, 0.f) == -1.f);
    CHECK(hermite4(3.f, -1.f, 2.f, 7.f, 1.f) == doctest::Approx(2.f));
    // y = 2x + 1 sampled at x = -1, 0, 1, 2.
    for (float t = 0.f; t <= 1.f; t += 0.125f) CHECK(hermite4(-1.f, 1.f, 3.f, 5.f, t) == doctest::Approx(2.f * t + 1.f));
    // y = x^2 - x + 0.5.
    auto quad = [](float x) { return x * x - x + 0.5f; };
    for (float t = 0.f; t <= 1.f; t += 0.125f)
        CHECK(hermite4(quad(-1.f), quad(0.f), quad(1.f), quad(2.f), t) == doctest::Approx(quad(t)).epsilon(1e-5));
}

TEST_CASE("delay line whole-sample reads are exact") {
    DelayLine d;
    d.prepare(1000);
    CHECK(d.maxDelay() == 1000);
    Noise n;
    n.seed(8);
    std::vector<float> in;
    int wrong = 0;
    for (int i = 0; i < 5000; ++i) {
        // Read before write: y[n] = x[n - delay].
        if (i >= 1000) {
            if (d.readInt(1) != in[(size_t)i - 1]) ++wrong;
            if (d.readInt(17) != in[(size_t)i - 17]) ++wrong;
            if (d.readInt(1000) != in[(size_t)i - 1000]) ++wrong;
            // A fractional read at a whole number is the same sample.
            if (d.read(250.f) != in[(size_t)i - 250]) ++wrong;
        }
        const float x = n.next();
        in.push_back(x);
        d.write(x);
    }
    CHECK(wrong == 0);
    d.clear();
    CHECK(d.readInt(1) == 0.f);
    CHECK(d.read(500.5f) == 0.f);
}

TEST_CASE("fractional delay reads are accurate") {
    DelayLine d;
    d.prepare(4096);
    // Sines across the band, each read at awkward fractional delays and compared with the
    // same sine evaluated at the delayed time.
    struct Case {
        double hz, limit;
    };
    // Third-order interpolation is nearly exact low down and loosens towards Nyquist.
    const Case cases[] = {{110.0, 1e-5}, {1000.0, 5e-4}, {3000.0, 6e-3}, {6000.0, 5e-2}};
    for (const Case& c : cases) {
        d.clear();
        double worst = 0.0;
        const float delays[] = {2.f, 2.5f, 10.25f, 100.37f, 777.77f, 4000.9f, 4096.f};
        for (int i = 0; i < 20000; ++i) {
            if (i > 5000) {
                for (float delay : delays) {
                    const double expect = std::sin(2.0 * kTestPi * c.hz * ((double)i - (double)delay) / 48000.0);
                    worst = std::fmax(worst, std::fabs((double)d.read(delay) - expect));
                }
            }
            d.write((float)std::sin(2.0 * kTestPi * c.hz * (double)i / 48000.0));
        }
        std::printf("fractional delay, %5.0f Hz sine: worst error %.2e\n", c.hz, worst);
        CHECK(worst < c.limit);
    }
    // Out-of-range requests are held to the valid range rather than reading rubbish.
    d.clear();
    for (int i = 0; i < 8192; ++i) d.write((float)i);
    CHECK(d.read(0.f) == d.read(2.f));
    CHECK(d.read(1e9f) == d.read(4096.f));
    CHECK(d.read(4096.f) == doctest::Approx(8192.f - 4096.f));
}

TEST_CASE("a moving fractional read stays smooth") {
    // Sweeping the delay glides the pitch; the output should have no steps bigger than the
    // signal's own slope allows.
    DelayLine d;
    d.prepare(8192);
    float prev = 0.f, biggest = 0.f;
    for (int i = 0; i < 48000; ++i) {
        d.write((float)std::sin(2.0 * kTestPi * 220.0 * (double)i / 48000.0));
        const float delay = 2000.f + 1500.f * (float)std::sin(2.0 * kTestPi * 0.7 * (double)i / 48000.0);
        const float y = d.read(delay);
        if (i > 4000) biggest = std::fmax(biggest, std::fabs(y - prev));
        prev = y;
    }
    // A 220 Hz sine moves at most 0.029 per sample; the sweep changes the read speed by
    // about +-14%.
    CHECK(biggest < 0.04f);
}

TEST_CASE("allpass passes every frequency at unity and conserves energy") {
    Allpass ap;
    ap.prepare(113);
    ap.setDelay(113);
    for (double f : {50.0, 440.0, 1000.0, 5000.0, 12000.0}) {
        ap.clear();
        CHECK(measureGain([&](float x) { return ap.process(x, 0.6f); }, f) == doctest::Approx(1.0).epsilon(0.002));
    }
    // Impulse response energy is 1.
    ap.clear();
    double energy = 0.0;
    for (int i = 0; i < 48000; ++i) {
        const float y = ap.process(i == 0 ? 1.f : 0.f, 0.7f);
        energy += (double)y * (double)y;
    }
    CHECK(energy == doctest::Approx(1.0).epsilon(1e-4));
    // First output of an impulse is -g, then (1 - g^2) one delay later.
    ap.clear();
    ap.setDelay(5);
    CHECK(ap.process(1.f, 0.5f) == -0.5f);
    for (int i = 0; i < 4; ++i) CHECK(ap.process(0.f, 0.5f) == 0.f);
    CHECK(ap.process(0.f, 0.5f) == doctest::Approx(0.75f));
    ap.setDelay(100000);  // held to what was prepared
    ap.clear();
    ap.process(1.f, 0.5f);
    for (int i = 0; i < 112; ++i) CHECK(ap.process(0.f, 0.5f) == 0.f);
    CHECK(ap.process(0.f, 0.5f) == doctest::Approx(0.75f));
}
