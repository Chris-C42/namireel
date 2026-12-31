// SPDX-License-Identifier: GPL-3.0-or-later
// What every effect in engines/fx promises: mix at zero passes the input bit for bit, the
// defaults change the sound, the output stays finite and bounded at the worst settings with
// full-scale input, parameter steps do not click, tails die to exact silence, and the output
// does not depend on how the stream is cut (also with a running tape clock).
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "fx_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

const char* const kIds[] = {"nami.grotto", "nami.sluice", "nami.swell", "nami.barnacle", "nami.breaker", "nami.spindrift",
                            "nami.eddy"};

Stereo noise(int frames, float amp, uint32_t seed) {
    Stereo s = silence(frames);
    addNoise(s, 0, (size_t)frames, amp, seed, true);
    return s;
}

}  // namespace

TEST_CASE("fx: every effect is registered, with mix on the orange of some row") {
    for (const char* id : kIds) {
        CAPTURE(id);
        auto fx = makeFx(id);
        REQUIRE(fx);
        CHECK(fx->info().kind == ModuleKind::Effect);
        const int mix = paramIndexOf(fx->info(), "mix");
        REQUIRE(mix >= 0);
        CHECK(mix % 4 == 3);  // orange
        CHECK(std::string(fx->info().id) == id);
    }
}

TEST_CASE("fx: mix at zero passes the input bit for bit, whatever else is set") {
    enableFlushToZero();
    for (const char* id : kIds) {
        CAPTURE(id);
        for (uint32_t seed = 1; seed <= 4; ++seed) {
            auto fx = makeFx(id);
            const int mix = paramIndexOf(fx->info(), "mix");
            Rng rng(seed * 31u);
            if (seed > 1)
                for (int i = 0; i < 8; ++i) fx->setParam(i, rng.unit());
            fx->setParam(mix, 0.f);
            Stereo in = noise(48000, 0.8f, seed);
            in.l[100] = -0.f;  // signed zeros and denormals come through untouched too
            in.l[101] = 1e-40f;
            Stereo io = in;
            process(*fx, io);
            CHECK(io.sameAs(in));
        }
        // From a running effect: once the mix has glided to zero, the input again.
        auto fx = makeFx(id);
        const int mix = paramIndexOf(fx->info(), "mix");
        fx->setParam(mix, 1.f);
        Stereo warm = noise(24000, 0.5f, 9);
        process(*fx, warm);
        fx->setParam(mix, 0.f);
        Stereo settle = noise(24000, 0.5f, 10);
        process(*fx, settle);
        const Stereo in = noise(24000, 0.5f, 11);
        Stereo io = in;
        process(*fx, io);
        CHECK(io.sameAs(in));
    }
}

TEST_CASE("fx: the defaults change the signal audibly") {
    for (const char* id : kIds) {
        CAPTURE(id);
        auto fx = makeFx(id);
        Stereo in = silence(96000);
        addSine(in, 220.0, 0.3f);
        addSnare(in, 24000, 0.6f);
        addNoise(in, 48000, 24000, 0.2f, 3, true);
        Stereo io = in;
        process(*fx, io);
        double diff = 0.0, base = 0.0;
        for (size_t i = 0; i < in.frames(); ++i) {
            diff += (double)(io.l[i] - in.l[i]) * (io.l[i] - in.l[i]) + (double)(io.r[i] - in.r[i]) * (io.r[i] - in.r[i]);
            base += (double)in.l[i] * in.l[i] + (double)in.r[i] * in.r[i];
        }
        const double db = 10.0 * std::log10(diff / base);
        std::printf("%s at defaults: difference from the input %.1f dB below it\n", id, -db);
        CHECK(db > -20.0);  // the change is at least a tenth of the signal
        CHECK(allFinite(io));
    }
}

