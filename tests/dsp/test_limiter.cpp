// SPDX-License-Identifier: GPL-3.0-or-later
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

#include "doctest.h"
#include "dsp/limiter.h"
#include "dsp/osc.h"
#include "dsp_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

// Runs stereo buffers through the limiter in 64-frame blocks, as the host does.
void run(StereoLimiter& lim, std::vector<float>& l, std::vector<float>& r) {
    for (size_t at = 0; at < l.size(); at += 64) {
        const size_t n = l.size() - at < 64 ? l.size() - at : 64;
        lim.process(&l[at], &r[at], (int)n);
    }
}

float peakOf(const std::vector<float>& x, size_t from = 0) {
    float p = 0.f;
    for (size_t i = from; i < x.size(); ++i) p = std::fmax(p, std::fabs(x[i]));
    return p;
}

}  // namespace

TEST_CASE("limiter never lets a sample past its ceiling") {
    for (float ceiling : {0.98f, 0.5f, 1.f}) {
        StereoLimiter lim;
        lim.prepare(kSr);
        lim.setCeiling(ceiling);
        Noise n;
        n.seed(21);
        std::vector<float> l, r;
        // Quiet noise, then noise far over, a full-scale square, lone spikes, a slow huge
        // sine, hard-panned bursts, and silence between: everything a mix could throw.
        for (int i = 0; i < 20000; ++i) { l.push_back(0.2f * n.next()); r.push_back(0.2f * n.next()); }
        for (int i = 0; i < 20000; ++i) { l.push_back(40.f * n.next()); r.push_back(40.f * n.next()); }
        for (int i = 0; i < 20000; ++i) { const float s = (i / 100) % 2 ? 3.f : -3.f; l.push_back(s); r.push_back(-s); }
        for (int i = 0; i < 20000; ++i) { l.push_back(i % 5000 == 0 ? 1000.f : 0.f); r.push_back(i % 7000 == 3 ? -1e6f : 0.f); }
        for (int i = 0; i < 20000; ++i) { l.push_back(8.f * (float)std::sin(2.0 * kTestPi * 31.0 * i / 48000.0)); r.push_back(0.f); }
        for (int i = 0; i < 20000; ++i) { l.push_back(0.f); r.push_back((i / 3000) % 2 ? 5.f * n.next() : 0.f); }
        for (int i = 0; i < 20000; ++i) { l.push_back(1e30f * n.next()); r.push_back(1e-30f * n.next()); }
        run(lim, l, r);
        const float peak = std::fmax(peakOf(l), peakOf(r));
        int notFinite = 0;
        for (size_t i = 0; i < l.size(); ++i)
            if (!std::isfinite(l[i]) || !std::isfinite(r[i])) ++notFinite;
        CAPTURE(ceiling);
        CHECK(notFinite == 0);
        CHECK(peak <= ceiling);
        CHECK(lim.ceiling() == ceiling);
    }
}

TEST_CASE("limiter turns infinities and NaN into the ceiling and recovers") {
    StereoLimiter lim;
    lim.prepare(kSr);
    std::vector<float> l(4800, 0.1f), r(4800, 0.1f);
    l[100] = std::numeric_limits<float>::infinity();
    r[200] = -std::numeric_limits<float>::infinity();
    l[300] = std::numeric_limits<float>::quiet_NaN();
    r[300] = std::numeric_limits<float>::quiet_NaN();
    run(lim, l, r);
    int bad = 0;
    for (size_t i = 0; i < l.size(); ++i)
        if (!(std::fabs(l[i]) <= 0.98f) || !(std::fabs(r[i]) <= 0.98f)) ++bad;
    CHECK(bad == 0);
    // Later, the quiet signal is back as it went in.
    std::vector<float> l2(96000, 0.1f), r2(96000, -0.1f);
    run(lim, l2, r2);
    CHECK(l2.back() == 0.1f);
    CHECK(r2.back() == -0.1f);
    CHECK(lim.gain() == 1.f);
}

