// SPDX-License-Identifier: GPL-3.0-or-later
// nami.eddy: a plain stream of grains gives back what went in, in time; pitched and reversed grains;
// sync and clock follow the tempo and the tape; freeze holds, loops, and lets go without a click;
// feedback is bounded; it sleeps when it has rung out and not while it holds something; a golden
// render; the same output however the stream is cut; and what it publishes.
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engines/fx/eddy.h"
#include "fx_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

float pos(int step, int steps) { return (float)step / (float)(steps - 1); }
float expPos(double v, double lo, double hi) { return (float)(std::log(v / lo) / std::log(hi / lo)); }

// Wet only, one repeat, no scatter, no spread, bright: the grains as they are.
void plain(Eddy& e, double ms, double sizeMs, double density) {
    e.setParam(Eddy::kTime, expPos(ms, 30.0, 2000.0));
    e.setParam(Eddy::kFeedback, 0.f);
    e.setParam(Eddy::kSize, expPos(sizeMs, 20.0, 500.0));
    e.setParam(Eddy::kMix, 1.f);
    e.setParam(Eddy::kTone, 1.f);
    e.setParam(Eddy::kDensity, expPos(density, 0.5, 8.0));
    e.setParam(Eddy::kSpread, 0.f);
    e.setParam(Eddy::kScatter, 0.f);
}

// Runs a buffer with the tape playing from `beat`.
void playThrough(Eddy& e, Stereo& io, double bpm, double beat = 0.0, float rate = 1.f, int block = kBlock) {
    const int frames = (int)io.frames();
    for (int at = 0; at < frames; at += block) {
        const int n = std::min(block, frames - at);
        HostClock c;
        c.bpm = bpm;
        c.playing = true;
        c.tapeRate = rate;
        c.beat = beat + (double)at * bpm * (double)rate / (60.0 * kFs);
        e.process(&io.l[(size_t)at], &io.r[(size_t)at], n, c);
    }
}

size_t firstAbove(const std::vector<float>& x, size_t from, float level) {
    for (size_t i = from; i < x.size(); ++i)
        if (std::fabs(x[i]) > level) return i;
    return x.size();
}

