// SPDX-License-Identifier: GPL-3.0-or-later
// nami.grotto: decay times, tone, stereo, smoothness, hold, the spring, and what it publishes.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engines/fx/grotto.h"
#include "fx_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

// Wet only, no predelay, no motion; tests turn on what they are about.
void clean(Grotto& g, int kind = Grotto::kHall) {
    g.setParam(Grotto::kSize, 0.5f);
    g.setParam(Grotto::kDecay, 0.55f);
    g.setParam(Grotto::kTone, 0.5f);
    g.setParam(Grotto::kMix, 1.f);
    g.setParam(Grotto::kKind, (float)kind / 3.f);
    g.setParam(Grotto::kPredelay, 0.f);
    g.setParam(Grotto::kMotion, 0.f);
    g.setParam(Grotto::kHold, 0.f);
}

double decayKnobSeconds(float v) { return 0.2 * std::pow(100.0, (double)v); }

const char* const kKindNames[4] = {"room", "plate", "hall", "spring"};

// The tail of a centred snare hit, wet only.
Stereo snareTail(Grotto& g, int seconds) {
    Stereo io = silence(48000 * seconds);
    addSnare(io, 0, 0.8f);
    process(g, io);
    return io;
}

}  // namespace

TEST_CASE("Grotto: module info") {
    const ModuleInfo& info = Grotto::moduleInfo();
    CHECK(std::string(info.id) == "nami.grotto");
    CHECK(std::string(info.name) == "Grotto");
    CHECK(info.kind == ModuleKind::Effect);
    const char* ids[8] = {"size", "decay", "tone", "mix", "kind", "predelay", "motion", "hold"};
    for (int i = 0; i < 8; ++i) {
        REQUIRE(paramAt(info, i));
        CHECK(std::string(paramAt(info, i)->id) == ids[i]);
    }
    CHECK(paramAt(info, Grotto::kKind)->steps == 4);
    CHECK(std::string(paramAt(info, Grotto::kKind)->labels[3]) == "spring");
    CHECK(paramAt(info, Grotto::kHold)->steps == 2);
    CHECK(shownValue(*paramAt(info, Grotto::kDecay), 0.f) == doctest::Approx(0.2));
    CHECK(shownValue(*paramAt(info, Grotto::kDecay), 1.f) == doctest::Approx(20.0));
    CHECK(shownValue(*paramAt(info, Grotto::kPredelay), 1.f) == doctest::Approx(250.0));
}

TEST_CASE("Grotto: the decay time follows the decay control") {
    enableFlushToZero();
    for (int kind = 0; kind < 4; ++kind) {
        double last = 0.0;
        for (float v : {0.3f, 0.45f, 0.55f, 0.65f, 0.75f}) {
            Grotto g;
            clean(g, kind);
            g.setParam(Grotto::kDecay, v);
            const double shown = decayKnobSeconds(v);
            const int seconds = (int)(shown * 1.6) + 2;
            Stereo io = silence(48000 * seconds);
            addNoise(io, 0, 4800, 0.5f, 3, true);  // a 100 ms burst
            process(g, io);
            const double t = decayTime(io, 4800, io.frames(), 30.0);
            std::printf("Grotto %s, decay %.2f (shows %.2f s): measured RT60 %.2f s\n", kKindNames[kind], (double)v, shown, t);
            CAPTURE(kKindNames[kind]);
            CAPTURE(v);
            CHECK(t > shown / 1.5);
            CHECK(t < shown * 1.5);
            CHECK(t > last);
            last = t;
        }
    }
    // The short and long ends move the same way.
    Grotto shortest, longest;
    clean(shortest);
    clean(longest);
    shortest.setParam(Grotto::kDecay, 0.f);
    longest.setParam(Grotto::kDecay, 1.f);
    Stereo a = silence(48000 * 2), b = silence(48000 * 40);
    addNoise(a, 0, 4800, 0.5f, 3, true);
    addNoise(b, 0, 4800, 0.5f, 3, true);
    process(shortest, a);
    process(longest, b);
    const double ta = decayTime(a, 4800, a.frames(), 30.0), tb = decayTime(b, 4800, b.frames(), 30.0);
    std::printf("Grotto, decay at the ends: %.2f s (shows 0.2) and %.1f s (shows 20)\n", ta, tb);
    CHECK(ta < 0.5);
    CHECK(tb > 13.0);
    CHECK(tb < 30.0);
}

