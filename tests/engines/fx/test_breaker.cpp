// SPDX-License-Identifier: GPL-3.0-or-later
// nami.breaker: the level holds as drive rises, harmonics come up, the oversampling keeps
// aliasing down, tight keeps the lows clean, bias makes even harmonics, the tone and the
// cabinet, a hit after silence is not ducked, silence stays silence at every extreme, a golden
// render, the same output however the stream is cut, and what it publishes.
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engines/fx/breaker.h"
#include "fx_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

// Wet only, the cabinet out, tone flat, tight at the bottom, no bias: the shaper alone.
void bare(Breaker& b, int kind, float drive) {
    b.setParam(Breaker::kDrive, drive);
    b.setParam(Breaker::kTone, 0.5f);
    b.setParam(Breaker::kCabinet, 0.f);
    b.setParam(Breaker::kMix, 1.f);
    b.setParam(Breaker::kKind, (float)kind / 3.f);
    b.setParam(Breaker::kTight, 0.f);
    b.setParam(Breaker::kSize, 0.6f);
    b.setParam(Breaker::kBias, 0.f);
}

const char* const kKindNames[4] = {"warm", "crunch", "fuzz", "fold"};

double db(double v) { return v > 1e-12 ? 20.0 * std::log10(v) : -240.0; }

