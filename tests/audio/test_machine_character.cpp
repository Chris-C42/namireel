// SPDX-License-Identifier: GPL-3.0-or-later
// The machine's character amount (wave 6; audio/machine.h, withCharacter): at 0 a machine is
// the clean machine, at 100 % it is as designed (the render hashes in test_machine_golden.cpp),
// at 200 % it is clearly stronger at much the same level and stays stable. A change of amount
// on a playing tape glides, the transport keeps its place, and prints and bounces bake it in.
// Prints the measurements: each machine's level and difference from clean at 0, 100, 200 %.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "audio/tape_render.h"
#include "fakes.h"
#include "machine_measure.h"

using namespace nr;
using namespace nrtest;

namespace {

// What a printed take goes through: the record stage, the track's loss, the live stage on the
// master, and the hiss. And what a clip played live goes through: the last two.
Stereo printPath(const MachineSpec& m, const Stereo& in) {
    Stereo s = recorded(m, in);
    TapePlaybackStage play;
    play.configure(m);
    TapeHiss hiss;
    hiss.configure(m);
    TapeColour colour;
    colour.configure(m, false);
    for (size_t at = 0; at < s.frames(); at += size_t(kBlock)) {
        const int n = int(std::min<size_t>(size_t(kBlock), s.frames() - at));
        play.process(s.l.data() + at, s.r.data() + at, n);
        colour.process(s.l.data() + at, s.r.data() + at, n, 1.f, 1.f, 1.f);
        hiss.process(s.l.data() + at, s.r.data() + at, n, 1.f, 1.f);
    }
    return s;
}

Stereo livePath(const MachineSpec& m, const Stereo& in) {
    Stereo s = in;
    TapeHiss hiss;
    hiss.configure(m);
    TapeColour colour;
    colour.configure(m, false);
    for (size_t at = 0; at < s.frames(); at += size_t(kBlock)) {
        const int n = int(std::min<size_t>(size_t(kBlock), s.frames() - at));
        colour.process(s.l.data() + at, s.r.data() + at, n, 1.f, 1.f, 1.f);
        hiss.process(s.l.data() + at, s.r.data() + at, n, 1.f, 1.f);
    }
    return s;
}

// Octave bands from 63 Hz to 16 kHz, each a second-order high-pass and low-pass pair.
const double kBands[9] = {63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};

double bandRms(const Stereo& s, double hz, size_t from) {
    machines::Biquad2 hp, lp;
    hp.highpass(hz / std::sqrt(2.0), 0.7071);
    lp.lowpass(std::min(hz * std::sqrt(2.0), 23000.0), 0.7071);
    double sq = 0.0;
    for (size_t i = 0; i < s.frames(); ++i) {
        const machines::Pair y = lp.run(hp.run(machines::pair(s.l[i], s.r[i])));
        if (i >= from) sq += 0.5 * (double(y[0]) * y[0] + double(y[1]) * y[1]);
    }
    return std::sqrt(sq / double(s.frames() - from));
}

struct Measure {
    double level = 0.0;      // dB against what went in
    double shape = 0.0;      // dB: how far the octave bands moved, the level change aside (RMS over bands)
    double residual = -200;  // dB: what differs from the input sample by sample, against the input
    double peak = 0.0;
    bool finite = true;
};

Measure measure(const Stereo& in, const Stereo& out) {
    const size_t from = 12000;   // a quarter of a second for the gain control and filters to settle
    Measure m;
    m.level = db(rmsOf(out, from) / rmsOf(in, from));
    double sq = 0.0;
    for (double hz : kBands) {
        const double d = db(bandRms(out, hz, from) / bandRms(in, hz, from)) - m.level;
        sq += d * d;
    }
    m.shape = std::sqrt(sq / 9.0);
    double diff = 0.0;
    for (size_t i = from; i < in.frames(); ++i) {
        const double a = double(out.l[i]) - in.l[i], b = double(out.r[i]) - in.r[i];
        diff += 0.5 * (a * a + b * b);
        m.peak = std::max(m.peak, double(std::max(std::fabs(out.l[i]), std::fabs(out.r[i]))));
        m.finite = m.finite && std::isfinite(out.l[i]) && std::isfinite(out.r[i]);
    }
    const double r = std::sqrt(diff / double(in.frames() - from));
    m.residual = r > 0.0 ? db(r / rmsOf(in, from)) : -200.0;
    return m;
}

bool same(const Stereo& a, const Stereo& b) {
    return a.frames() == b.frames() && std::memcmp(a.l.data(), b.l.data(), a.l.size() * sizeof(float)) == 0 &&
           std::memcmp(a.r.data(), b.r.data(), a.r.size() * sizeof(float)) == 0;
}

// A tape with a steady tone on a region, and a snapshot of it on a machine at an amount.
struct ToneTape {
    TakeStore takes;
    Project p = emptyProject();
    ToneTape() {
        const TakeId tone = sineTake(takes, 220.0, 48000 * 30, 0.3f);
        addRegion(p, 0, tone, 0, 48000 * 30);
    }
    Project at(const char* machine, float amount) const {
        Project q = p;
        auto arr = std::make_shared<Arrangement>(*p.arrangement);
        arr->machine = machine;
        arr->character = amount;
        q.arrangement = arr;
        return q;
    }
};

float largestStep(const std::vector<float>& inter, size_t from, size_t to) {
    float worst = 0.f;
    for (size_t i = from + 1; i < to; ++i)
        for (size_t ch = 0; ch < 2; ++ch) worst = std::max(worst, std::fabs(inter[i * 2 + ch] - inter[(i - 1) * 2 + ch]));
    return worst;
}

}  // namespace