TEST_CASE("Grotto: tone darkens the tail, and the bright end thins the bass") {
    enableFlushToZero();
    double centroid[3];
    const float tones[3] = {0.f, 0.5f, 1.f};
    for (int k = 0; k < 3; ++k) {
        Grotto g;
        clean(g);
        g.setParam(Grotto::kTone, tones[k]);
        Stereo io = silence(48000 * 3);
        addNoise(io, 0, 9600, 0.5f, 4, true);
        process(g, io);
        centroid[k] = spectralCentroid(io.l, 24000, 32768);
        std::printf("Grotto tone %.1f: tail centroid %.0f Hz\n", (double)tones[k], centroid[k]);
    }
    CHECK(centroid[0] < 0.7 * centroid[1]);
    CHECK(centroid[1] < 0.8 * centroid[2]);
    // The low cut at the bright end: noise in the band of a 60 Hz bin falls.
    Grotto dark, bright;
    clean(dark);
    clean(bright);
    dark.setParam(Grotto::kTone, 0.5f);
    bright.setParam(Grotto::kTone, 1.f);
    Stereo a = silence(48000 * 3), b = silence(48000 * 3);
    addSine(a, 50.0, 0.3f, 0, 48000);
    addSine(b, 50.0, 0.3f, 0, 48000);
    process(dark, a);
    process(bright, b);
    const double la = toneAmplitude(a.l, 48000, 72000, 50.0), lb = toneAmplitude(b.l, 48000, 72000, 50.0);
    std::printf("Grotto: 50 Hz in the tail, tone 0.5 %.4f, tone 1 %.4f\n", la, lb);
    CHECK(lb < 0.6 * la);
}

TEST_CASE("Grotto: the two sides of the tail are decorrelated") {
    enableFlushToZero();
    for (int kind = 0; kind < 4; ++kind) {
        Grotto g;
        clean(g, kind);
        g.setParam(Grotto::kMotion, 0.3f);
        const Stereo io = snareTail(g, 2);
        const double c = correlation(io.l, io.r, 4800, 72000);
        std::printf("Grotto %s: left/right correlation of a centred snare's tail %.3f\n", kKindNames[kind], c);
        CAPTURE(kKindNames[kind]);
        CHECK(std::fabs(c) < 0.35);
        CHECK(rms(io.l, 4800, 72000) > 0.003);
        CHECK(rms(io.r, 4800, 72000) > 0.003);
    }
}

TEST_CASE("Grotto: a click does not ring metallic") {
    // The tail's spectrum 0.1 to 1.1 s after a click (which has a flat spectrum of its own),
    // averaged over 85 ms windows, against white noise fading at the same decay rate,
    // measured the same way: how far the strongest frequency stands above its neighbours
    // (within 200 Hz), over 200 Hz .. 4 kHz, where the tail's energy is. A single feedback
    // comb, the classic metallic ring, is measured for scale.
    enableFlushToZero();
    const size_t n = 4096;
    auto measure = [&](const std::vector<float>& x, double* at) {
        return peakiness(averagedSpectrum(x, 4800, 52800, n), kFs, n, 200.0, 4000.0, 16, at);
    };
    auto fadingNoise = [&](double rt60) {
        std::vector<float> x(96000);
        Rng rng(21);
        for (size_t i = 0; i < x.size(); ++i) x[i] = (float)std::exp(-6.9078 * (double)i / (rt60 * kFs)) * rng.bipolar();
        return measure(x, nullptr);
    };
    std::vector<float> comb(96000, 0.f);
    comb[0] = 1.f;
    for (size_t i = 480; i < comb.size(); ++i) comb[i] += 0.93f * comb[i - 480];
    double at = 0.0;
    const double ring = measure(comb, &at);
    std::printf("Grotto ringing measure: a comb filter %.0f\n", ring);
    for (int kind = 0; kind < 3; ++kind) {
        for (float size : {0.f, 0.45f, 1.f}) {
            for (float decay : {0.35f, 0.55f}) {
                Grotto g;
                clean(g, kind);
                g.setParam(Grotto::kSize, size);
                g.setParam(Grotto::kDecay, decay);
                g.setParam(Grotto::kMotion, 0.3f);
                Stereo io = silence(48000 * 2);
                io.l[0] = io.r[0] = 0.8f;
                process(g, io);
                const double pk = measure(io.l, &at);
                const double ref = fadingNoise(decayKnobSeconds(decay));
                std::printf("Grotto %s, size %.2f, decay %.2f s: ringing measure %.1f at %.0f Hz (fading noise %.1f)\n",
                            kKindNames[kind], (double)size, decayKnobSeconds(decay), pk, at, ref);
                CAPTURE(kKindNames[kind]);
                CAPTURE(size);
                CAPTURE(decay);
                CHECK(pk < 0.01 * ring);
                // About as smooth as noise everywhere except the smallest room (a tiled
                // cupboard, whose few modes do ring, as a real one's would).
                if (!(kind == Grotto::kRoom && size == 0.f)) CHECK(pk < 3.0 * ref);
            }
        }
    }
}