TEST_CASE("fx: finite and bounded at the worst settings with full-scale input") {
    enableFlushToZero();
    struct Case {
        const char* id;
        std::vector<std::pair<int, float>> set;
        const char* what;
    };
    const Case cases[] = {
        {"nami.grotto", {{1, 1.f}, {0, 0.f}, {4, 0.f}, {6, 1.f}, {3, 1.f}}, "smallest room, longest decay, full motion"},
        {"nami.grotto", {{1, 1.f}, {0, 1.f}, {4, 2.f / 3.f}, {2, 1.f}, {3, 1.f}}, "biggest hall, longest decay, bright"},
        {"nami.grotto", {{1, 1.f}, {4, 1.f}, {6, 1.f}, {3, 1.f}}, "spring, longest decay"},
        {"nami.sluice", {{1, 1.f}, {3, 1.f}, {0, 0.5f}, {7, 1.f}}, "full resonance, wrecked"},
        {"nami.sluice", {{1, 1.f}, {4, 1.f / 3.f}, {2, 1.f}, {3, 1.f}}, "band-pass, full resonance, full follow"},
        {"nami.sluice", {{1, 1.f}, {6, 1.f}, {3, 0.f}, {0, 1.f}}, "full resonance, fastest wobble, at the top"},
        {"nami.swell", {{2, 1.f}, {4, 1.f}, {7, 0.f}, {1, 1.f}, {3, 1.f}}, "flanger, full colour, shortest"},
        {"nami.swell", {{2, 1.f}, {4, 2.f / 3.f}, {7, 1.f}, {1, 1.f}, {0, 1.f}}, "phaser, 12 stages, full colour, fastest"},
        {"nami.swell", {{2, 1.f}, {4, 0.f}, {0, 1.f}, {1, 1.f}, {3, 1.f}}, "chorus, full colour, fastest"},
        {"nami.barnacle", {{2, 1.f}, {4, 0.f}, {0, 0.f}, {1, 0.f}, {5, 1.f}}, "crush, everything down"},
        {"nami.barnacle", {{2, 1.f}, {4, 0.5f}, {1, 0.f}, {5, 1.f}}, "vinyl, full wear, 2 bits"},
        {"nami.barnacle", {{2, 1.f}, {4, 1.f}, {7, 1.f}, {6, 0.f}}, "radio, full wear, gate, dark"},
        {"nami.breaker", {{0, 1.f}, {4, 2.f / 3.f}, {7, 1.f}, {1, 1.f}, {2, 0.f}}, "fuzz, full drive and bias, bright, no cabinet"},
        {"nami.breaker", {{0, 1.f}, {4, 1.f}, {7, 1.f}, {1, 1.f}, {5, 1.f}}, "fold, full drive and bias, bright, tight"},
        {"nami.breaker", {{0, 1.f}, {4, 0.f}, {1, 1.f}, {2, 1.f}, {6, 0.f}}, "warm, full drive, bright, small cabinet"},
        {"nami.spindrift", {{0, 1.f}, {2, 1.f}, {4, 1.f}, {5, 1.f}, {6, 1.f}, {3, 1.f}}, "two octaves up, all tail, longest, brightest, full rise"},
        {"nami.spindrift", {{0, 0.f}, {2, 1.f}, {4, 1.f}, {6, 1.f}, {3, 1.f}}, "two octaves down, all tail, longest, full rise"},
        {"nami.spindrift", {{0, 4.f / 11.f}, {1, 1.f}, {2, 0.f}, {7, 1.f}, {3, 1.f}}, "unison, full detune, voices only, wide"},
        {"nami.eddy", {{1, 1.f}, {3, 1.f}, {5, 1.f}, {6, 1.f}, {2, 1.f}}, "full feedback, thickest, longest grains, bright"},
        {"nami.eddy", {{0, 0.f}, {1, 1.f}, {3, 1.f}, {5, 1.f}, {6, 1.f}, {2, 0.f}, {13, 0.f}, {14, 0.f}}, "shortest time, full feedback, chopped"},
        {"nami.eddy", {{1, 1.f}, {3, 1.f}, {5, 1.f}, {6, 1.f}, {8, 1.f}, {9, 1.f}, {10, 0.5f}, {13, 1.f}}, "full feedback, every grain moved, half reversed"},
    };
    for (const Case& c : cases) {
        CAPTURE(c.id);
        CAPTURE(c.what);
        auto fx = makeFx(c.id);
        for (const auto& s : c.set) fx->setParam(s.first, s.second);
        // Full-scale noise, a full-scale square, and a full-scale low sine, back to back.
        Stereo io = noise(48000 * 4, 1.f, 77);
        Stereo sq = silence(48000 * 2), lo = silence(48000 * 2);
        for (size_t i = 0; i < sq.frames(); ++i) sq.l[i] = sq.r[i] = (i / 120) % 2 ? 1.f : -1.f;
        addSine(lo, 55.0, 1.f);
        io.append(sq);
        io.append(lo);
        io.append(silence(48000 * 2));
        process(*fx, io);
        const float p = peak(io);
        std::printf("%s, %s: worst |output| %.3f\n", c.id, c.what, (double)p);
        CHECK(allFinite(io));
        CHECK(p < 4.f);
        LiveState live;
        fx->publish(live);
        bool ok = live.level >= 0.f && live.level <= 1.f;
        for (float v : live.v) ok = ok && std::isfinite(v) && v >= -1.f && v <= 1.f;
        for (float v : live.scope) ok = ok && std::isfinite(v) && v >= -1.f && v <= 1.f;
        CHECK(ok);
    }
}