TEST_CASE("character: withCharacter leaves a machine as it is at 100 %, and takes everything away at 0") {
    for (int k = 0; k < machineCount(); ++k) {
        const MachineSpec& m = machineAt(k);
        CAPTURE(m.id);
        const MachineSpec one = withCharacter(m, 1.f);
        CHECK(std::memcmp(&one, &m, sizeof m) == 0);
        const MachineSpec none = withCharacter(m, 0.f);
        CHECK(none.recDrive == 0.f);
        CHECK(none.recLowCutHz == 0.f);
        CHECK(none.recHighCutHz == 0.f);
        CHECK(none.recComp == 0.f);
        CHECK(none.recBits == 0);
        CHECK(none.recSampleRate == 0.f);
        CHECK(none.wowDepth == 0.f);
        CHECK(none.flutterDepth == 0.f);
        CHECK(none.drift == 0.f);
        CHECK(none.dropouts == 0.f);
        CHECK(none.playHighCutHz == 0.f);
        CHECK(none.hissLevel == 0.f);
        // Out of range is held to the ends; not a number is 100 %.
        CHECK(withCharacter(m, 5.f).character == 2.f);
        CHECK(withCharacter(m, -1.f).character == 0.f);
        CHECK(std::memcmp(&m, &machineAt(k), sizeof m) == 0);
        const MachineSpec nan = withCharacter(m, std::nanf(""));
        CHECK(std::memcmp(&nan, &m, sizeof m) == 0);
    }
    // A band limit opens towards the top of the band below 100 % and closes an octave for each
    // 100 % above it.
    CHECK(bandAtCharacter(8000.0, 2.f, 22000.0) == doctest::Approx(4000.0));
    CHECK(bandAtCharacter(330.0, 2.f, 20.0) == doctest::Approx(660.0));
    CHECK(bandAtCharacter(8000.0, 0.5f, 22000.0) == doctest::Approx(std::sqrt(8000.0 * 22000.0)));
    CHECK(bandAtCharacter(8000.0, 0.f, 22000.0) == 0.0);
}

