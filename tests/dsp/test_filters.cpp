// SPDX-License-Identifier: GPL-3.0-or-later
#include <cmath>
#include <complex>
#include <cstdio>

#include "doctest.h"
#include "dsp/filters.h"
#include "dsp/osc.h"
#include "dsp_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

// The bilinear transform's warped frequency ratio: where f sits relative to the cutoff on
// the analog prototype's axis.
double warped(double f, double fc) { return std::tan(kTestPi * f / 48000.0) / std::tan(kTestPi * fc / 48000.0); }

const double kProbe[] = {50.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 16000.0};

}  // namespace

TEST_CASE("one-pole low-pass and high-pass match the analytic response") {
    for (double fc : {100.0, 1000.0, 6000.0}) {
        for (double f : kProbe) {
            OnePole lp, hp;
            lp.setCutoff((float)fc, kSr);
            hp.setCutoff((float)fc, kSr);
            const double w = warped(f, fc);
            const double gotLp = measureGain([&](float x) { return lp.lowpass(x); }, f);
            const double gotHp = measureGain([&](float x) { return hp.highpass(x); }, f);
            CHECK(gotLp == doctest::Approx(1.0 / std::sqrt(1.0 + w * w)).epsilon(0.01));
            CHECK(gotHp == doctest::Approx(w / std::sqrt(1.0 + w * w)).epsilon(0.01));
        }
    }
    // Half power at the cutoff.
    OnePole lp;
    lp.setCutoff(1000.f, kSr);
    CHECK(measureGain([&](float x) { return lp.lowpass(x); }, 1000.0) == doctest::Approx(std::sqrt(0.5)).epsilon(0.005));
}

TEST_CASE("DC blocker removes DC and leaves the audio band alone") {
    DcBlocker dc;
    dc.setCutoff(20.f, kSr);
    float y = 0.f;
    for (int i = 0; i < 48000; ++i) y = dc.process(1.f);
    CHECK(std::fabs(y) < 1e-3f);
    dc.reset();
    CHECK(measureGain([&](float x) { return dc.process(x); }, 1000.0) == doctest::Approx(1.0).epsilon(0.01));
    dc.reset();
    CHECK(measureGain([&](float x) { return dc.process(x); }, 100.0) == doctest::Approx(1.0).epsilon(0.03));
}

TEST_CASE("state-variable filter outputs match the analytic response") {
    for (double fc : {200.0, 1000.0, 5000.0}) {
        for (double q : {0.5, 0.7071, 4.0, 20.0}) {
            for (double f : kProbe) {
                const double w = warped(f, fc), k = 1.0 / q;
                const double den = std::sqrt((1.0 - w * w) * (1.0 - w * w) + k * k * w * w);
                Svf a, b, c;
                a.set((float)fc, (float)q, kSr);
                b.set((float)fc, (float)q, kSr);
                c.set((float)fc, (float)q, kSr);
                const double lp = measureGain([&](float x) { return a.process(x).lp; }, f, 0.01);
                const double bp = measureGain([&](float x) { return b.process(x).bp; }, f, 0.01);
                const double hp = measureGain([&](float x) { return c.process(x).hp; }, f, 0.01);
                CAPTURE(fc);
                CAPTURE(q);
                CAPTURE(f);
                CHECK(lp == doctest::Approx(1.0 / den).epsilon(0.015));
                CHECK(bp == doctest::Approx(w / den).epsilon(0.015));
                CHECK(hp == doctest::Approx(w * w / den).epsilon(0.015));
            }
        }
    }
    // At the cutoff the low-pass gain is Q.
    Svf s;
    s.set(1000.f, 8.f, kSr);
    CHECK(measureGain([&](float x) { return s.process(x).lp; }, 1000.0, 0.01) == doctest::Approx(8.0).epsilon(0.01));
}