uint64_t fnv(const std::vector<float>& v) {
    uint64_t h = 1469598103934665603ull;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(v.data());
    for (size_t i = 0; i < v.size() * sizeof(float); ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

// Aliasing of a tone at f0: the energy away from its harmonics (and from DC) over the energy
// on them, in dB, from an averaged spectrum of the output's steady part.
double aliasingDb(const std::vector<float>& x, size_t from, size_t to, double f0) {
    const size_t n = 16384;
    const std::vector<double> p = averagedSpectrum(x, from, to, n);
    const double bin = kFs / (double)n;
    double on = 0.0, off = 0.0;
    for (size_t k = 4; k < p.size(); ++k) {
        const double hz = (double)k * bin;
        const double h = std::round(hz / f0);
        if (h >= 1.0 && std::fabs(hz - h * f0) <= 4.0 * bin) on += p[k];
        else if (hz > 30.0) off += p[k];
    }
    return 10.0 * std::log10(off / on + 1e-30);
}

// The share of a signal's energy above `hz`, from an averaged spectrum.
double shareAbove(const std::vector<float>& x, size_t from, size_t to, double hz) {
    const size_t n = 4096;
    const std::vector<double> p = averagedSpectrum(x, from, to, n);
    double hi = 0.0, all = 0.0;
    for (size_t k = 1; k < p.size(); ++k) {
        all += p[k];
        if ((double)k * kFs / (double)n >= hz) hi += p[k];
    }
    return hi / (all + 1e-30);
}

}  // namespace

TEST_CASE("Breaker: module info") {
    const ModuleInfo& info = Breaker::moduleInfo();
    CHECK(std::string(info.id) == "nami.breaker");
    CHECK(std::string(info.name) == "Breaker");
    CHECK(info.kind == ModuleKind::Effect);
    const char* ids[8] = {"drive", "tone", "cabinet", "mix", "kind", "tight", "size", "bias"};
    for (int i = 0; i < 8; ++i) {
        REQUIRE(paramAt(info, i));
        CHECK(std::string(paramAt(info, i)->id) == ids[i]);
    }
    for (int i = 8; i < kParamsPerModule; ++i) CHECK(paramAt(info, i) == nullptr);
    CHECK(paramAt(info, Breaker::kKind)->steps == 4);
    CHECK(std::string(paramAt(info, Breaker::kKind)->labels[3]) == "fold");
    CHECK(paramAt(info, Breaker::kTone)->bipolar);
    CHECK(shownValue(*paramAt(info, Breaker::kTight), 0.f) == doctest::Approx(20.0));
    CHECK(shownValue(*paramAt(info, Breaker::kTight), 1.f) == doctest::Approx(1000.0));
    // The ranges of gain: each kind starts near clean and ends far past the knee.
    CHECK(Breaker::gainFor(Breaker::kWarm, 0.f) < 1.f);
    CHECK(Breaker::gainFor(Breaker::kFuzz, 1.f) > 250.f);
    // The curves the scene draws: odd without bias, never past +-1 plus the bias's offset.
    for (int k = 0; k < 4; ++k)
        for (float x : {0.01f, 0.1f, 0.5f, 1.f}) {
            CHECK(Breaker::curve(k, 0.6f, 0.f, -x) == doctest::Approx(-Breaker::curve(k, 0.6f, 0.f, x)));
            CHECK(std::fabs(Breaker::curve(k, 1.f, 1.f, x)) <= 2.f);
        }
}

TEST_CASE("Breaker: turning drive up changes the tone, not the level") {
    enableFlushToZero();
    // A sine and noise, each at a usual track level, through each kind from the bottom of the
    // drive to the top: the output stays within a few dB of the input while the harmonics rise.
    for (int kind = 0; kind < 4; ++kind) {
        double lastHarm = -1.0;
        double lo = 1e9, hi = -1e9;
        std::printf("Breaker %-6s", kKindNames[kind]);
        for (float drive : {0.f, 0.25f, 0.5f, 0.75f, 1.f}) {
            Breaker b;
            bare(b, kind, drive);
            Stereo s = silence(48000);
            addSine(s, 220.0, 0.3f);
            const double inS = rms(s.l, 24000, 48000);
            process(b, s);
            const double outS = rms(s.l, 24000, 48000);
            const double harm = harmonicRatio(s.l, 24000, 48000, 220.0);
            Breaker c;
            bare(c, kind, drive);
            Stereo nz = silence(48000);
            addNoise(nz, 0, 48000, 0.17f, 3, true);
            const double inN = rms(nz.l, 24000, 48000);
            process(c, nz);
            const double outN = rms(nz.l, 24000, 48000);
            const double dS = db(outS / inS), dN = db(outN / inN);
            std::printf("  d %.2f: sine %+5.1f dB (harmonics %.2f), noise %+5.1f dB;", (double)drive, dS, harm, dN);
            lo = std::fmin(lo, std::fmin(dS, dN));
            hi = std::fmax(hi, std::fmax(dS, dN));
            CAPTURE(kind);
            CAPTURE(drive);
            CHECK(std::fabs(dS) < 3.5);
            CHECK(std::fabs(dN) < 3.5);
            if (kind != Breaker::kFold) CHECK(harm >= lastHarm - 0.02);   // a fold's harmonics come and go
            lastHarm = harm;
        }
        std::printf("\n   level spread over the whole range %.1f dB\n", hi - lo);
        CHECK(hi - lo < (kind == Breaker::kFold ? 6.0 : 5.0));
        CHECK(lastHarm > 0.15);   // at the top the sound is plainly driven
    }
}

TEST_CASE("Breaker: oversampling keeps aliasing down") {
    enableFlushToZero();
    // A high note (2489 Hz, whose harmonics fold past 24 kHz onto frequencies of their own) at
    // 0.5, each kind at three quarters: the energy off the harmonics against the energy on
    // them, with the shaper at 96 kHz and, for comparison, at 48 kHz.
    // The same for a note an octave and a half lower (880 Hz), where most leads sit.
    for (double f0 : {2489.0, 880.0}) {
        for (int kind = 0; kind < 4; ++kind) {
            double res[2];
            for (int os = 0; os < 2; ++os) {
                Breaker b;
                b.setOversampling(os == 1);
                b.reset();
                bare(b, kind, 0.75f);
                Stereo s = silence(48000 * 2);
                addSine(s, f0, 0.5f);
                process(b, s);
                res[os] = aliasingDb(s.l, 24000, 96000, f0);
            }
            std::printf("Breaker %-6s at 3/4 drive, %.0f Hz: aliasing %.1f dB below the harmonics at 96 kHz, %.1f dB at 48 kHz\n",
                        kKindNames[kind], f0, -res[1], -res[0]);
            CAPTURE(kind);
            CAPTURE(f0);
            // Where the 48 kHz shaper aliases at all (more than the floor of the measurement,
            // about 45 dB down), the oversampled one is at least four times cleaner.
            if (res[0] > -40.0) CHECK(res[1] < res[0] - 6.0);
            CHECK(res[1] < (f0 > 2000.0 ? -20.0 : -30.0));
        }
    }
}

TEST_CASE("Breaker: tight keeps the lows clean") {
    enableFlushToZero();
    // A 55 Hz bass under a 880 Hz line, fuzzed. With tight at the bottom the bass is driven
    // with the rest and its intermodulation smears the line; with tight at 250 Hz the bass
    // comes through at its own level and the sidebands at 880 +- 55 Hz drop.
    double bass[2], side[2];
    int k = 0;
    for (float tight : {0.f, 0.6f}) {
        Breaker b;
        bare(b, Breaker::kFuzz, 0.6f);
        b.setParam(Breaker::kTight, tight);
        Stereo s = silence(48000);
        addSine(s, 55.0, 0.3f);
        addSine(s, 880.0, 0.15f);
        process(b, s);
        bass[k] = toneAmplitude(s.l, 24000, 48000, 55.0);
        side[k] = toneAmplitude(s.l, 24000, 48000, 825.0) + toneAmplitude(s.l, 24000, 48000, 935.0);
        ++k;
    }
    std::printf("Breaker tight: bass 0.300 in, %.3f out (tight 20 Hz), %.3f out (tight %.0f Hz); sidebands %.4f -> %.4f\n",
                bass[0], bass[1], 20.0 * std::pow(50.0, 0.6), side[0], side[1]);
    CHECK(bass[1] > 0.25);
    CHECK(bass[1] < 0.35);
    CHECK(side[1] < 0.5 * side[0]);
}

TEST_CASE("Breaker: bias brings in even harmonics") {
    enableFlushToZero();
    for (int kind : {Breaker::kWarm, Breaker::kCrunch, Breaker::kFold}) {
        double second[2];
        for (int k = 0; k < 2; ++k) {
            Breaker b;
            bare(b, kind, 0.4f);
            b.setParam(Breaker::kBias, k ? 1.f : 0.f);
            Stereo s = silence(48000);
            addSine(s, 220.0, 0.3f);
            process(b, s);
            second[k] = toneAmplitude(s.l, 24000, 48000, 440.0) / toneAmplitude(s.l, 24000, 48000, 220.0);
        }
        std::printf("Breaker %-6s second harmonic against the first: %.4f without bias, %.4f with it\n", kKindNames[kind],
                    second[0], second[1]);
        CHECK(second[0] < 0.01);
        CHECK(second[1] > 0.05);
    }
}

TEST_CASE("Breaker: tone and cabinet") {
    enableFlushToZero();
    auto run = [](float tone, float cab, float size) {
        Breaker b;
        bare(b, Breaker::kFuzz, 0.8f);
        b.setParam(Breaker::kTone, tone);
        b.setParam(Breaker::kCabinet, cab);
        b.setParam(Breaker::kSize, size);
        Stereo s = silence(48000);
        addSine(s, 196.0, 0.3f);
        process(b, s);
        return s;
    };
    const Stereo dark = run(0.f, 0.f, 0.5f), flat = run(0.5f, 0.f, 0.5f), bright = run(1.f, 0.f, 0.5f);
    const double bd = shareAbove(dark.l, 24000, 48000, 1500.0), bf = shareAbove(flat.l, 24000, 48000, 1500.0),
                 bb = shareAbove(bright.l, 24000, 48000, 1500.0);
    std::printf("Breaker tone: share above 1.5 kHz %.2e dark, %.2e flat, %.2e bright; level %+.1f, %+.1f dB against flat\n", bd,
                bf, bb, db(rms(dark.l, 24000, 48000) / rms(flat.l, 24000, 48000)),
                db(rms(bright.l, 24000, 48000) / rms(flat.l, 24000, 48000)));
    CHECK(bd < 0.5 * bf);
    CHECK(bb > 1.5 * bf);
    // The cabinet takes the fizz off (far less above 6 kHz) at about the same loudness.
    for (float size : {0.f, 1.f}) {
        const Stereo cab = run(0.5f, 1.f, size);
        const double fizzFlat = shareAbove(flat.l, 24000, 48000, 6000.0), fizzCab = shareAbove(cab.l, 24000, 48000, 6000.0);
        const double level = db(rms(cab.l, 24000, 48000) / rms(flat.l, 24000, 48000));
        std::printf("Breaker cabinet, size %.0f: share above 6 kHz %.2e -> %.2e, level %+.1f dB\n", (double)size, fizzFlat, fizzCab,
                    level);
        CHECK(fizzCab < (size < 0.5f ? 0.01 : 0.25) * fizzFlat);   // a big cabinet's cone reaches 6 kHz
        CHECK(std::fabs(level) < 4.0);
    }
}

TEST_CASE("Breaker: a hit after silence is not ducked") {
    enableFlushToZero();
    // A loud burst of a tone after a second of silence, through full fuzz: its first 3 ms come
    // out within a few dB of the 50 ms after them (the makeup is right within a control period).
    for (int kind = 0; kind < 4; ++kind) {
        Breaker b;
        bare(b, kind, 1.f);
        Stereo s = silence(48000 * 2);
        addSine(s, 330.0, 0.5f, 48000, 48000 + 9600);
        process(b, s);
        const double first = rms(s.l, 48000, 48000 + 144), after = rms(s.l, 48000 + 144, 48000 + 2544);
        std::printf("Breaker %-6s full drive, a hit after silence: first 3 ms %+.1f dB against the next 50 ms\n", kKindNames[kind],
                    db(first / after));
        CAPTURE(kind);
        CHECK(db(first / after) > -6.0);
        CHECK(db(first / after) < 6.0);
    }
}

TEST_CASE("Breaker: silence in is silence out, at every extreme") {
    enableFlushToZero();
    int cases = 0;
    for (int kind = 0; kind < 4; ++kind)
        for (float drive : {0.f, 1.f})
            for (float bias : {0.f, 1.f})
                for (float cab : {0.f, 1.f})
                    for (float tight : {0.f, 1.f}) {
                        Breaker b;
                        bare(b, kind, drive);
                        b.setParam(Breaker::kBias, bias);
                        b.setParam(Breaker::kCabinet, cab);
                        b.setParam(Breaker::kTight, tight);
                        b.setParam(Breaker::kTone, 1.f);
                        // Nothing in: nothing out, from the start.
                        Stereo q = silence(9600);
                        process(b, q);
                        // Sound, then silence: the tail dies to exact zero within half a second.
                        Stereo s = silence(48000 * 2);
                        addNoise(s, 0, 24000, 0.8f, 9, true);
                        addSine(s, 41.0, 0.5f, 0, 24000);
                        process(b, s);
                        CAPTURE(kind);
                        CAPTURE(drive);
                        CAPTURE(bias);
                        CAPTURE(cab);
                        CAPTURE(tight);
                        CHECK(peak(q) == 0.f);
                        CHECK(allFinite(s));
                        CHECK(peak(s, 48000, 96000) == 0.f);
                        ++cases;
                    }
    CHECK(cases == 64);
}

TEST_CASE("Breaker: golden render") {
    // Each kind plays a short phrase (a chord of sines, a snare, a bass note under noise) at
    // three settings. The statistics are checked everywhere; the hash only on the Linux x86-64
    // build the tests run on.
    enableFlushToZero();
    Stereo all;
    for (int kind = 0; kind < 4; ++kind) {
        for (int v = 0; v < 3; ++v) {
            Breaker b;
            b.setParam(Breaker::kKind, (float)kind / 3.f);
            b.setParam(Breaker::kDrive, 0.2f + 0.35f * (float)v);
            b.setParam(Breaker::kTone, 0.3f + 0.2f * (float)v);
            b.setParam(Breaker::kCabinet, 0.5f * (float)v);
            b.setParam(Breaker::kTight, 0.15f * (float)(v + kind % 2));
            b.setParam(Breaker::kSize, 0.3f * (float)v);
            b.setParam(Breaker::kBias, 0.1f + 0.3f * (float)((kind + v) % 3));
            b.setParam(Breaker::kMix, v == 1 ? 0.6f : 1.f);
            Stereo s = silence(19200);
            addSine(s, 261.6, 0.15f, 0, 9600);
            addSine(s, 329.6, 0.15f, 0, 9600);
            addSine(s, 392.0, 0.15f, 0, 9600);
            addSnare(s, 9600, 0.6f);
            addSine(s, 55.0, 0.4f, 12000, 19200);
            addNoise(s, 12000, 7200, 0.05f, 4, true);
            process(b, s);
            all.append(s);
        }
    }
    const uint64_t h = fnv(all.l) ^ (fnv(all.r) * 31u);
    const double r = rms(all.l, 0, all.frames());
    std::printf("[golden] breaker: %zu frames, peak %.4f, rms %.4f, hash %016" PRIx64 "\n", all.frames(), (double)peak(all), r, h);
    CHECK(allFinite(all));
    CHECK(peak(all) > 0.2f);
    CHECK(peak(all) < 2.f);   // the output stage's bound
    CHECK(r > 0.05);
#if defined(__x86_64__) && defined(__linux__)
    CHECK(h == 0x6d103722bccddb80ull);
#endif
}

TEST_CASE("Breaker: the same output however the stream is cut") {
    enableFlushToZero();
    // Every kind with the cabinet in and controls moving at odd frames, cut into calls of 1..64
    // frames: bit for bit the same as whole blocks.
    for (int kind = 0; kind < 4; ++kind) {
        Stereo outs[3];
        for (int pass = 0; pass < 3; ++pass) {
            Breaker b;
            b.setParam(Breaker::kKind, (float)kind / 3.f);
            b.setParam(Breaker::kCabinet, 0.7f);
            Rng events(17), cuts(300u + (uint32_t)pass);
            const int total = 48000;
            outs[pass] = silence(total);
            addSine(outs[pass], 110.0, 0.3f);
            addNoise(outs[pass], 6000, 20000, 0.3f, 6, true);
            int at = 0, next = 0;
            while (at < total) {
                if (at == next) {
                    const int i = events.below(8);
                    if (i != Breaker::kKind) b.setParam(i, events.unit());
                    next = at + 200 + events.below(3000);
                }
                int n = pass == 0 ? kBlock : 1 + cuts.below(kBlock);
                if (n > next - at) n = next - at;
                if (n > total - at) n = total - at;
                b.process(&outs[pass].l[(size_t)at], &outs[pass].r[(size_t)at], n, HostClock());
                at += n;
            }
        }
        CAPTURE(kind);
        CHECK(allFinite(outs[0]));
        CHECK(outs[0].sameAs(outs[1]));
        CHECK(outs[0].sameAs(outs[2]));
    }
}

TEST_CASE("Breaker: publishes what its scene needs") {
    enableFlushToZero();
    float push[2], squash[2];
    for (int k = 0; k < 2; ++k) {
        Breaker b;
        bare(b, Breaker::kCrunch, k ? 0.9f : 0.1f);
        b.setParam(Breaker::kCabinet, 0.4f);
        b.setParam(Breaker::kBias, 0.3f);
        Stereo s = silence(24000);
        addSine(s, 220.0, 0.4f);
        process(b, s);
        LiveState live;
        b.publish(live);
        push[k] = live.v[Breaker::kLivePush];
        squash[k] = live.v[Breaker::kLiveSquash];
        CHECK(live.v[Breaker::kLiveDrive] == doctest::Approx(k ? 0.9f : 0.1f));
        CHECK(live.v[Breaker::kLiveCabinet] == doctest::Approx(0.4f));
        CHECK(live.v[Breaker::kLiveBias] == doctest::Approx(0.3f));
        CHECK(live.v[Breaker::kLiveKind] == doctest::Approx(1.f / 3.f));
        CHECK(live.v[Breaker::kLiveLevel] > 0.7f);
        CHECK(live.level > 0.2f);
        CHECK(live.scope[127] == doctest::Approx(0.5f * (s.l[23998] + s.r[23998])));
        for (float v : live.v) CHECK((v >= 0.f && v <= 1.f));
    }
    std::printf("Breaker publish: push %.2f -> %.2f, squash %.2f -> %.2f (drive 0.1 -> 0.9)\n", (double)push[0], (double)push[1],
                (double)squash[0], (double)squash[1]);
    CHECK(push[1] > push[0] + 0.3f);
    CHECK(squash[0] < 0.2f);
    CHECK(squash[1] > 0.7f);
}
