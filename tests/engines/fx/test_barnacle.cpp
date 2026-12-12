// SPDX-License-Identifier: GPL-3.0-or-later
// nami.barnacle: transparency at the top, step sizes from rate and bits, jitter, dither,
// what each kind's wear does, the gate, and what it publishes.
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engines/fx/barnacle.h"
#include "fx_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

// Everything off: full rate, full bits, no wear, filter open, no gate, wet only.
void clean(Barnacle& b, int kind = Barnacle::kCrush) {
    b.setParam(Barnacle::kRate, 1.f);
    b.setParam(Barnacle::kBits, 1.f);
    b.setParam(Barnacle::kWear, 0.f);
    b.setParam(Barnacle::kMix, 1.f);
    b.setParam(Barnacle::kKind, (float)kind / 2.f);
    b.setParam(Barnacle::kJitter, 0.f);
    b.setParam(Barnacle::kFilter, 1.f);
    b.setParam(Barnacle::kGate, 0.f);
}

double rateHz(float v) { return 500.0 * std::pow(96.0, (double)v); }

// Lengths of the runs of equal output values from `from` on.
std::vector<int> runs(const std::vector<float>& x, size_t from) {
    std::vector<int> out;
    int n = 1;
    for (size_t i = from + 1; i < x.size(); ++i) {
        if (x[i] == x[i - 1]) {
            ++n;
        } else {
            out.push_back(n);
            n = 1;
        }
    }
    return out;
}

}  // namespace

TEST_CASE("Barnacle: module info") {
    const ModuleInfo& info = Barnacle::moduleInfo();
    CHECK(std::string(info.id) == "nami.barnacle");
    CHECK(std::string(info.name) == "Barnacle");
    const char* ids[8] = {"rate", "bits", "wear", "mix", "kind", "jitter", "filter", "gate"};
    for (int i = 0; i < 8; ++i) {
        REQUIRE(paramAt(info, i));
        CHECK(std::string(paramAt(info, i)->id) == ids[i]);
    }
    CHECK(paramAt(info, Barnacle::kKind)->steps == 3);
    CHECK(std::string(paramAt(info, Barnacle::kKind)->labels[2]) == "radio");
    CHECK(shownValue(*paramAt(info, Barnacle::kRate), 1.f) == doctest::Approx(48000.0));
    CHECK(shownValue(*paramAt(info, Barnacle::kRate), 0.f) == doctest::Approx(500.0));
    CHECK(shownValue(*paramAt(info, Barnacle::kBits), 1.f) == doctest::Approx(16.0));
    CHECK(shownValue(*paramAt(info, Barnacle::kBits), 0.f) == doctest::Approx(2.0));
}

TEST_CASE("Barnacle: transparent at the top, for every kind and any jitter") {
    for (int kind = 0; kind < 3; ++kind) {
        for (float jitter : {0.f, 1.f}) {
            Barnacle b;
            clean(b, kind);
            b.setParam(Barnacle::kJitter, jitter);
            Stereo in = silence(48000);
            addNoise(in, 0, 48000, 0.9f, 4, true);
            addSine(in, 50.0, 0.05f);
            Stereo io = in;
            process(b, io);
            CAPTURE(kind);
            CAPTURE(jitter);
            CHECK(io.sameAs(in));
        }
    }
    // The defaults (vinyl) with rate and bits at the top and no wear: transparent too.
    auto fx = makeFx("nami.barnacle");
    fx->setParam(Barnacle::kRate, 1.f);
    fx->setParam(Barnacle::kBits, 1.f);
    fx->setParam(Barnacle::kWear, 0.f);
    Stereo in = silence(48000);
    addNoise(in, 0, 48000, 0.9f, 5, true);
    Stereo io = in;
    process(*fx, io);
    CHECK(io.sameAs(in));
}