uint64_t fnv(const std::vector<float>& v) {
    uint64_t h = 1469598103934665603ull;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(v.data());
    for (size_t i = 0; i < v.size() * sizeof(float); ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

}  // namespace

TEST_CASE("Eddy: module info") {
    const ModuleInfo& info = Eddy::moduleInfo();
    CHECK(std::string(info.id) == "nami.eddy");
    CHECK(info.kind == ModuleKind::Effect);
    CHECK(info.pageCount == 2);
    const char* ids[16] = {"time",     "feedback", "size",    "mix",    "sync",  "tone",    "density", "freeze",
                           "interval", "share",    "reverse", "spread", "clock", "scatter", "shape",   "gaps"};
    for (int i = 0; i < 16; ++i) {
        REQUIRE(paramAt(info, i));
        CHECK(std::string(paramAt(info, i)->id) == ids[i]);
    }
    for (int i = 16; i < kParamsPerModule; ++i) CHECK(paramAt(info, i) == nullptr);
    CHECK(shownValue(*paramAt(info, Eddy::kTime), 0.f) == doctest::Approx(30.0));
    CHECK(shownValue(*paramAt(info, Eddy::kTime), 1.f) == doctest::Approx(2000.0));
    CHECK(shownValue(*paramAt(info, Eddy::kDensity), paramAt(info, Eddy::kDensity)->def) == doctest::Approx(3.0).epsilon(0.02));
}

TEST_CASE("Eddy: plain grains give back what went in, one delay later, at its level") {
    enableFlushToZero();
    for (double density : {2.0, 3.0, 4.0, 8.0}) {
        for (double size : {40.0, 200.0}) {
            Eddy e;
            plain(e, 250.0, size, density);
            Stereo in = silence(96000);
            addSine(in, 330.0, 0.3f);
            Stereo io = in;
            process(e, io);
            const int d = (int)e.delayFrames();
            CHECK(std::abs(d - 12000) < 4);
            const double back = rms(io.l, 48000, 96000), was = rms(in.l, 48000, 96000);
            double err = 0.0;
            for (size_t i = 48000; i < 96000; ++i) err += std::pow((double)io.l[i] - in.l[i - (size_t)d], 2.0);
            err = std::sqrt(err / 48000.0) / was;
            std::printf("Eddy density %.0f, %.0f ms: level %+.2f dB, error %.3f\n", density, size, 20.0 * std::log10(back / was), err);
            CAPTURE(density);
            CAPTURE(size);
            CHECK(std::fabs(20.0 * std::log10(back / was)) < 0.6);
            CHECK(err < 0.08);
        }
    }
}

TEST_CASE("Eddy: every setting of the cloud comes back near the level that went in") {
    enableFlushToZero();
    // Steady noise, wet only: size, density, scatter, reverse, and pitch may thin or thicken the
    // cloud but not make it much louder or quieter.
    double lowest = 100.0, loudest = -100.0;
    for (float density : {0.5f, 0.8f, 1.f}) {
        for (float size : {0.f, 0.5f, 1.f}) {
            for (int kind = 0; kind < 5; ++kind) {
                Eddy e;
                plain(e, 300.0, 100.0, 3.0);
                e.setParam(Eddy::kDensity, density);
                e.setParam(Eddy::kSize, size);
                e.setParam(Eddy::kSpread, 0.5f);
                if (kind >= 1) e.setParam(Eddy::kScatter, 0.4f);
                if (kind == 2) e.setParam(Eddy::kReverse, 1.f);
                if (kind == 3) {
                    e.setParam(Eddy::kInterval, 1.f);
                    e.setParam(Eddy::kShare, 1.f);
                }
                if (kind == 4) e.setParam(Eddy::kShape, 0.f);
                Stereo io = silence(48000 * 4);
                addNoise(io, 0, io.frames(), 0.3f, 7, true);
                const double in = rms(io.l, 96000, 192000);
                process(e, io);
                const double out = std::sqrt(0.5 * (std::pow(rms(io.l, 96000, 192000), 2.0) + std::pow(rms(io.r, 96000, 192000), 2.0)));
                const double db = 20.0 * std::log10(out / in);
                CAPTURE(kind);
                CAPTURE(density);
                CAPTURE(size);
                CHECK(std::fabs(db) < 4.5);
                lowest = std::min(lowest, db);
                loudest = std::max(loudest, db);
            }
        }
    }
    std::printf("Eddy: steady noise comes back between %+.1f and %+.1f dB\n", lowest, loudest);
}

TEST_CASE("Eddy: moved grains land on their pitch") {
    enableFlushToZero();
    const int st[4] = {-12, -7, 7, 12};
    for (int k = 0; k < 4; ++k) {
        Eddy e;
        plain(e, 300.0, 250.0, 2.0);
        e.setParam(Eddy::kInterval, pos(k + 1, Eddy::kIntervals));
        e.setParam(Eddy::kShare, 1.f);
        Stereo io = silence(48000 * 4);
        addSine(io, 440.0, 0.4f);
        process(e, io);
        const std::vector<double> p = averagedSpectrum(io.l, 48000, 192000, 16384);
        size_t best = 1;
        for (size_t i = 1; i < p.size(); ++i)
            if (p[i] > p[best]) best = i;
        const double got = (double)best * kFs / 16384.0, want = 440.0 * std::pow(2.0, st[k] / 12.0);
        std::printf("Eddy %+d st: strongest at %.0f Hz (want %.0f)\n", st[k], got, want);
        CAPTURE(st[k]);
        CHECK(std::fabs(got - want) < 9.0);
    }
}

TEST_CASE("Eddy: a reversed grain plays its stretch backwards, in time") {
    enableFlushToZero();
    // One grain on every quarter at 120, the delay a quarter too, and a hit whose decay lies
    // inside the grain: it comes back a beat later, rising into where its start was.
    for (int way = 0; way < 2; ++way) {
        Eddy e;
        plain(e, 500.0, 200.0, 1.0);
        e.setParam(Eddy::kSync, pos(6, Eddy::kSyncs));    // 1/4
        e.setParam(Eddy::kClock, pos(1, Eddy::kClocks));  // 1/4
        e.setParam(Eddy::kShape, 0.f);
        e.setParam(Eddy::kReverse, (float)way);
        Stereo io = silence(72000);
        for (int i = 0; i < 9600; ++i) io.l[(size_t)(24000 + i)] = io.r[(size_t)(24000 + i)] = 0.5f * (1.f - (float)i / 9600.f) * ((i / 50) % 2 ? 1.f : -1.f);
        playThrough(e, io, 120.0);
        const double early = rms(io.l, 48300, 48300 + 3000), late = rms(io.l, 48000 + 6300, 48000 + 9300);
        std::printf("Eddy %s: first part %.3f, last part %.3f\n", way ? "reversed" : "forwards", early, late);
        if (way) CHECK(late > 2.0 * early);
        else CHECK(early > 2.0 * late);
        CHECK(peak(io, 24000 + 9700, 47900) < 1e-4f);    // nothing between
        CHECK(peak(io, 48000 + 9700, 71900) < 2e-3f);    // (the high-pass settling)
    }
}

TEST_CASE("Eddy: sync and clock follow the tempo and the tape's speed") {
    enableFlushToZero();
    struct Case {
        double bpm;
        float rate;
        double frames;   // an eighth note
    };
    for (const Case& c : {Case{120.0, 1.f, 12000.0}, Case{90.0, 1.f, 16000.0}, Case{120.0, 0.5f, 24000.0}}) {
        Eddy e;
        plain(e, 300.0, 60.0, 1.0);
        e.setParam(Eddy::kSync, pos(3, Eddy::kSyncs));     // 1/8
        e.setParam(Eddy::kClock, pos(5, Eddy::kClocks));   // 1/16
        e.setParam(Eddy::kShape, 0.f);
        Stereo io = silence(96000);
        // A click train every sixteenth would hide a wrong delay; one short hit does not.
        addNoise(io, 24000, 1000, 0.5f, 3);
        Stereo pre = slice(io, 0, 96000);
        playThrough(e, pre, c.bpm, 0.0, c.rate);
        const size_t at = firstAbove(pre.l, 0, 0.02f);
        CAPTURE(c.bpm);
        CAPTURE(c.rate);
        CHECK((double)e.delayFrames() == doctest::Approx(c.frames).epsilon(0.0002));
        CHECK(std::fabs((double)at - (24000.0 + c.frames)) < 80.0);
    }
    // The tempo changes while it runs: the next grains read the new delay.
    Eddy e;
    plain(e, 300.0, 60.0, 3.0);
    e.setParam(Eddy::kSync, pos(3, Eddy::kSyncs));
    Stereo a = silence(24000);
    addSine(a, 220.0, 0.3f);
    playThrough(e, a, 120.0);
    CHECK(e.delayFrames() == 12000.f);
    Stereo b = silence(24000);
    addSine(b, 220.0, 0.3f);
    playThrough(e, b, 100.0, 1.0);
    CHECK(e.delayFrames() == 14400.f);
    CHECK(allFinite(b));
    // Grains on the grid: with the clock on sixteenths and short grains, steady noise comes out
    // in bursts that start on the sixteenths, wherever the tape was started.
    for (double beat : {0.0, 7.1}) {
        Eddy g;
        plain(g, 300.0, 40.0, 1.0);
        g.setParam(Eddy::kClock, pos(5, Eddy::kClocks));
        g.setParam(Eddy::kShape, 0.f);
        Stereo io = silence(96000);
        addNoise(io, 0, 96000, 0.4f, 5);
        playThrough(g, io, 120.0, beat);
        const double first = std::ceil((beat + 1.0) * 4.0) / 4.0;   // a line a beat or so in
        int on = 0;
        for (int k = 0; k < 8; ++k) {
            const size_t line = (size_t)std::llround((first + 0.25 * k - beat) * 24000.0);
            const bool quietBefore = peak(io, line - 2000, line - 4) < 1e-3f;
            const bool burst = rms(io.l, line + 200, line + 1500) > 0.05;
            on += quietBefore && burst ? 1 : 0;
        }
        CAPTURE(beat);
        CHECK(on == 8);
    }
}

TEST_CASE("Eddy: gaps leave grains out, and the same ones every time") {
    enableFlushToZero();
    auto render = [](float gaps) {
        Eddy e;
        plain(e, 300.0, 40.0, 1.0);
        e.setParam(Eddy::kClock, pos(5, Eddy::kClocks));
        e.setParam(Eddy::kShape, 0.f);
        e.setParam(Eddy::kGaps, gaps);
        Stereo io = silence(48000 * 9);
        addNoise(io, 0, io.frames(), 0.4f, 5);
        playThrough(e, io, 120.0);
        int on = 0;
        for (int k = 8; k < 72; ++k) on += rms(io.l, (size_t)k * 6000 + 200, (size_t)k * 6000 + 1500) > 0.05 ? 1 : 0;
        return std::make_pair(on, fnv(io.l));
    };
    const auto none = render(0.f), half = render(0.5f), all = render(1.f);
    std::printf("Eddy gaps: %d, %d, %d of 64 sixteenths\n", none.first, half.first, all.first);
    CHECK(none.first == 64);
    CHECK(half.first > 20);
    CHECK(half.first < 44);
    CHECK(all.first == 0);
    CHECK(render(0.5f).second == half.second);
}

TEST_CASE("Eddy: freeze holds what is in it, for as long as it is on, and nothing new goes in") {
    enableFlushToZero();
    for (int cloud = 0; cloud < 2; ++cloud) {
        Eddy e;
        if (cloud) {   // moved, reversed, scattered
            e.setParam(Eddy::kMix, 1.f);
            e.setParam(Eddy::kInterval, pos(5, Eddy::kIntervals));
            e.setParam(Eddy::kReverse, 0.5f);
            e.setParam(Eddy::kScatter, 0.6f);
            e.setParam(Eddy::kDensity, 0.9f);
        } else {
            plain(e, 400.0, 180.0, 3.0);
        }
        Stereo a = silence(48000 * 2);
        addSine(a, 220.0, 0.3f);
        process(e, a);
        e.setParam(Eddy::kFreeze, 1.f);
        // Twenty seconds of silence in: it goes on, as loud at the end as at the start.
        Stereo b = silence(48000 * 20);
        process(e, b);
        const double early = rms(b.l, 48000, 48000 * 5), late = rms(b.l, 48000 * 16, 48000 * 20);
        std::printf("Eddy frozen (%s): %.4f after 1 s, %.4f after 16 s\n", cloud ? "cloud" : "plain", early, late);
        CAPTURE(cloud);
        CHECK(early > 0.05);
        CHECK(late == doctest::Approx(early).epsilon(cloud ? 0.12 : 0.01));
        CHECK_FALSE(e.asleep());
        // Something new is not taken in: once it stops, there is nothing of it (a tone the held
        // one has no part of).
        Stereo c = silence(48000 * 4);
        addSine(c, 1870.0, 0.5f, 0, 48000 * 2);
        process(e, c);
        CHECK(toneAmplitude(c.l, 48000 * 2 + 9600, 48000 * 4, 1870.0) < 0.004);
        // Let go, it dies away and falls asleep.
        e.setParam(Eddy::kFreeze, 0.f);
        Stereo d = silence(48000 * 14);
        process(e, d);
        CHECK(peak(d, 48000 * 13, 48000 * 14) == 0.f);
        CHECK(e.asleep());
    }
}

TEST_CASE("Eddy: freeze comes and goes without a click") {
    enableFlushToZero();
    // A steady sine, caught and let go at awkward moments: no step out of proportion with the
    // sine's own, there or where the held loop comes round.
    for (int at : {48000, 61234, 70001}) {
        Eddy e;
        plain(e, 310.0, 180.0, 4.0);
        e.setParam(Eddy::kFeedback, 0.4f);
        Stereo a = silence((size_t)at), b = silence(96000), c = silence(96000);
        addSine(a, 220.0, 0.4f);
        for (size_t i = 0; i < b.frames(); ++i) b.l[i] = b.r[i] = 0.4f * (float)std::sin(2.0 * kTestPi * 220.0 * (double)((size_t)at + i) / kFs);
        for (size_t i = 0; i < c.frames(); ++i) c.l[i] = c.r[i] = 0.4f * (float)std::sin(2.0 * kTestPi * 220.0 * (double)((size_t)at + 96000 + i) / kFs);
        process(e, a);
        e.setParam(Eddy::kFreeze, 1.f);
        process(e, b);
        e.setParam(Eddy::kFreeze, 0.f);
        process(e, c);
        const float steady = biggestStep(a.l, 30000, a.frames());
        const float held = std::fmax(biggestStep(b.l, 0, b.frames()), std::fabs(b.l[0] - a.l.back()));
        const float after = std::fmax(biggestStep(c.l, 0, c.frames()), std::fabs(c.l[0] - b.l.back()));
        std::printf("Eddy freeze at %d: biggest step %.4f before, %.4f held, %.4f after\n", at, (double)steady, (double)held, (double)after);
        CHECK(held < 1.6f * steady + 0.01f);
        CHECK(after < 1.6f * steady + 0.01f);
    }
}

TEST_CASE("Eddy: no clicks when a control of the second page steps") {
    enableFlushToZero();
    const ModuleInfo& info = Eddy::moduleInfo();
    for (int index = 8; index < 16; ++index) {
        for (float to : {0.f, 1.f}) {
            Eddy e;
            e.setParam(Eddy::kInterval, 1.f);
            const float from = std::fabs(paramAt(info, index)->def - to) < 0.01f ? 1.f - to : paramAt(info, index)->def;
            e.setParam(index, from);
            Stereo a = silence(48000), b = silence(96000);
            addSine(a, 220.0, 0.4f);
            addSine(b, 220.0, 0.4f);
            process(e, a);
            e.setParam(index, to);
            process(e, b);
            const float steady = std::fmax(biggestStep(a.l, 24000, 48000), biggestStep(b.l, 48000, 96000));
            CAPTURE(index);
            CAPTURE(to);
            CHECK(biggestStep(b.l, 0, 4800) < 1.6f * steady + 0.02f);
        }
    }
}

TEST_CASE("Eddy: silence stays silence, also frozen with nothing in it, and it sleeps") {
    enableFlushToZero();
    for (float freeze : {0.f, 1.f}) {
        Eddy e;
        e.setParam(Eddy::kFeedback, 1.f);
        e.setParam(Eddy::kFreeze, freeze);
        Stereo q = silence(48000 * 4);
        process(e, q);
        CHECK(peak(q) == 0.f);
        CHECK(e.asleep());
        // Frozen before anything went in: it holds nothing, whatever is played over it.
        if (freeze > 0.f) {
            e.setParam(Eddy::kMix, 1.f);
            Stereo s = silence(48000 * 2);
            addSine(s, 220.0, 0.4f, 0, 48000);
            process(e, s);
            CHECK(peak(s, 4800, 48000 * 2) < 1e-5f);
        }
    }
    // Something that is not a number does not stay in it.
    Eddy e;
    Stereo s = silence(48000 * 8);
    addSine(s, 220.0, 0.4f, 0, 4800);
    s.l[2000] = std::nanf("");
    process(e, s);
    Stereo tail = slice(s, 48000 * 6, 48000 * 8);
    CHECK(allFinite(tail));
}

TEST_CASE("Eddy: full feedback stays bounded for a minute") {
    enableFlushToZero();
    Eddy e;
    e.setParam(Eddy::kFeedback, 1.f);
    e.setParam(Eddy::kMix, 1.f);
    e.setParam(Eddy::kTone, 1.f);
    e.setParam(Eddy::kInterval, pos(7, Eddy::kIntervals));
    e.setParam(Eddy::kScatter, 0.5f);
    Stereo io = silence(48000 * 60);
    addNoise(io, 0, 48000 * 5, 0.8f, 3, true);
    process(e, io);
    const double early = rms(io.l, 48000 * 5, 48000 * 10), late = rms(io.l, 48000 * 50, 48000 * 60);
    std::printf("Eddy full feedback: peak %.3f, %.4f at 5 s, %.4f at 50 s\n", (double)peak(io), early, late);
    CHECK(allFinite(io));
    CHECK(peak(io) < 2.f);
    CHECK(late < 1.5 * early);
}

TEST_CASE("Eddy: golden render") {
    // Six settings over a short phrase. Statistics everywhere; the hash only on the Linux x86-64
    // build.
    enableFlushToZero();
    Stereo all;
    for (int v = 0; v < 6; ++v) {
        Eddy e;
        for (int i = 0; i < 16; ++i) {
            const ParamInfo* p = paramAt(Eddy::moduleInfo(), i);
            if (p->curve == ParamCurve::Stepped) e.setParam(i, i == Eddy::kFreeze ? 0.f : pos((i + v) % p->steps, p->steps));
            else e.setParam(i, 0.15f + 0.13f * (float)((v + i) % 6));
        }
        Stereo io = silence(48000);
        addSine(io, 261.6, 0.15f, 0, 9600);
        addSine(io, 392.0, 0.15f, 0, 9600);
        for (int k = 0; k < 4; ++k) addSine(io, 440.0 * std::pow(2.0, k / 6.0), 0.2f, 9600 + 2400 * (size_t)k, 9600 + 2400 * (size_t)k + 2000);
        playThrough(e, io, 110.0, 4.0 * v);
        all.append(io);
    }
    const uint64_t h = fnv(all.l) ^ (fnv(all.r) * 31u);
    std::printf("[golden] eddy: %zu frames, peak %.4f, rms %.4f, hash %016" PRIx64 "\n", all.frames(), (double)peak(all),
                rms(all.l, 0, all.frames()), h);
    CHECK(allFinite(all));
    CHECK(peak(all) > 0.1f);
    CHECK(peak(all) < 2.f);
#if defined(__x86_64__) && defined(__linux__)
    CHECK(h == 0x5d8242b5cd0325a2ull);
#endif
}

TEST_CASE("Eddy: the same output however the stream is cut") {
    enableFlushToZero();
    Stereo outs[3];
    for (int pass = 0; pass < 3; ++pass) {
        Eddy e;
        Rng events(23), cuts(700u + (uint32_t)pass);
        const int total = 48000 * 3;
        outs[pass] = silence(total);
        addSine(outs[pass], 196.0, 0.3f, 0, 60000);
        addNoise(outs[pass], 70000, 20000, 0.3f, 6, true);
        int at = 0, next = 0;
        while (at < total) {
            if (at == next) {
                e.setParam(events.below(16), events.unit());
                next = at + 300 + events.below(4000);
            }
            int n = pass == 0 ? kBlock : 1 + cuts.below(kBlock);
            if (n > next - at) n = next - at;
            if (n > total - at) n = total - at;
            e.process(&outs[pass].l[(size_t)at], &outs[pass].r[(size_t)at], n, HostClock());
            at += n;
        }
    }
    CHECK(allFinite(outs[0]));
    CHECK(outs[0].sameAs(outs[1]));
    CHECK(outs[0].sameAs(outs[2]));
}

TEST_CASE("Eddy: publishes what its scene needs") {
    enableFlushToZero();
    Eddy e;
    e.setParam(Eddy::kReverse, 1.f);
    e.setParam(Eddy::kInterval, pos(4, Eddy::kIntervals));
    e.setParam(Eddy::kShare, 1.f);
    Stereo io = silence(48000 * 2);
    addSine(io, 220.0, 0.4f);
    process(e, io);
    LiveState live;
    e.publish(live);
    CHECK(live.v[Eddy::kLiveTime] == doctest::Approx(0.62f).epsilon(0.01));
    CHECK(live.v[Eddy::kLiveCount] > 0.f);
    CHECK(live.v[Eddy::kLiveFrozen] == 0.f);
    CHECK(live.v[Eddy::kLiveWet] > 0.3f);
    CHECK(live.v[Eddy::kLiveGrains] < 0.f);                    // backwards
    CHECK(live.v[Eddy::kLiveGrains + 1] >= 1.f / 3.f);         // moved up
    CHECK(live.v[Eddy::kLiveGrains + 1] < 2.f / 3.f);
    CHECK(live.level > 0.2f);
    for (float v : live.v) CHECK((v >= -1.f && v <= 1.f));
    e.setParam(Eddy::kFreeze, 1.f);
    Stereo more = silence(4800);
    process(e, more);
    e.publish(live);
    CHECK(live.v[Eddy::kLiveFrozen] == 1.f);
}