TEST_CASE("state-variable filter is stable at the edge of self-oscillation") {
    Noise noise;
    noise.seed(5);
    for (float fc : {30.f, 440.f, 3000.f, 12000.f, 20000.f}) {
        Svf s;
        s.set(fc, 1e9f, kSr);  // held to the top Q of 1000
        // Excite it hard, then leave it ringing for ten seconds.
        double peakDriven = 0.0;
        for (int i = 0; i < 4800; ++i) {
            const Svf::Out o = s.process(noise.next());
            peakDriven = std::fmax(peakDriven, std::fabs((double)o.bp));
        }
        double early = 0.0, late = 0.0;
        bool finite = true;
        for (int i = 0; i < 480000; ++i) {
            const Svf::Out o = s.process(0.f);
            if (!std::isfinite(o.lp) || !std::isfinite(o.bp) || !std::isfinite(o.hp)) finite = false;
            const double a = std::fabs((double)o.bp);
            if (i < 4800) early = std::fmax(early, a);
            if (i >= 475200) late = std::fmax(late, a);
        }
        CAPTURE(fc);
        CHECK(finite);
        CHECK(late <= early);  // rings down, never up
    }
    // Sweeping the cutoff every 16 samples at high Q does not blow it up either.
    Svf s;
    Noise ctl;
    ctl.seed(9);
    double worst = 0.0;
    for (int i = 0; i < 200000; ++i) {
        if (i % 16 == 0) s.set(20.f * std::pow(1000.f, 0.5f + 0.5f * ctl.next()), 200.f, kSr);
        const Svf::Out o = s.process(0.1f * noise.next());
        worst = std::fmax(worst, std::fabs((double)o.lp));
    }
    CHECK(std::isfinite(worst));
    CHECK(worst < 100.0);
}

TEST_CASE("ladder low-pass matches the analytic response at low level") {
    // With a small signal the clipper is out of the picture and the filter is four one-pole
    // stages inside a loop of gain k: H = gain / ((1 + jw)^4 + k).
    for (double fc : {300.0, 1000.0, 4000.0}) {
        for (double res : {0.0, 0.5, 0.9}) {
            for (double f : kProbe) {
                Ladder lad;
                lad.setDrive(1.f);
                lad.setCompensation(0.5f);
                lad.set((float)fc, (float)res, kSr);
                const double k = 4.0 * res;
                const std::complex<double> s(1.0, warped(f, fc));
                const double expect = (1.0 + 0.5 * k) / std::abs(s * s * s * s + k);
                const double got = measureGain([&](float x) { return lad.process(x); }, f, 0.002);
                CAPTURE(fc);
                CAPTURE(res);
                CAPTURE(f);
                CHECK(got == doctest::Approx(expect).epsilon(0.02));
            }
        }
    }
    // 24 dB per octave: two octaves above the cutoff is about 48 dB down... less the
    // bilinear warp, so compare against the formula rather than a round number. With no
    // resonance and no compensation the passband gain is 1.
    Ladder lad;
    lad.setCompensation(0.f);
    lad.set(1000.f, 0.f, kSr);
    CHECK(measureGain([&](float x) { return lad.process(x); }, 50.0, 0.002) == doctest::Approx(1.0).epsilon(0.01));
    // Loudness compensation: at resonance 0.75 (k = 3) the passband is 1/4 without it and
    // (1 + 0.5 * 3) / 4 with the default half compensation.
    lad.reset();
    lad.set(2000.f, 0.75f, kSr);
    const double plain = measureGain([&](float x) { return lad.process(x); }, 50.0, 0.002);
    lad.reset();
    lad.setCompensation(0.5f);
    lad.set(2000.f, 0.75f, kSr);
    const double made = measureGain([&](float x) { return lad.process(x); }, 50.0, 0.002);
    CHECK(plain == doctest::Approx(0.25).epsilon(0.02));
    CHECK(made == doctest::Approx(0.625).epsilon(0.02));
}