TEST_CASE("Barnacle: bits set the step size") {
    for (int bits : {3, 4, 6, 8}) {
        Barnacle b;
        clean(b);
        b.setParam(Barnacle::kBits, (float)(bits - 2) / 14.f);
        Stereo io = silence(48000);
        addSine(io, 97.0, 0.95f);
        process(b, io);
        const double step = std::pow(2.0, 1.0 - bits);
        double worst = 0.0;
        std::set<long> levels;
        for (size_t i = 4800; i < io.frames(); ++i) {
            const double q = io.l[i] / step;
            worst = std::fmax(worst, std::fabs(q - std::round(q)));
            levels.insert(std::lround(q));
        }
        std::printf("Barnacle %d bits: %zu levels used, every sample within %.2g steps of a multiple of %.6f\n", bits,
                    levels.size(), worst, step);
        CAPTURE(bits);
        CHECK(worst < 1e-3);
        CHECK((double)levels.size() > 0.8 * std::pow(2.0, bits) * 0.95);
        CHECK((double)levels.size() <= std::pow(2.0, bits) + 1.0);
    }
}

TEST_CASE("Barnacle: rate sets how long each value is held") {
    for (float v : {0.5f, 0.6f, 0.7f, 0.8f}) {
        Barnacle b;
        clean(b);
        b.setParam(Barnacle::kRate, v);
        Stereo io = silence(48000);
        addSine(io, 61.0, 0.8f);
        process(b, io);
        const std::vector<int> r = runs(io.l, 4800);
        double mean = 0.0;
        for (int n : r) mean += n;
        mean /= (double)r.size();
        const double want = 48000.0 / rateHz(v);
        std::printf("Barnacle rate %.2f (%.0f Hz): holds of %.2f samples on average (expect %.2f)\n", (double)v, rateHz(v), mean, want);
        CAPTURE(v);
        CHECK(mean == doctest::Approx(want).epsilon(0.05));
    }
    // Low in the range the holds are smoothed: no long runs of equal values, smaller steps.
    Barnacle hard, soft;
    clean(hard);
    clean(soft);
    hard.setParam(Barnacle::kRate, 0.45f);  // 3.9 kHz, the last hard setting
    soft.setParam(Barnacle::kRate, 0.1f);   // 790 Hz, smoothed
    Stereo a = silence(48000), c = silence(48000);
    addSine(a, 61.0, 0.8f);
    addSine(c, 61.0, 0.8f);
    process(hard, a);
    process(soft, c);
    double softMean = 0.0;
    const std::vector<int> rs = runs(c.l, 4800);
    for (int n : rs) softMean += n;
    softMean /= (double)rs.size();
    std::printf("Barnacle smoothed holds at 790 Hz: runs of %.2f equal samples on average; biggest step %.4f (hard at 3.9 kHz: %.4f)\n",
                softMean, (double)biggestStep(c.l, 4800, 48000), (double)biggestStep(a.l, 4800, 48000));
    CHECK(softMean < 2.0);
    CHECK(biggestStep(c.l, 4800, 48000) < biggestStep(a.l, 4800, 48000));
}

TEST_CASE("Barnacle: jitter varies the holds") {
    double spread[2];
    int k = 0;
    for (float j : {0.f, 1.f}) {
        Barnacle b;
        clean(b);
        b.setParam(Barnacle::kRate, 0.55f);
        b.setParam(Barnacle::kJitter, j);
        Stereo io = silence(48000);
        addSine(io, 61.0, 0.8f);
        process(b, io);
        const std::vector<int> r = runs(io.l, 4800);
        double mean = 0.0, var = 0.0;
        for (int n : r) mean += n;
        mean /= (double)r.size();
        for (int n : r) var += (n - mean) * (n - mean);
        spread[k++] = std::sqrt(var / (double)r.size()) / mean;
        std::printf("Barnacle jitter %.0f: hold lengths vary by %.2f of their mean\n", (double)j, spread[k - 1]);
    }
    CHECK(spread[0] < 0.15);  // only the rounding of a fractional hold to whole samples
    CHECK(spread[1] > 0.3);
}