TEST_CASE("Grotto: the spring's dispersion turns a click into a falling chirp") {
    enableFlushToZero();
    Grotto g;
    clean(g, Grotto::kSpring);
    g.setParam(Grotto::kSize, 0.5f);
    Stereo io = silence(48000);
    io.l[0] = io.r[0] = 0.8f;
    process(g, io);
    // Where each band's energy arrives in the first echo, and in the third.
    const std::vector<double> hi = bandPass(io.l, 3000.0, 4.0), lo = bandPass(io.l, 500.0, 4.0);
    // The spring's length at size 0.5; a pass also takes the 48-sample wavefront and the
    // cascade's group delay (about 2 samples a stage at 3 kHz, 8 at 500 Hz).
    const double len = 0.018 * std::pow(45.0 / 18.0, 0.5) * 48000.0;
    const size_t w0 = (size_t)(len * 0.8), w1 = (size_t)(len * 1.45);
    const double hiAt = (double)energyPeakAt(hi, w0, w1), loAt = (double)energyPeakAt(lo, w0, w1);
    std::printf("Grotto spring: first echo, 3 kHz at %.1f ms, 500 Hz at %.1f ms\n", hiAt / 48.0, loAt / 48.0);
    CHECK(loAt - hiAt > 0.002 * 48000.0);  // the lows come at least 2 ms behind the highs
    // Each pass smears it further: by the third echo the lows have fallen further behind.
    const size_t v0 = (size_t)(len * 2.9), v1 = (size_t)(len * 4.2);
    const double hi3 = (double)energyPeakAt(hi, v0, v1), lo3 = (double)energyPeakAt(lo, v0, v1);
    std::printf("Grotto spring: third echo, 3 kHz at %.1f ms, 500 Hz at %.1f ms\n", hi3 / 48.0, lo3 / 48.0);
    CHECK(lo3 - hi3 > loAt - hiAt);
}

TEST_CASE("Grotto: hold freezes the tail and stops taking input") {
    enableFlushToZero();
    Stereo runs[2];
    for (int k = 0; k < 2; ++k) {
        Grotto g;
        clean(g);
        g.setParam(Grotto::kMotion, 0.3f);
        Stereo head = silence(48000);
        addNoise(head, 0, 24000, 0.5f, 6, true);
        process(g, head);
        g.setParam(Grotto::kHold, 1.f);
        Stereo tail = silence(48000 * 25);
        if (k == 1) addNoise(tail, 48000 * 2, 48000 * 3, 0.9f, 7, true);  // played into the frozen tail
        process(g, tail);
        runs[k] = tail;
    }
    const double early = rms(runs[0].l, 48000, 96000), late = rms(runs[0].l, 48000 * 23, 48000 * 24);
    std::printf("Grotto held: rms %.4f after 1 s, %.4f after 23 s\n", early, late);
    CHECK(early > 0.01);
    CHECK(late > 0.85 * early);  // within about 1.4 dB after 23 s (the top dulls a little)
    CHECK(late < 1.05 * early);
    // What was played while held never reached the tank; once the fade is over the two runs
    // are the same.
    float worst = 0.f;
    for (size_t i = 4800; i < runs[0].frames(); ++i) worst = std::fmax(worst, std::fabs(runs[0].l[i] - runs[1].l[i]));
    CHECK(worst < 1e-6f);
}