TEST_CASE("character: each machine at 0, 100 and 200 %: clean at 0, stronger at 200 % at much the same level") {
    const Stereo in = ordinary(96000);
    std::printf("\n-- the character amount: ordinary material (pink noise, -18 dBFS) through each machine --\n");
    std::printf("   level: dB against the input; shape: how far the octave bands moved, level aside (dB RMS);\n");
    std::printf("   diff: what differs sample by sample, dB under the input. A print: record stage, track loss,\n");
    std::printf("   live stage, hiss. A clip played live: the live stage and the hiss.\n");
    std::printf("%-8s %5s | %-26s | %-26s | %s\n", "machine", "amt", "print: level shape  diff", "live: level shape  diff",
                "peak");
    for (int k = 0; k < machineCount(); ++k) {
        const MachineSpec& base = machineAt(k);
        CAPTURE(base.id);
        Measure print[3], live[3];
        const float amounts[3] = {0.f, 1.f, 2.f};
        for (int a = 0; a < 3; ++a) {
            CAPTURE(amounts[a]);
            const MachineSpec m = withCharacter(base, amounts[a]);
            const Stereo p = printPath(m, in), l = livePath(m, in);
            print[a] = measure(in, p);
            live[a] = measure(in, l);
            CHECK(print[a].finite);
            CHECK(live[a].finite);
            if (a == 0) {
                // At 0 the machine is the clean machine: nothing at all is done to the sound.
                CHECK(same(p, in));
                CHECK(same(l, in));
            }
            std::printf("%-8s %4.0f%% | %+6.2f %5.2f %7.1f        | %+6.2f %5.2f %7.1f        | %.2f\n", base.name,
                        double(amounts[a]) * 100.0, print[a].level, print[a].shape, print[a].residual, live[a].level,
                        live[a].shape, live[a].residual, std::max(print[a].peak, live[a].peak));
        }
        if (base.kind == MachineKind::Plain && std::strcmp(base.id, "nami.clean") == 0) continue;
        // 200 %: within about 2 dB of the level at 100 %, clearly further from clean, and no
        // louder than the limiter after it can handle.
        CHECK(std::fabs(print[2].level - print[1].level) <= 2.0);
        CHECK(std::fabs(live[2].level - live[1].level) <= 2.0);
        // Further from clean: the bands moved further, or more differs sample by sample.
        CHECK((print[2].shape > print[1].shape + 0.3 || print[2].residual > print[1].residual + 1.0));
        CHECK(print[2].peak < 2.0);
        CHECK(live[2].peak < 2.0);
        if (live[1].residual > -150.0)
            CHECK((live[2].shape > live[1].shape + 0.3 || live[2].residual > live[1].residual + 1.0));
    }
}

TEST_CASE("character: the amount in between moves smoothly from clean to twice the machine") {
    const Stereo in = ordinary(48000);
    for (int k = 1; k < machineCount(); ++k) {
        const MachineSpec& base = machineAt(k);
        CAPTURE(base.id);
        double last = -200.0;
        for (float a = 0.25f; a <= 2.001f; a += 0.25f) {
            CAPTURE(a);
            const Measure m = measure(in, printPath(withCharacter(base, a), in));
            CHECK(m.finite);
            CHECK(m.residual >= last - 0.5);   // never less of the machine for more of the amount
            last = m.residual;
        }
    }
}

TEST_CASE("character: a change of amount on a playing tape glides, steps no more than the sound does") {
    const ToneTape tape;
    const float pairs[4][2] = {{1.f, 2.f}, {2.f, 0.f}, {0.f, 1.f}, {1.f, 0.4f}};
    for (int k = 1; k < machineCount(); ++k) {
        const MachineSpec& m = machineAt(k);
        CAPTURE(m.id);
        for (const auto& pr : pairs) {
            CAPTURE(pr[0]);
            CAPTURE(pr[1]);
            AudioEngine e(fakeRegistry());
            e.setSnapshot(makeSnapshot(tape.at(m.id, pr[0]), tape.takes));
            e.play();
            std::vector<float> out = runEngine(e, 24000);
            e.setSnapshot(makeSnapshot(tape.at(m.id, pr[1]), tape.takes));
            const std::vector<float> after = runEngine(e, 48000);
            out.insert(out.end(), after.begin(), after.end());
            for (float v : out) REQUIRE(std::isfinite(v));
            const float stepA = largestStep(out, 9600, 24000);
            const float stepB = largestStep(out, 36000, 72000);
            const float stepChange = largestStep(out, 24000 - 64, 24000 + 2048 + 64);
            CHECK(stepChange <= 1.25f * std::max(stepA, stepB) + 0.002f);
        }
    }
}

TEST_CASE("character: the transport keeps its place through a change of amount, and only its depth changes") {
    const MachineSpec& worn = *findMachine("nami.worn");   // wobble without dropouts
    TapeWobble a, b;
    a.configure(worn);
    b.configure(worn);
    a.reset(5);
    b.reset(5);
    for (int i = 0; i < 300; ++i) REQUIRE(a.next() == b.next());
    b.configure(withCharacter(worn, 1.5f), true);
    b.reset(5);   // as the renderer does after it configures: the place is kept all the same
    for (int i = 0; i < TapeWobble::kGlideBlocks; ++i) {
        a.next();
        b.next();
    }
    double worst = 0.0;
    for (int i = 0; i < 2000; ++i) {
        const float da = a.next(), dbv = b.next();
        worst = std::max(worst, std::fabs(double(dbv) - 1.5 * double(da)));
    }
    CHECK(worst < 1e-6);
    // A later reset (a locate) starts over as ever.
    b.reset(5);
    a.configure(withCharacter(worn, 1.5f));
    a.reset(5);
    for (int i = 0; i < 100; ++i) CHECK(a.next() == b.next());
}