TEST_CASE("Barnacle: dither lets a quiet tail fade instead of being chopped off") {
    Barnacle b;
    clean(b);
    b.setParam(Barnacle::kBits, 4.f / 14.f);  // 6 bits: a step of 1/32
    Stereo io = silence(48000 * 5);
    const double step = 1.0 / 32.0;
    for (size_t i = 0; i < 48000 * 3; ++i) {
        const float v = (float)(0.25 * std::exp(-(double)i / 30000.0) * std::sin(2.0 * kTestPi * 440.0 * i / 48000.0));
        io.l[i] = io.r[i] = v;
    }
    const Stereo in = io;
    process(b, io);
    // Where the tone has fallen to a third of a step it would round to nothing without
    // dither; with it the tone is still there.
    const size_t at = (size_t)(30000.0 * std::log(0.25 / (step / 3.0)));
    const double toneIn = toneAmplitude(in.l, at, at + 4800, 440.0), toneOut = toneAmplitude(io.l, at, at + 4800, 440.0);
    std::printf("Barnacle 6 bits: at %.2f s the tone is %.4f in, %.4f out (a step is %.4f)\n", (double)at / 48000.0, toneIn,
                toneOut, step);
    CHECK(toneOut > 0.5 * toneIn);
    // And once the input has stopped, the noise goes too: exact silence.
    CHECK(peak(io, 48000 * 4, 48000 * 5) == 0.f);
}

TEST_CASE("Barnacle: wear, kind by kind") {
    enableFlushToZero();
    // Crush: a hard digital clip, level-compensated: harmonics up, level not far off.
    {
        double h[2], lvl[2];
        int k = 0;
        for (float w : {0.f, 1.f}) {
            Barnacle b;
            clean(b, Barnacle::kCrush);
            b.setParam(Barnacle::kWear, w);
            Stereo io = silence(48000);
            addSine(io, 220.0, 0.4f);
            process(b, io);
            h[k] = harmonicRatio(io.l, 24000, 48000, 220.0);
            lvl[k++] = rms(io.l, 24000, 48000);
        }
        std::printf("Barnacle crush: harmonics %.3f -> %.3f, level %+.1f dB\n", h[0], h[1], 20.0 * std::log10(lvl[1] / lvl[0]));
        CHECK(h[1] > h[0] + 0.2);
        CHECK(std::fabs(20.0 * std::log10(lvl[1] / lvl[0])) < 6.0);
    }
    // Vinyl: noise and wow while sound plays, nothing once it has stopped.
    {
        Barnacle b;
        clean(b, Barnacle::kVinyl);
        b.setParam(Barnacle::kWear, 1.f);
        Stereo io = silence(48000 * 8);
        addSine(io, 1000.0, 0.3f, 0, 48000 * 4);
        LiveState live;
        float noiseSeen = 0.f, crackleSeen = 0.f;
        for (size_t at = 0; at < io.frames(); at += kBlock) {
            b.process(&io.l[at], &io.r[at], kBlock, HostClock());
            b.publish(live);
            if (at < 48000 * 4) {
                noiseSeen = std::fmax(noiseSeen, live.v[Barnacle::kLiveNoise]);
                crackleSeen = std::fmax(crackleSeen, live.v[Barnacle::kLiveCrackle]);
            }
        }
        // Pitch over 200 ms windows, long enough that the odd crackle hardly moves it.
        double lo = 1e9, hi = 0.0;
        for (size_t at = 24000; at + 9600 <= 48000 * 4; at += 4800) {
            const double f = crossingHz(io.l, at, at + 9600);
            lo = std::fmin(lo, f);
            hi = std::fmax(hi, f);
        }
        std::printf("Barnacle vinyl: noise meter up to %.2f, crackles up to %.2f, pitch %.2f .. %.2f Hz\n", (double)noiseSeen,
                    (double)crackleSeen, lo, hi);
        CHECK(noiseSeen > 0.2f);
        CHECK(crackleSeen > 0.05f);
        CHECK(hi / lo > 1.001);  // wow
        CHECK(hi / lo < 1.02);   // a little: within 1% either way
        CHECK(peak(io, 48000 * 6, 48000 * 8) == 0.f);
    }
    // Radio: the band narrows and the image goes to mono.
    {
        double low[2], high[2], mid[2], corr[2];
        int k = 0;
        for (float w : {0.f, 1.f}) {
            Barnacle b;
            clean(b, Barnacle::kRadio);
            b.setParam(Barnacle::kWear, w);
            Stereo io = silence(48000 * 2);
            addNoise(io, 0, io.frames(), 0.3f, 8, true);
            addSine(io, 80.0, 0.1f);
            addSine(io, 1000.0, 0.1f);
            addSine(io, 9000.0, 0.1f);
            process(b, io);
            low[k] = toneAmplitude(io.l, 48000, 96000, 80.0);
            mid[k] = toneAmplitude(io.l, 48000, 96000, 1000.0);
            high[k] = toneAmplitude(io.l, 48000, 96000, 9000.0);
            corr[k++] = correlation(io.l, io.r, 48000, 96000);
        }
        std::printf("Barnacle radio: 80 Hz %.3f -> %.3f, 1 kHz %.3f -> %.3f, 9 kHz %.3f -> %.3f, L/R correlation %.2f -> %.2f\n",
                    low[0], low[1], mid[0], mid[1], high[0], high[1], corr[0], corr[1]);
        CHECK(low[1] / mid[1] < 0.2 * low[0] / mid[0]);
        CHECK(high[1] / mid[1] < 0.1 * high[0] / mid[0]);
        CHECK(corr[1] > 0.95);
        CHECK(corr[1] > corr[0] + 0.4);  // (the tones are on both sides; the noise is not)
    }
}