TEST_CASE("Grotto: no build-up or drift at the longest decay") {
    enableFlushToZero();
    Grotto g;
    clean(g);
    g.setParam(Grotto::kDecay, 1.f);
    Stereo io = silence(48000 * 30);
    addNoise(io, 0, io.frames(), 0.5f, 8, true);
    for (size_t i = 0; i < io.frames(); ++i) {
        io.l[i] += 0.2f;  // a DC offset on the way in
        io.r[i] -= 0.1f;
    }
    process(g, io);
    const double a = rms(io.l, 48000 * 18, 48000 * 22), b = rms(io.l, 48000 * 26, 48000 * 30);
    std::printf("Grotto at 20 s decay under steady noise: rms %.3f at 18-22 s, %.3f at 26-30 s, mean %.4f\n", a, b,
                mean(io.l, 48000 * 20, 48000 * 30));
    CHECK(b < 1.15 * a);
    CHECK(std::fabs(mean(io.l, 48000 * 20, 48000 * 30)) < 0.01);
    CHECK(std::fabs(mean(io.r, 48000 * 20, 48000 * 30)) < 0.01);
    CHECK(peak(io) < 4.f);
}

TEST_CASE("Grotto: predelay delays the tail") {
    for (float v : {0.f, 0.2f, 0.6f}) {
        Grotto g;
        clean(g, Grotto::kRoom);  // the room's first reflection comes 3 ms after the predelay
        g.setParam(Grotto::kPredelay, v);
        Stereo io = silence(48000);
        io.l[0] = io.r[0] = 1.f;
        process(g, io);
        size_t first = 0;
        while (first < io.frames() && std::fabs(io.l[first]) < 1e-4f && std::fabs(io.r[first]) < 1e-4f) ++first;
        const double ms = (double)first / 48.0, expect = 250.0 * v;
        std::printf("Grotto predelay %.2f: first sound after %.1f ms (asked %.1f ms)\n", (double)v, ms, expect);
        CHECK(ms >= expect);
        CHECK(ms < expect + 12.0);  // plus the diffusers and the shortest line
    }
}

TEST_CASE("Grotto: publishes what its scene needs") {
    enableFlushToZero();
    Grotto g;
    g.setParam(Grotto::kSize, 0.3f);
    g.setParam(Grotto::kDecay, 0.6f);
    g.setParam(Grotto::kMotion, 0.8f);
    LiveState live;
    g.publish(live);
    CHECK(live.v[Grotto::kLiveEnergy] == 0.f);
    CHECK(live.level == 0.f);

    Stereo io = silence(48000 * 3);
    addSnare(io, 0, 0.9f);
    float energyEarly = 0.f, phase0 = -1.f;
    int phaseMoves = 0;
    LiveState mid;
    for (size_t at = 0; at < io.frames(); at += kBlock) {
        g.process(&io.l[at], &io.r[at], kBlock, HostClock());
        g.publish(live);
        if (at == 48000 / 4 / kBlock * kBlock) energyEarly = live.v[Grotto::kLiveEnergy];
        if (at == 38400) mid = live;  // 0.8 s after the hit
        if (live.v[Grotto::kLiveMotion] != phase0) ++phaseMoves;
        phase0 = live.v[Grotto::kLiveMotion];
        CHECK(live.v[Grotto::kLiveMotion] >= 0.f);
        CHECK(live.v[Grotto::kLiveMotion] < 1.f);
    }
    CHECK(live.v[Grotto::kLiveSize] == doctest::Approx(0.3f));
    CHECK(live.v[Grotto::kLiveDecay] == doctest::Approx(0.6f));
    CHECK(live.v[Grotto::kLiveKind] == doctest::Approx(2.f / 3.f));
    CHECK(live.v[Grotto::kLiveHold] == 0.f);
    CHECK(energyEarly > 0.3f);
    CHECK(live.v[Grotto::kLiveEnergy] < energyEarly);  // the tail is falling
    CHECK(phaseMoves > 1000);
    // The scope's envelope 0.8 s after the hit: quiet before it, highest near it (about 100
    // points in, oldest first), falling after it.
    int top = 0;
    for (int k = 0; k < 128; ++k)
        if (mid.scope[k] > mid.scope[top]) top = k;
    std::printf("Grotto scope 0.8 s after a hit: top %.2f at point %d, last %.2f\n", (double)mid.scope[top], top,
                (double)mid.scope[127]);
    CHECK(top > 20);  // the hit is 27 points in; the tail builds for a few tens of ms
    CHECK(top < 48);
    CHECK(mid.scope[top] > 0.5f);
    CHECK(mid.scope[0] < 0.1f);
    CHECK(mid.scope[127] < mid.scope[top] - 0.1f);
    for (int k = top + 8; k < 128; k += 8) CHECK(mid.scope[k] <= mid.scope[k - 8] + 0.05f);
}