TEST_CASE("limiter leaves signals under its threshold untouched") {
    StereoLimiter lim;
    lim.prepare(kSr);
    Noise n;
    n.seed(4);
    std::vector<float> l, r;
    for (int i = 0; i < 48000; ++i) {
        l.push_back(0.85f * n.next());
        r.push_back(0.85f * (float)std::sin(2.0 * kTestPi * 440.0 * i / 48000.0));
    }
    const std::vector<float> l0 = l, r0 = r;
    run(lim, l, r);
    int changed = 0;
    for (size_t i = 0; i < l.size(); ++i)
        if (l[i] != l0[i] || r[i] != r0[i]) ++changed;
    CHECK(changed == 0);
    CHECK(lim.gain() == 1.f);
    CHECK(lim.threshold() < lim.ceiling());
}

TEST_CASE("limiter rides the gain on a steady overload instead of clipping it") {
    // A sine 12 dB over: after the attack it should come out as a sine at the threshold,
    // with little distortion, not as a flat-topped wave.
    StereoLimiter lim;
    lim.prepare(kSr);
    std::vector<float> l, r;
    for (int i = 0; i < 96000; ++i) {
        const float s = 4.f * (float)std::sin(2.0 * kTestPi * 1000.0 * i / 48000.0);
        l.push_back(s);
        r.push_back(s);
    }
    run(lim, l, r);
    // Measure the last 4800 samples (100 whole cycles): fundamental against everything else.
    double s = 0.0, c = 0.0, total = 0.0;
    for (size_t i = l.size() - 4800; i < l.size(); ++i) {
        const double ph = 2.0 * kTestPi * 1000.0 * (double)i / 48000.0;
        s += l[i] * std::sin(ph);
        c += l[i] * std::cos(ph);
        total += (double)l[i] * (double)l[i];
    }
    const double fundAmp = 2.0 * std::sqrt(s * s + c * c) / 4800.0;
    const double fundPower = fundAmp * fundAmp / 2.0, power = total / 4800.0;
    const double thd = std::sqrt(std::fmax(0.0, power - fundPower) / fundPower);
    std::printf("limiter, 1 kHz sine 12 dB over: output peak %.3f, distortion %.2f%%, gain %.3f\n",
                (double)peakOf(l, l.size() - 4800), 100.0 * thd, (double)lim.gain());
    CHECK(peakOf(l, l.size() - 4800) <= 0.98f);
    CHECK(peakOf(l, l.size() - 4800) > 0.8f);  // and it is not turned down more than needed
    CHECK(thd < 0.03);
    CHECK(lim.gain() == doctest::Approx(lim.threshold() / 4.f).epsilon(0.05));
}

TEST_CASE("limiter release depends on the programme") {
    // After one stray peak the gain is back within about 130 ms; after a long loud passage
    // it takes several times longer.
    auto recoveryMs = [](int loudSamples) {
        StereoLimiter lim;
        lim.prepare(kSr);
        Noise n;
        n.seed(2);
        std::vector<float> l, r;
        for (int i = 0; i < loudSamples; ++i) {
            const float s = 6.f * n.next();
            l.push_back(s);
            r.push_back(s);
        }
        run(lim, l, r);
        CHECK(lim.gain() < 0.5f);
        float zl[1] = {0.f}, zr[1] = {0.f};
        int samples = 0;
        while (lim.gain() < 0.9f && samples < 480000) {
            lim.process(zl, zr, 1);
            ++samples;
        }
        return samples / 48.0;
    };
    const double brief = recoveryMs(48);       // a 1 ms burst
    const double sustained = recoveryMs(96000);  // two seconds of it
    std::printf("limiter recovery to -1 dB: %.0f ms after a 1 ms burst, %.0f ms after 2 s\n", brief, sustained);
    CHECK(brief < 200.0);
    CHECK(sustained > 2.5 * brief);
    CHECK(sustained < 3000.0);
}

TEST_CASE("limiter links the two channels") {
    // A loud left channel turns the quiet right channel down by the same amount, so the
    // stereo image does not move.
    StereoLimiter lim;
    lim.prepare(kSr);
    std::vector<float> l(48000, 3.f), r(48000, 0.3f);
    run(lim, l, r);
    CHECK(l.back() / r.back() == doctest::Approx(10.f).epsilon(0.02));
    lim.reset();
    CHECK(lim.gain() == 1.f);
}