TEST_CASE("Barnacle: the filter and the gate") {
    enableFlushToZero();
    {
        Barnacle b;
        clean(b);
        b.setParam(Barnacle::kFilter, 0.5f);  // 2 kHz
        Stereo io = silence(48000);
        addSine(io, 300.0, 0.2f);
        addSine(io, 8000.0, 0.2f);
        process(b, io);
        const double lo = toneAmplitude(io.l, 24000, 48000, 300.0), hi = toneAmplitude(io.l, 24000, 48000, 8000.0);
        std::printf("Barnacle filter at 2 kHz: 300 Hz %.3f, 8 kHz %.4f\n", lo, hi);
        CHECK(lo > 0.18);
        CHECK(hi < 0.02);
    }
    for (float level : {0.003f, 0.3f}) {
        Barnacle b;
        clean(b);
        b.setParam(Barnacle::kGate, 1.f);
        Stereo io = silence(48000);
        addSine(io, 300.0, level);
        process(b, io);
        const double ratio = toneAmplitude(io.l, 24000, 48000, 300.0) / level;
        std::printf("Barnacle gate fully on, tone at %.3f: comes out at %.3f of its level\n", (double)level, ratio);
        if (level < 0.01f) CHECK(ratio < 0.01);
        else CHECK(ratio > 0.95);
    }
}

TEST_CASE("Barnacle: publishes what its scene needs") {
    Barnacle b;
    clean(b);
    b.setParam(Barnacle::kRate, 0.5f);  // 4.9 kHz: holds of 9.8 samples
    b.setParam(Barnacle::kBits, 0.5f);  // 9 bits
    b.setParam(Barnacle::kWear, 0.3f);
    Stereo io = silence(48000);
    addSine(io, 200.0, 0.6f);
    process(b, io);
    LiveState live;
    b.publish(live);
    const double holdNorm = std::log2(48000.0 / rateHz(0.5f)) / std::log2(96.0);
    std::printf("Barnacle publish: hold %.3f (expect about %.3f), bits %.2f, wear %.2f, noise %.2f\n",
                (double)live.v[Barnacle::kLiveHold], holdNorm, (double)live.v[Barnacle::kLiveBits],
                (double)live.v[Barnacle::kLiveWear], (double)live.v[Barnacle::kLiveNoise]);
    CHECK(live.v[Barnacle::kLiveHold] == doctest::Approx(holdNorm).epsilon(0.05));
    CHECK(live.v[Barnacle::kLiveBits] == doctest::Approx(0.5f));
    CHECK(live.v[Barnacle::kLiveWear] == doctest::Approx(0.3f));
    CHECK(live.v[Barnacle::kLiveKind] == 0.f);
    CHECK(live.level > 0.3f);
    // The scope is the output every second frame, newest last, and shows the steps: runs of
    // equal points about five long.
    CHECK(live.scope[127] == doctest::Approx(0.5f * (io.l[47998] + io.r[47998])));
    int equal = 0;
    for (int k = 1; k < 128; ++k)
        if (live.scope[k] == live.scope[k - 1]) ++equal;
    CHECK(equal > 80);
}
