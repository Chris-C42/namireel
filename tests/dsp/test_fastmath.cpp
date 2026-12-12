// SPDX-License-Identifier: GPL-3.0-or-later
#include <cmath>
#include <cstdio>

#include "doctest.h"
#include "dsp/denormal.h"
#include "dsp/fastmath.h"

using namespace nr;

TEST_CASE("softClip is bounded, monotonic, odd, and transparent near zero") {
    float prev = -2.f;
    int outOfRange = 0, notMonotonic = 0, notOdd = 0;
    for (int i = -100000; i <= 100000; ++i) {
        const float x = (float)i * 1e-4f;  // -10..10
        const float y = softClip(x);
        if (!(y >= -1.f && y <= 1.f)) ++outOfRange;
        if (y < prev - 2.5e-7f) ++notMonotonic;  // two float steps of slack on the flat top
        if (softClip(-x) != -y) ++notOdd;
        prev = y;
    }
    CHECK(outOfRange == 0);
    CHECK(notMonotonic == 0);
    CHECK(notOdd == 0);
    CHECK(softClip(0.f) == 0.f);
    CHECK(softClip(1e-3f) == doctest::Approx(1e-3f).epsilon(1e-4));
    CHECK(softClip(3.f) == 1.f);
    CHECK(softClip(1e30f) == 1.f);
    CHECK(softClip(-1e30f) == -1.f);
    // Tanh-like through the middle: within 0.03 of tanh.
    double worst = 0.0;
    for (float x = -6.f; x <= 6.f; x += 0.001f) worst = std::fmax(worst, std::fabs((double)softClip(x) - std::tanh((double)x)));
    CHECK(worst < 0.03);
}

TEST_CASE("fastTanh stays within 2e-3 of tanh and within +-1") {
    double worst = 0.0;
    int outOfRange = 0;
    for (float x = -12.f; x <= 12.f; x += 0.0005f) {
        const float y = fastTanh(x);
        if (!(y >= -1.f && y <= 1.f)) ++outOfRange;
        worst = std::fmax(worst, std::fabs((double)y - std::tanh((double)x)));
    }
    std::printf("fastTanh worst error %.2e\n", worst);
    CHECK(worst < 2e-3);
    CHECK(outOfRange == 0);
    CHECK(fastTanh(1e30f) == 1.f);
    CHECK(fastTanh(-1e30f) == -1.f);
}

TEST_CASE("fast sine and cosine stay within 2e-5") {
    double worst01 = 0.0, worstTurns = 0.0, worstRad = 0.0, worstCos = 0.0;
    for (int i = 0; i <= 200000; ++i) {
        const float p = (float)i / 200000.f;
        worst01 = std::fmax(worst01, std::fabs((double)fastSin01(p) - std::sin(2.0 * 3.14159265358979323846 * (double)p)));
    }
    for (float x = -20.f; x <= 20.f; x += 0.00037f) {
        worstTurns = std::fmax(worstTurns, std::fabs((double)fastSinTurns(x) - std::sin(2.0 * 3.14159265358979323846 * (double)x)));
        worstRad = std::fmax(worstRad, std::fabs((double)fastSin(x) - std::sin((double)x)));
        worstCos = std::fmax(worstCos, std::fabs((double)fastCos(x) - std::cos((double)x)));
    }
    std::printf("fastSin01 worst error %.2e, turns %.2e, radians %.2e, cos %.2e\n", worst01, worstTurns, worstRad, worstCos);
    CHECK(worst01 < 2e-5);
    // Away from [0, 1] the float phase itself loses a little.
    CHECK(worstTurns < 4e-5);
    CHECK(worstRad < 2e-5);
    CHECK(worstCos < 2e-5);
    CHECK(fastSin01(0.f) == doctest::Approx(0.f).epsilon(1e-6));
    CHECK(fastSin01(0.25f) == doctest::Approx(1.f).epsilon(1e-6));
    CHECK(fastSin01(0.75f) == doctest::Approx(-1.f).epsilon(1e-6));
}

TEST_CASE("fastTan is within 2e-4 (relative) up to 1.45 radians") {
    double worst = 0.0;
    for (float x = 0.0005f; x <= 1.45f; x += 0.0005f) {
        const double exact = std::tan((double)x);
        worst = std::fmax(worst, std::fabs((double)fastTan(x) - exact) / exact);
    }
    std::printf("fastTan worst relative error %.2e\n", worst);
    CHECK(worst < 2e-4);
    CHECK(fastTan(0.f) == 0.f);
    CHECK(fastTan(-0.5f) == doctest::Approx(-std::tan(0.5)).epsilon(1e-5));
    // The filter helper: 1 kHz at 48 kHz.
    CHECK(prewarp(1000.f, 48000.f) == doctest::Approx(std::tan(3.14159265358979323846 * 1000.0 / 48000.0)).epsilon(1e-5));
}