TEST_CASE("ladder stays finite and bounded across cutoff x resonance x drive") {
    Noise noise;
    noise.seed(3);
    double worst = 0.0;
    bool finite = true;
    const float cutoffs[] = {10.f, 40.f, 150.f, 600.f, 2500.f, 8000.f, 13000.f, 18000.f, 23000.f};
    const float resonances[] = {0.f, 0.4f, 0.8f, 1.f, 1.15f, 3.f};
    const float drives[] = {0.1f, 1.f, 4.f, 16.f, 200.f};
    for (float fc : cutoffs) {
        for (float res : resonances) {
            for (float drive : drives) {
                Ladder lad;
                lad.setDrive(drive);
                lad.set(fc, res, kSr);
                float sq = 1.f;
                for (int i = 0; i < 12000; ++i) {
                    // Noise, a full-scale square that flips at an awkward rate, and now and
                    // then a far-too-big spike.
                    if (i % 37 == 0) sq = -sq;
                    float x = noise.next() + sq;
                    if (i % 1999 == 0) x += 50.f;
                    const float y = lad.process(x);
                    if (!std::isfinite(y)) finite = false;
                    worst = std::fmax(worst, std::fabs((double)y));
                }
                // Then silence: a self-oscillating ladder keeps going, but stays bounded.
                for (int i = 0; i < 6000; ++i) {
                    const float y = lad.process(0.f);
                    if (!std::isfinite(y)) finite = false;
                    worst = std::fmax(worst, std::fabs((double)y));
                }
            }
        }
    }
    std::printf("ladder worst |output| over the static sweep: %.3f\n", worst);
    CHECK(finite);
    CHECK(worst <= 1.7);

    // At or below a quarter of the sample rate every stage is a weighted average of its
    // input and its state, so the clipper's +-1 is the output's limit too.
    double worstLow = 0.0;
    for (float fc : {10.f, 150.f, 2500.f, 8000.f, 11900.f}) {
        for (float res : resonances) {
            for (float drive : drives) {
                Ladder lad;
                lad.setDrive(drive);
                lad.set(fc, res, kSr);
                float sq = 1.f;
                for (int i = 0; i < 12000; ++i) {
                    if (i % 37 == 0) sq = -sq;
                    float x = noise.next() + sq;
                    if (i % 1999 == 0) x += 50.f;
                    worstLow = std::fmax(worstLow, std::fabs((double)lad.process(x)));
                }
            }
        }
    }
    std::printf("ladder worst |output| with the cutoff below fs/4: %.6f\n", worstLow);
    CHECK(worstLow <= 1.00001);

    // The same with every setting jumping about every 16 samples, half the time by ramp.
    Ladder lad;
    Noise ctl;
    ctl.seed(11);
    double worstMoving = 0.0;
    for (int i = 0; i < 400000; ++i) {
        if (i % 16 == 0) {
            const float fc = 10.f * std::pow(2300.f, 0.5f + 0.5f * ctl.next());
            const float res = 0.6f + 0.6f * ctl.next();
            lad.setDrive(std::pow(100.f, ctl.next()));
            if (ctl.next() > 0.f) lad.glideTo(fc, res, kSr, 16);
            else lad.set(fc, res, kSr);
        }
        const float y = lad.process(2.f * noise.next());
        if (!std::isfinite(y)) finite = false;
        worstMoving = std::fmax(worstMoving, std::fabs((double)y));
    }
    std::printf("ladder worst |output| with moving settings: %.3f\n", worstMoving);
    CHECK(finite);
    CHECK(worstMoving <= (double)Ladder::kOutputLimit);  // the last-resort clamp
}

TEST_CASE("ladder self-oscillates near its cutoff at full resonance, and a ramp lands on its target") {
    Ladder lad;
    lad.set(1000.f, 1.1f, kSr);
    lad.process(0.5f);  // a nudge
    int crossings = 0;
    float prev = 0.f;
    double level = 0.0;
    for (int i = 0; i < 96000; ++i) {
        const float y = lad.process(0.f);
        if (i >= 48000) {
            if (prev < 0.f && y >= 0.f) ++crossings;
            level = std::fmax(level, std::fabs((double)y));
        }
        prev = y;
    }
    CHECK(crossings == doctest::Approx(1000).epsilon(0.03));
    CHECK(level > 0.02);
    CHECK(level < 1.0);

    // Below the edge it dies away instead.
    Ladder quiet;
    quiet.set(1000.f, 0.9f, kSr);
    quiet.process(0.5f);
    float y = 1.f;
    for (int i = 0; i < 96000; ++i) y = quiet.process(0.f);
    CHECK(std::fabs(y) < 1e-6f);

    // glideTo over 16 samples ends exactly where set() would have put it.
    Ladder a, b;
    a.set(200.f, 0.3f, kSr);
    a.glideTo(5000.f, 0.3f, kSr, 16);
    for (int i = 0; i < 16; ++i) a.process(0.f);
    b.set(5000.f, 0.3f, kSr);
    const double ga = measureGain([&](float x) { return a.process(x); }, 5000.0, 0.002);
    const double gb = measureGain([&](float x) { return b.process(x); }, 5000.0, 0.002);
    CHECK(ga == doctest::Approx(gb).epsilon(1e-6));
}