TEST_CASE("fx: no clicks when a control steps") {
    // A steady sine runs through; one control jumps. The biggest sample-to-sample step in the
    // 100 ms after the jump may not be much bigger than the biggest steady step anywhere along
    // the way (before, after things settle, or with the control held a quarter, half, or
    // three quarters of the way): a click is a step out of proportion with all of them.
    enableFlushToZero();
    auto steadyStep = [](const char* id, int index, float value) {
        auto fx = makeFx(id);
        fx->setParam(index, value);
        Stereo s = silence(48000);
        addSine(s, 220.0, 0.4f);
        process(*fx, s);
        return biggestStep(s.l, 24000, 48000);
    };
    for (const char* id : kIds) {
        auto proto = makeFx(id);
        const ModuleInfo& info = proto->info();
        for (int index = 0; index < 8; ++index) {
            const ParamInfo* p = paramAt(info, index);
            if (!p) continue;
            for (float to : {0.f, 1.f}) {
                const float from = std::fabs(p->def - to) < 0.01f ? 1.f - to : p->def;
                auto fx = makeFx(id);
                fx->setParam(index, from);
                Stereo s = silence(48000 * 3);
                addSine(s, 220.0, 0.4f);
                Stereo a = slice(s, 0, 48000), b = slice(s, 48000, 48000 * 3);
                process(*fx, a);
                fx->setParam(index, to);
                process(*fx, b);
                const float before = biggestStep(a.l, 24000, 48000);
                const float during = std::fmax(biggestStep(b.l, 0, 4800), std::fabs(b.l[0] - a.l.back()));
                float after = biggestStep(b.l, 48000, 96000);
                for (float f : {0.25f, 0.5f, 0.75f}) after = std::fmax(after, steadyStep(id, index, from + f * (to - from)));
                const float allowed = 1.5f * std::fmax(before, after) + 0.01f;
                CAPTURE(id);
                CAPTURE(p->id);
                CAPTURE(from);
                CAPTURE(to);
                CAPTURE(before);
                CAPTURE(during);
                CAPTURE(after);
                CHECK(during <= allowed);
                CHECK(allFinite(b));
            }
        }
    }
}

TEST_CASE("fx: tails die away to exact silence") {
    enableFlushToZero();
    for (const char* id : kIds) {
        CAPTURE(id);
        auto fx = makeFx(id);
        Stereo io = silence(48000 * 14);
        addNoise(io, 0, 24000, 0.7f, 5, true);
        addSnare(io, 30000, 0.8f);
        process(*fx, io);
        CHECK(peak(io, 0, 48000) > 0.05f);
        // Grotto's default decay is 2.5 s (-140 dB in about 6 s); the others ring far less.
        CHECK(peak(io, 48000 * 12, 48000 * 14) == 0.f);
        LiveState live;
        fx->publish(live);
        CHECK(live.level == 0.f);
    }
}

TEST_CASE("fx: the output does not depend on how the stream is cut, also with the tape running") {
    // A tape playing at 97 bpm with every tempo-synced choice on, events at odd frames, cut
    // into calls of 1..64 frames; the clock each call gets says where that call starts.
    for (const char* id : kIds) {
        CAPTURE(id);
        const int total = 48000;
        Stereo outs[3];
        for (int pass = 0; pass < 3; ++pass) {
            auto fx = makeFx(id);
            const int sync = paramIndexOf(fx->info(), "sync");
            if (sync >= 0) fx->setParam(sync, 1.f / 3.f);
            const int wobble = paramIndexOf(fx->info(), "wobble");
            if (wobble >= 0) fx->setParam(wobble, 0.75f);
            Rng events(99), cuts(500u + (uint32_t)pass);
            outs[pass] = silence(total);
            addNoise(outs[pass], 0, total, 0.5f, 4, true);
            int at = 0, next = 0;
            while (at < total) {
                if (at == next) {
                    fx->setParam(events.below(8), events.unit());
                    if (sync >= 0) fx->setParam(sync, 1.f / 3.f);
                    if (wobble >= 0) fx->setParam(wobble, 0.75f);
                    next = at + 300 + events.below(2000);
                }
                int n = pass == 0 ? kBlock : 1 + cuts.below(kBlock);
                if (n > next - at) n = next - at;
                if (n > total - at) n = total - at;
                HostClock clock;
                clock.bpm = 97.0;
                clock.playing = true;
                clock.beat = 3.25 + (double)at * 97.0 / (60.0 * 48000.0);
                fx->process(&outs[pass].l[(size_t)at], &outs[pass].r[(size_t)at], n, clock);
                at += n;
            }
        }
        // The beat is worked out in double precision from each call's start, so a phase can
        // differ in its last bit between cuttings; nothing more.
        float worst = 0.f;
        for (int pass = 1; pass < 3; ++pass)
            for (size_t i = 0; i < (size_t)total; ++i)
                worst = std::fmax(worst, std::fmax(std::fabs(outs[0].l[i] - outs[pass].l[i]), std::fabs(outs[0].r[i] - outs[pass].r[i])));
        std::printf("%s: largest difference between cuttings with the tape running: %.2g\n", id, (double)worst);
        CHECK(worst < 1e-4f);
    }
}