TEST_CASE("character: prints and bounces bake the amount in; at 0 they are the clean machine's") {
    TakeStore takes;
    Project p = emptyProject();
    giveSine(p, 0);
    Clip& c = addClip(p, 0, 0, 7680);
    c.notes.push_back(note(960, 1900, 69, 100));
    c.notes.push_back(note(3840, 1900, 64, 100));
    const TakeId tone = sineTake(takes, 330.0, 96000, 0.2f);
    addRegion(p, 1, tone, 0, 96000);
    auto on = [&](const char* id, float amount) {
        Project q = p;
        auto arr = std::make_shared<Arrangement>(*p.arrangement);
        arr->machine = id;
        arr->character = amount;
        q.arrangement = arr;
        return q;
    };
    TakeStore out;
    const TakeId cleanPrint = printRange(on("nami.clean", 1.f), takes, fakeRegistry(), 0, 480, 7680, out);
    const TakeId cleanBounce = bounceRange(on("nami.clean", 1.f), takes, fakeRegistry(), 7, 2000, 70000, out);
    REQUIRE(cleanPrint != 0);
    REQUIRE(cleanBounce != 0);
    for (int k = 1; k < machineCount(); ++k) {
        const MachineSpec& m = machineAt(k);
        CAPTURE(m.id);
        const TakeId p0 = printRange(on(m.id, 0.f), takes, fakeRegistry(), 0, 480, 7680, out);
        const TakeId b0 = bounceRange(on(m.id, 0.f), takes, fakeRegistry(), 7, 2000, 70000, out);
        const TakeId p1 = printRange(on(m.id, 1.f), takes, fakeRegistry(), 0, 480, 7680, out);
        const TakeId p2 = printRange(on(m.id, 2.f), takes, fakeRegistry(), 0, 480, 7680, out);
        const TakeId b2 = bounceRange(on(m.id, 2.f), takes, fakeRegistry(), 7, 2000, 70000, out);
        REQUIRE(p0 != 0);
        REQUIRE(b0 != 0);
        REQUIRE(p1 != 0);
        REQUIRE(p2 != 0);
        REQUIRE(b2 != 0);
        CHECK(out.get(p0)->pcm == out.get(cleanPrint)->pcm);
        CHECK(out.get(b0)->pcm == out.get(cleanBounce)->pcm);
        CHECK(out.get(p2)->pcm != out.get(p1)->pcm);
        CHECK(out.get(b2)->pcm != out.get(cleanBounce)->pcm);
    }
}

TEST_CASE("character: the output is the same whatever the callback size, through a change of amount") {
    const std::vector<std::vector<int>> shapes = {{64}, {100}, {1, 37, 64, 255, 480, 1024, 3}};
    const ToneTape tape;
    for (int k = 1; k < machineCount(); ++k) {
        const MachineSpec& m = machineAt(k);
        CAPTURE(m.id);
        std::vector<float> base;
        for (size_t s = 0; s < shapes.size(); ++s) {
            AudioEngine e(fakeRegistry());
            e.setSnapshot(makeSnapshot(tape.at(m.id, 1.f), tape.takes));
            e.play();
            std::vector<float> outv;
            size_t turn = 0;
            auto render = [&](int64_t frames) {
                const size_t at = outv.size();
                outv.resize(at + size_t(frames) * 2);
                int64_t done = 0;
                while (done < frames) {
                    const int n = int(std::min<int64_t>(shapes[s][turn++ % shapes[s].size()], frames - done));
                    AudioThreadScope audio;
                    e.render(outv.data() + at + size_t(done) * 2, n, nullptr);
                    done += n;
                }
            };
            render(12800);
            e.setSnapshot(makeSnapshot(tape.at(m.id, 1.7f), tape.takes));
            render(12800);
            e.setSnapshot(makeSnapshot(tape.at(m.id, 0.3f), tape.takes));
            render(12800);
            if (s == 0) {
                base = outv;
            } else {
                REQUIRE(outv.size() == base.size());
                CHECK(std::memcmp(outv.data(), base.data(), base.size() * sizeof(float)) == 0);
            }
        }
    }
}