TEST_CASE("fastExp2 and fastLog2") {
    double worstExp = 0.0, worstLog = 0.0;
    for (float x = -50.f; x <= 50.f; x += 0.0031f) {
        const double exact = std::pow(2.0, (double)x);
        worstExp = std::fmax(worstExp, std::fabs((double)fastExp2(x) - exact) / exact);
    }
    for (double e = -20.0; e <= 20.0; e += 0.00097) {
        const float x = (float)std::pow(2.0, e);
        worstLog = std::fmax(worstLog, std::fabs((double)fastLog2(x) - std::log2((double)x)));
    }
    std::printf("fastExp2 worst relative error %.2e, fastLog2 worst error %.2e\n", worstExp, worstLog);
    CHECK(worstExp < 1e-6);
    CHECK(worstLog < 4e-6);
    CHECK(fastExp2(0.f) == 1.f);
    CHECK(fastExp2(1.f) == 2.f);
    CHECK(fastExp2(-3.f) == 0.125f);
    CHECK(fastLog2(1.f) == 0.f);
    CHECK(fastLog2(8.f) == doctest::Approx(3.f).epsilon(1e-6));
    CHECK(fastLog2(0.f) == -100.f);
    CHECK(fastLog2(-1.f) == -100.f);
    // Held, not overflowing, outside the range.
    CHECK(std::isfinite(fastExp2(1000.f)));
    CHECK(fastExp2(-1000.f) > 0.f);
}

TEST_CASE("semitonesToRatio is accurate to well under one cent across +-60 semitones") {
    double worstCents = 0.0;
    for (float st = -60.f; st <= 60.f; st += 0.0013f) {
        const double exact = std::pow(2.0, (double)st / 12.0);
        worstCents = std::fmax(worstCents, std::fabs(1200.0 * std::log2((double)semitonesToRatio(st) / exact)));
    }
    std::printf("semitonesToRatio worst error %.5f cents over +-60 semitones\n", worstCents);
    CHECK(worstCents < 0.01);  // the requirement is 1 cent
    CHECK(semitonesToRatio(0.f) == 1.f);
    CHECK(semitonesToRatio(12.f) == doctest::Approx(2.f).epsilon(1e-6));
    CHECK(semitonesToRatio(-12.f) == doctest::Approx(0.5f).epsilon(1e-6));
    CHECK(semitonesToRatio(7.f) == doctest::Approx(1.4983071f).epsilon(1e-6));
    CHECK(ratioToSemitones(2.f) == doctest::Approx(12.f).epsilon(1e-5));
    CHECK(noteToHz(69.f) == 440.f);
    CHECK(noteToHz(60.f) == doctest::Approx(261.6256f).epsilon(1e-6));
    CHECK(noteToHz(21.f) == doctest::Approx(27.5f).epsilon(1e-6));
}

TEST_CASE("decibel conversions and the exp parameter curve") {
    CHECK(dbToGain(0.f) == 1.f);
    CHECK(dbToGain(-6.0206f) == doctest::Approx(0.5f).epsilon(1e-5));
    CHECK(dbToGain(20.f) == doctest::Approx(10.f).epsilon(1e-5));
    CHECK(dbToGain(-60.f) == doctest::Approx(0.001f).epsilon(1e-5));
    CHECK(gainToDb(1.f) == 0.f);
    CHECK(gainToDb(0.5f) == doctest::Approx(-6.0206f).epsilon(1e-5));
    for (float db = -90.f; db <= 24.f; db += 1.7f) CHECK(gainToDb(dbToGain(db)) == doctest::Approx(db).epsilon(1e-4));
    CHECK(gainToDb(0.f) < -500.f);

    CHECK(expMap(20.f, 20000.f, 0.f) == doctest::Approx(20.f).epsilon(1e-5));
    CHECK(expMap(20.f, 20000.f, 1.f) == doctest::Approx(20000.f).epsilon(1e-5));
    CHECK(expMap(20.f, 20000.f, 0.5f) == doctest::Approx(632.4555f).epsilon(1e-5));
}

TEST_CASE("enableFlushToZero turns denormal results into zero") {
    volatile float tiny = 1e-30f, scale = 1e-10f;
#if defined(__SSE__) || defined(__aarch64__)
    CHECK(enableFlushToZero());
    volatile float product = tiny * scale;  // 1e-40 is a denormal
    CHECK(product == 0.f);
#else
    CHECK_FALSE(enableFlushToZero());
    volatile float product = tiny * scale;
    CHECK(product >= 0.f);
#endif
}