TEST_CASE("RBJ biquads match their analog prototypes") {
    // Each cookbook filter is a bilinear transform of an analog prototype; with
    // W = tan(pi f / fs) / tan(pi f0 / fs) and A = 10^(dB / 40):
    //   peaking     |H|^2 = ((1 - W^2)^2 + (A W / Q)^2) / ((1 - W^2)^2 + (W / (A Q))^2)
    //   low shelf   H = A (s^2 + (sqrt(A) / Q) s + A) / (A s^2 + (sqrt(A) / Q) s + 1)
    //   high shelf  H = A (A s^2 + (sqrt(A) / Q) s + 1) / (s^2 + (sqrt(A) / Q) s + A)
    for (double f0 : {120.0, 1000.0, 6000.0}) {
        for (double db : {-12.0, -3.0, 6.0, 15.0}) {
            for (double q : {0.7071, 2.5}) {
                for (double f : kProbe) {
                    const double A = std::pow(10.0, db / 40.0), w = warped(f, f0);
                    const std::complex<double> s(0.0, w);
                    const double sa = std::sqrt(A) / q;

                    Biquad pk, ls, hs;
                    pk.setPeaking((float)f0, (float)q, (float)db, kSr);
                    ls.setLowShelf((float)f0, (float)q, (float)db, kSr);
                    hs.setHighShelf((float)f0, (float)q, (float)db, kSr);

                    const double pkExpect = std::sqrt(((1 - w * w) * (1 - w * w) + (A * w / q) * (A * w / q)) /
                                                      ((1 - w * w) * (1 - w * w) + (w / (A * q)) * (w / (A * q))));
                    const double lsExpect = std::abs(A * (s * s + sa * s + A) / (A * s * s + sa * s + 1.0));
                    const double hsExpect = std::abs(A * (A * s * s + sa * s + 1.0) / (s * s + sa * s + A));

                    CAPTURE(f0);
                    CAPTURE(db);
                    CAPTURE(q);
                    CAPTURE(f);
                    CHECK(measureGain([&](float x) { return pk.process(x); }, f, 0.05, 9600) == doctest::Approx(pkExpect).epsilon(0.01));
                    CHECK(measureGain([&](float x) { return ls.process(x); }, f, 0.05, 9600) == doctest::Approx(lsExpect).epsilon(0.01));
                    CHECK(measureGain([&](float x) { return hs.process(x); }, f, 0.05, 9600) == doctest::Approx(hsExpect).epsilon(0.01));
                    // The curve-drawing helper agrees with the filter itself.
                    CHECK((double)pk.magnitude((float)f, kSr) == doctest::Approx(pkExpect).epsilon(0.01));
                    CHECK((double)ls.magnitude((float)f, kSr) == doctest::Approx(lsExpect).epsilon(0.01));
                    CHECK((double)hs.magnitude((float)f, kSr) == doctest::Approx(hsExpect).epsilon(0.01));
                }
            }
        }
    }
    // The landmarks: a bell has its full gain at the centre, a shelf at the far end.
    Biquad b;
    b.setPeaking(1000.f, 1.f, 9.f, kSr);
    CHECK(20.0 * std::log10(measureGain([&](float x) { return b.process(x); }, 1000.0)) == doctest::Approx(9.0).epsilon(0.01));
    b.reset();
    b.setLowShelf(1000.f, 0.7071f, -8.f, kSr);
    CHECK(20.0 * std::log10(measureGain([&](float x) { return b.process(x); }, 20.0)) == doctest::Approx(-8.0).epsilon(0.02));
    b.reset();
    b.setHighShelf(1000.f, 0.7071f, 5.f, kSr);
    CHECK(20.0 * std::log10(measureGain([&](float x) { return b.process(x); }, 20000.0)) == doctest::Approx(5.0).epsilon(0.02));
    b.reset();
    b.setIdentity();
    CHECK(b.process(0.37f) == 0.37f);
    // Zero gain is a straight wire, to rounding.
    b.setPeaking(1000.f, 1.f, 0.f, kSr);
    CHECK(measureGain([&](float x) { return b.process(x); }, 3000.0) == doctest::Approx(1.0).epsilon(1e-4));
}
