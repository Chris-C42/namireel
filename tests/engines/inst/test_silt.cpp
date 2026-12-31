// SPDX-License-Identifier: GPL-3.0-or-later
// nami.silt, the granular instrument: pitch, the place in the sample and how it moves, what each
// control does, grains that never click, the bound on how many sound, the same cloud for the same
// place on the tape, a golden render, and what it publishes for its scene.
#include <cinttypes>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engines/inst/beacon.h"
#include "engines/inst/halyard.h"
#include "engines/inst/silt.h"
#include "engines/registry.h"
#include "inst_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

const ModuleInfo& info() { return Silt::moduleInfo(); }
const ParamInfo& paramOf(int index) { return *paramAt(info(), index); }

// A sample made for a test, handed to the instrument as a sound that names one is.
struct Made {
    std::shared_ptr<SampleData> s = std::make_shared<SampleData>();
    SiltData data;
    Made(int frames, int channels, const std::function<float(int, int)>& f) {
        s->channels = channels;
        s->frames.resize((size_t)(frames * channels));
        for (int i = 0; i < frames; ++i)
            for (int ch = 0; ch < channels; ++ch) s->frames[(size_t)(i * channels + ch)] = f(i, ch);
        prepareSample(*s);
        data.slot = 0;
        data.keep = s;
        data.sample = s.get();
    }
    void on(Silt& x) const { x.setData(&data); }
};

Made sine(double hz, int frames = 96000, float amp = 0.8f) {
    return Made(frames, 1, [=](int i, int) { return amp * (float)std::sin(2.0 * kTestPi * hz * i / 48000.0); });
}

// Held at full level from the first frame, one grain after another in step, centred.
void plain(Silt& x) {
    x.setParam(kAmpAttack, 0.f);
    x.setParam(kAmpSustain, 1.f);
    x.setParam(kAmpRelease, valueFor(kAmpPage.main[3], 20.0));
    x.setParam(kAmpVelocity, 0.f);
    x.setParam(Silt::kSpread, 0.f);
    x.setParam(Silt::kScatter, 0.f);
    x.setParam(Silt::kWaver, 0.f);
    x.setParam(Silt::kTiming, 0.f);
}

HostClock at(double beat, bool playing = true) {
    HostClock c;
    c.beat = beat;
    c.playing = playing;
    return c;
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

// What is left of a signal above `hz`: where a click shows.
float above(const std::vector<float>& x, double hz, size_t from, size_t to) {
    std::vector<float> y = x;
    for (int pass = 0; pass < 3; ++pass) {
        const std::vector<float> low = lowpass(y, hz);
        for (size_t i = 0; i < y.size(); ++i) y[i] -= low[i];
    }
    return peak(y, from, to);
}

}  // namespace

TEST_CASE("Silt: module info") {
    CHECK(std::string(info().id) == "nami.silt");
    CHECK(info().kind == ModuleKind::Synth);
    CHECK(info().pageCount == 3);
    const char* engine[8] = {"sample", "position", "size", "density", "tune", "scan", "scatter", "spread"};
    const char* grains[8] = {"waver", "reverse", "shape", "tone", "interval", "share", "timing", "clock"};
    for (int i = 0; i < 8; ++i) {
        CHECK(std::string(paramOf(i).id) == engine[i]);
        CHECK(std::string(paramOf(16 + i).id) == grains[i]);
    }
    char buf[32];
    formatParam(paramOf(Silt::kDensity), 1.f, buf, sizeof buf);
    CHECK(std::string(buf) == "8.00");
    formatParam(paramOf(Silt::kScan), 0.5f, buf, sizeof buf);
    CHECK(std::string(buf) == "0 %");
}

TEST_CASE("Silt: plays in tune, whatever the place moves at") {
    enableFlushToZero();
    const Made c4 = sine(noteHz(60));
    for (int note : {48, 60, 67, 79}) {
        for (float scan : {0.5f, 0.55f, 0.2f}) {
            Silt x;
            plain(x);
            c4.on(x);
            x.setParam(Silt::kScan, scan);
            x.setParam(Silt::kTiming, 0.6f);
            x.setParam(Silt::kScatter, valueFor(paramOf(Silt::kScatter), 40.0));
            x.setParam(Silt::kSize, valueFor(paramOf(Silt::kSize), 300.0));
            x.noteOn(note, 1.f);
            const Stereo out = render(x, 96000);
            CAPTURE(note);
            CAPTURE(scan);
            // The energy within a quarter tone of the note against that a semitone and more away.
            double in = 0.0, off = 0.0;
            for (int c = -400; c <= 400; c += 10) {
                const double a = toneAmplitude(out.l, 4800, 96000, noteHz(note) * std::pow(2.0, c / 1200.0));
                (std::abs(c) <= 50 ? in : off) += (std::abs(c) > 50 && std::abs(c) < 100) ? 0.0 : a * a;
            }
            CHECK(in > 20.0 * off);
        }
    }
    // Tune moves it by semitones.
    Silt x;
    plain(x);
    c4.on(x);
    x.setParam(Silt::kTiming, 0.6f);
    x.setParam(Silt::kTune, stepValue(24 + 12, 49));
    x.noteOn(60, 1.f);
    const Stereo out = render(x, 48000);
    CHECK(toneAmplitude(out.l, 4800, 48000, noteHz(72)) > 10.0 * toneAmplitude(out.l, 4800, 48000, noteHz(60)));
}

TEST_CASE("Silt: position is where, and scan moves it") {
    enableFlushToZero();
    // Eight stretches, each a sine of its own.
    const Made steps(96000, 1, [](int i, int) {
        return 0.8f * (float)std::sin(2.0 * kTestPi * 300.0 * (1 + i / 12000) * i / 48000.0);
    });
    auto loudest = [](const Stereo& s, size_t from, size_t to) {
        int best = 0;
        double most = 0.0;
        for (int k = 1; k <= 8; ++k) {
            const double a = toneAmplitude(s.l, from, to, 300.0 * k);
            if (a > most) {
                most = a;
                best = k;
            }
        }
        return best;
    };
    for (int part : {0, 3, 7}) {
        Silt x;
        plain(x);
        steps.on(x);
        x.setParam(Silt::kTiming, 0.6f);   // evenly laid, copies of one moment can cancel out
        x.setParam(Silt::kSize, valueFor(paramOf(Silt::kSize), 60.0));
        x.setParam(Silt::kPosition, ((float)part + 0.4f) / 8.f);
        x.noteOn(60, 1.f);
        const Stereo out = render(x, 48000);
        CAPTURE(part);
        CHECK(loudest(out, 4800, 48000) == part + 1);   // frozen there
        CHECK(loudest(out, 36000, 48000) == part + 1);
    }
    // At its own speed from the start, whatever the key: after a second it is half way through.
    for (int note : {60, 48}) {
        Silt x;
        plain(x);
        steps.on(x);
        x.setParam(Silt::kSize, valueFor(paramOf(Silt::kSize), 60.0));
        x.setParam(Silt::kPosition, 0.f);
        x.setParam(Silt::kScan, 1.f);
        x.noteOn(note, 1.f);
        (void)render(x, 48000);
        LiveState live;
        x.publish(live);
        CHECK(live.v[Silt::kLiveHead] == doctest::Approx(0.5).epsilon(0.01));
        // Backwards from there, it goes back; and it goes round the ends.
        x.setParam(Silt::kScan, 0.f);
        (void)render(x, 24000);
        x.publish(live);
        CHECK(live.v[Silt::kLiveHead] == doctest::Approx(0.25).epsilon(0.05));
        (void)render(x, 48000);
        x.publish(live);
        CHECK(live.v[Silt::kLiveHead] == doctest::Approx(0.75).epsilon(0.05));
    }
}

TEST_CASE("Silt: nothing clicks") {
    enableFlushToZero();
    // A steady value: anything but a smooth window, place, or fade would show as a step, and the
    // sample itself is cut off at full level at both ends. 40 Hz the same way, for the reading.
    const Made flat(24000, 1, [](int, int) { return 0.8f; });
    const Made low = sine(40.0, 24000);
    struct Case {
        const char* what;
        std::function<void(Silt&)> set;
    };
    auto shown = [](int index, double v) { return valueFor(paramOf(index), v); };
    const std::vector<Case> cases = {
        {"defaults", [](Silt&) {}},
        {"short", [&](Silt& x) { x.setParam(Silt::kSize, shown(Silt::kSize, 12.0)); }},
        {"pluck", [](Silt& x) { x.setParam(Silt::kShape, 1.f); }},
        {"flat", [](Silt& x) { x.setParam(Silt::kShape, 0.f); }},
        {"at the end", [](Silt& x) { x.setParam(Silt::kPosition, 1.f); }},
        {"scanning round", [](Silt& x) { x.setParam(Silt::kScan, 1.f); }},
        {"backwards", [](Silt& x) { x.setParam(Silt::kReverse, 1.f); }},
        {"longer than the sample", [](Silt& x) {
             x.setParam(Silt::kSize, 1.f);
             x.setParam(Silt::kTune, 1.f);
         }},
        {"thin", [](Silt& x) { x.setParam(Silt::kDensity, 0.f); }},
    };
    float worst = 0.f;
    for (const Case& k : cases) {
        for (const Made* m : {&flat, &low}) {
            Silt x;
            plain(x);
            x.setParam(kAmpAttack, valueFor(kAmpPage.main[0], 30.0));
            x.setParam(Silt::kScatter, valueFor(paramOf(Silt::kScatter), 200.0));
            x.setParam(Silt::kTiming, 0.7f);
            x.setParam(Silt::kWaver, 0.1f);
            k.set(x);
            m->on(x);
            x.noteOn(60, 1.f);
            Stereo out = render(x, 24000);
            // A bend that carries long grains towards the end, the same key again and other keys
            // (voices taken), and letting go.
            x.setPitchBend(7.f);
            out.append(render(x, 12000));
            x.noteOn(60, 1.f);
            out.append(render(x, 6000));
            for (int n = 0; n < 9; ++n) {
                x.noteOn(50 + n, 1.f);
                out.append(render(x, 3000));
            }
            const std::string what = k.what;
            CAPTURE(what);
            CAPTURE((m == &flat));
            worst = std::fmax(worst, above(out.l, 6000.0, 0, out.frames()));
            CHECK(above(out.l, 6000.0, 0, out.frames()) < 0.012f * std::fmax(1.f, peak(out)));
            CHECK(allFinite(out));
        }
    }
    std::printf("[silt] most above 6 kHz with nothing up there in the sample: %.4f\n", (double)worst);
}

TEST_CASE("Silt: the cloud is there at once, and never thicker than its bound") {
    enableFlushToZero();
    const Made c4 = sine(noteHz(60));
    for (double size : {30.0, 200.0, 1000.0}) {
        Silt x;
        plain(x);
        c4.on(x);
        x.setParam(Silt::kSize, valueFor(paramOf(Silt::kSize), size));
        x.setParam(Silt::kDensity, 1.f);
        x.setParam(Silt::kScatter, 0.6f);
        x.setParam(Silt::kTiming, 1.f);
        x.noteOn(60, 1.f);
        const Stereo out = render(x, 96000);
        CAPTURE(size);
        CHECK(rms(out.l, 480, 4800) > 0.5 * rms(out.l, 48000, 96000));
        CHECK(x.mostGrains() <= Silt::kMaxGrains);
        CHECK(x.mostGrains() >= 8);
    }
    // Eight notes at the thickest, struck again and again.
    Silt x;
    c4.on(x);
    x.setParam(Silt::kDensity, 1.f);
    x.setParam(Silt::kSize, 1.f);
    x.setParam(Silt::kTiming, 1.f);
    for (int k = 0; k < 40; ++k) {
        x.noteOn(50 + (k * 5) % 23, 0.8f);
        (void)render(x, 1500);
        CHECK(x.grainsSounding() <= kSynthVoices * Silt::kMaxGrains);
    }
}

TEST_CASE("Silt: density, size, and shape change the texture more than the level") {
    enableFlushToZero();
    loadBundledSamples();
    double least = 1e9, most = 0.0;
    const Made c4 = sine(noteHz(60));
    for (float density : {0.4f, 0.6f, 0.8f, 1.f}) {
        for (float size : {0.3f, 0.65f, 0.9f}) {
            for (float shape : {0.f, 0.5f, 1.f}) {
                Silt x;
                plain(x);
                c4.on(x);
                x.setParam(Silt::kTiming, 0.5f);
                x.setParam(Silt::kScatter, 0.5f);
                x.setParam(Silt::kDensity, density);
                x.setParam(Silt::kSize, size);
                x.setParam(Silt::kShape, shape);
                x.noteOn(60, 1.f);
                const Stereo out = render(x, 192000);
                const double r = rms(out.l, 9600, 192000);
                least = std::fmin(least, r);
                most = std::fmax(most, r);
            }
        }
    }
    std::printf("[silt] rms over density, size, and shape: %.3f .. %.3f\n", least, most);
    CHECK(most < 3.2 * least);   // 10 dB from a single thin pluck to a thick flat cloud
    // In step (the sample scanned at the speed it is read): not much louder than scattered.
    Silt x;
    plain(x);
    c4.on(x);
    x.setParam(Silt::kScan, 1.f);
    x.setParam(Silt::kDensity, 1.f);
    x.noteOn(60, 1.f);
    CHECK(peak(render(x, 48000)) < 0.6f);
}

TEST_CASE("Silt: the same place on the tape makes the same cloud") {
    enableFlushToZero();
    loadBundledSamples();
    auto play = [](Silt& x, double beat, bool playing, int note = 60) {
        x.noteOn(note, 0.8f);
        const Stereo s = render(x, 9600, at(beat, playing));
        x.noteOff(note);
        (void)render(x, 96000, at(beat + 1.0, playing));
        return s;
    };
    Silt a, b;
    for (Silt* x : {&a, &b}) x->setParam(kAmpRelease, 0.f);
    const Stereo first = play(a, 16.0, true), second = play(a, 17.0, true);
    CHECK(!first.sameAs(second));                      // another beat, another cloud
    (void)play(b, 3.0, true);
    (void)play(b, 5.0, false);
    CHECK(play(b, 16.0, true).sameAs(first));          // whatever was played before
    // A block that begins a hair before the beat, or after.
    CHECK(play(b, 16.0 - 0.0021, true).sameAs(first));
    CHECK(play(b, 16.0 + 0.0021, true).sameAs(first));
    CHECK(!play(b, 16.0, true, 61).sameAs(first));
    // On a still tape each note is another.
    const Stereo still = play(a, 16.0, false);
    CHECK(!play(a, 16.0, false).sameAs(still));
}

TEST_CASE("Silt: reverse, interval, clock, tone, spread, and a stereo sample") {
    enableFlushToZero();
    const Made c4 = sine(noteHz(60));
    LiveState live;
    {
        Silt x;
        plain(x);
        c4.on(x);
        x.setParam(Silt::kReverse, 1.f);
        x.noteOn(60, 1.f);
        (void)render(x, 9600);
        x.publish(live);
        int back = 0, seen = 0;
        for (int i = 0; i < Silt::kLiveGrainCount; ++i) {
            const float v = live.v[Silt::kLiveGrains + i];
            if (v < 0.f) continue;
            ++seen;
            back += v >= 2000.f;
        }
        CHECK(seen >= 3);
        CHECK(back == seen);
    }
    {
        // All of the grains an octave up, or none of them.
        for (float share : {0.f, 1.f}) {
            Silt x;
            plain(x);
            c4.on(x);
            x.setParam(Silt::kTiming, 0.5f);
            x.setParam(Silt::kInterval, stepValue(2, Silt::kIntervals));
            x.setParam(Silt::kShare, share);
            x.noteOn(60, 1.f);
            const Stereo out = render(x, 48000);
            const double same = toneAmplitude(out.l, 4800, 48000, noteHz(60)), up = toneAmplitude(out.l, 4800, 48000, noteHz(72));
            CHECK((share > 0.5f ? up > 10.0 * same : same > 10.0 * up));
        }
    }
    {
        // Eighths at 120: a grain each quarter of a second, silence between them.
        Silt x;
        plain(x);
        c4.on(x);
        x.setParam(Silt::kClock, stepValue(3, Silt::kClocks));
        x.setParam(Silt::kSize, valueFor(paramOf(Silt::kSize), 100.0));
        x.noteOn(60, 1.f);
        const Stereo out = render(x, 48000, at(4.0));
        for (int k = 0; k < 4; ++k) {
            CHECK(peak(out, (size_t)(k * 12000 + 1500), (size_t)(k * 12000 + 3500)) > 0.15f);
            CHECK(peak(out, (size_t)(k * 12000 + 5200), (size_t)(k * 12000 + 11900)) < 1e-4f);
        }
    }
    {
        const Made high = sine(4000.0);
        double loud[2];
        for (int k = 0; k < 2; ++k) {
            Silt x;
            plain(x);
            high.on(x);
            x.setParam(Silt::kTone, k ? 0.3f : 1.f);
            x.noteOn(60, 1.f);
            loud[k] = rms(render(x, 24000).l, 4800, 24000);
        }
        CHECK(loud[1] < 0.1 * loud[0]);
    }
    {
        // Left and right hold different notes: apart when spread, together when not.
        const Made two(96000, 2, [](int i, int ch) {
            return 0.8f * (float)std::sin(2.0 * kTestPi * (ch ? 700.0 : 400.0) * i / 48000.0);
        });
        for (float spread : {0.f, 1.f}) {
            Silt x;
            plain(x);
            two.on(x);
            x.setParam(Silt::kTiming, 1.f);
            x.setParam(Silt::kScatter, 0.6f);
            x.setParam(Silt::kSpread, spread);
            x.noteOn(60, 1.f);
            const Stereo out = render(x, 96000);
            const double l400 = toneAmplitude(out.l, 4800, 96000, 400.0), r400 = toneAmplitude(out.r, 4800, 96000, 400.0);
            const double l700 = toneAmplitude(out.l, 4800, 96000, 700.0), r700 = toneAmplitude(out.r, 4800, 96000, 700.0);
            CAPTURE(spread);
            CHECK(l400 + l700 > 0.05);
            if (spread > 0.5f) {
                CHECK(l400 > 1.8 * r400);
                CHECK(r700 > 1.8 * l700);
            } else {
                CHECK(l400 == doctest::Approx(r400).epsilon(0.001));
            }
        }
    }
}

TEST_CASE("Silt: no sample is silence, and a sample may come and go under a note") {
    enableFlushToZero();
    SiltData missing;
    missing.slot = 0;   // named, not here
    const Made c4 = sine(noteHz(60)), tiny(20, 1, [](int, int) { return 0.5f; }), small(200, 1, [](int, int) { return 0.5f; });
    Silt x;
    x.setData(&missing);
    x.noteOn(60, 1.f);
    CHECK(peak(render(x, 4800)) == 0.f);
    c4.on(x);
    x.noteOn(64, 1.f);
    CHECK(peak(render(x, 9600)) > 0.05f);
    x.setData(&missing);
    x.noteOn(64, 1.f);   // the old grains finish on the sample they had
    CHECK(allFinite(render(x, 9600)));
    tiny.on(x);
    x.noteOn(67, 1.f);
    small.on(x);
    x.noteOn(69, 1.f);
    CHECK(allFinite(render(x, 9600)));
    // Another instrument's data is not taken for its own.
    struct Other : ModuleData {
        Other() : ModuleData("nami.other") {}
    } other;
    x.setData(&other);
    CHECK(allFinite(render(x, 64)));
}

TEST_CASE("Silt: golden render") {
    // Every shipped sample in turn: a chord, a run, and a held note under a bend while the place is
    // scanned. As Beacon's: the figures everywhere, the hash on the Linux x86-64 build only.
    enableFlushToZero();
    loadBundledSamples();
    Stereo all;
    for (int k = 0; k < 8; ++k) {
        Silt x;
        x.setParam(Silt::kSample, stepValue(k, Silt::kSlots));
        x.setParam(Silt::kDensity, 0.4f + 0.08f * (float)k);
        x.setParam(Silt::kSize, 0.2f + 0.1f * (float)k);
        x.setParam(Silt::kScan, 0.5f + 0.05f * (float)(k % 4));
        x.setParam(Silt::kShape, (float)(k % 5) * 0.25f);
        x.setParam(Silt::kInterval, stepValue(k, Silt::kIntervals));
        x.setParam(Silt::kReverse, 0.2f * (float)(k % 3));
        x.setParam(Silt::kTone, 1.f - 0.05f * (float)k);
        x.setParam(Silt::kClock, stepValue(k == 5 ? 6 : 0, Silt::kClocks));
        for (int n : {48, 55, 64}) x.noteOn(n, 0.7f);
        all.append(render(x, 9600, at(k)));
        for (int n : {48, 55, 64}) x.noteOff(n);
        for (int i = 0; i < 6; ++i) {
            x.noteOn(60 + 2 * i, 0.5f + 0.08f * (float)i);
            all.append(render(x, 2400, at(k + 0.125 * i)));
            x.noteOff(60 + 2 * i);
        }
        x.noteOn(72, 1.f);
        x.setPitchBend(2.f);
        all.append(render(x, 9600, at(k + 0.75)));
        x.noteOff(72);
        all.append(render(x, 9600, at(k + 1)));
    }
    const uint64_t h = fnv(all.l) ^ (fnv(all.r) * 31u);
    const double r = rms(all.l, 0, all.frames());
    std::printf("[golden] silt: %zu frames, peak %.4f, rms %.4f, hash %016" PRIx64 "\n", all.frames(), (double)peak(all), r, h);
    CHECK(allFinite(all));
    CHECK(peak(all) > 0.2f);
    CHECK(peak(all) < 1.41f);
    CHECK(r > 0.02);
#if defined(__x86_64__) && defined(__linux__)
    CHECK(h == 0x2965a88e33a0ff60ull);
#endif
}

TEST_CASE("benchmark: a held seven-note chord on Silt, Beacon, and Halyard") {
    enableFlushToZero();
    loadBundledSamples();
    const int notes[7] = {48, 55, 60, 64, 67, 71, 74};
    float sink = 0.f;
    auto time = [&](const char* what, Instrument& inst) {
        float l[kBlock], r[kBlock];
        HostClock clock;
        for (int n : notes) inst.noteOn(n, 0.8f);
        for (int i = 0; i < 2000; ++i) inst.render(l, r, kBlock, clock);
        double best = 1e30;
        for (int run = 0; run < 7; ++run) {
            const auto t0 = std::chrono::steady_clock::now();
            for (int i = 0; i < 2000; ++i) {
                inst.render(l, r, kBlock, clock);
                sink += l[3];
            }
            const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / 2000.0;
            best = std::fmin(best, ns);
        }
        std::printf("%-44s %7.0f ns a block, %.3f%% of real time a voice\n", what, best, 100.0 * best / 7.0 / (1e9 * kBlock / kSampleRate));
        CHECK(best < 1e9 * kBlock / kSampleRate);
    };
    std::printf("\n");
    Beacon beacon;
    beacon.setParam(kAmpSustain, 1.f);
    time("Beacon, defaults", beacon);
    Halyard halyard, heavy;
    halyard.setParam(Halyard::kDecay, 1.f);
    heavy.setParam(Halyard::kDecay, 1.f);
    heavy.setParam(Halyard::kStrings, 0.5f);
    heavy.setParam(Halyard::kDrive, 0.5f);
    heavy.setParam(Halyard::kBody, 1.f);
    time("Halyard, defaults", halyard);
    time("Halyard, two strings, drive, and body", heavy);
    for (int k = 0; k < 4; ++k) {
        Silt x;
        x.setParam(kAmpSustain, 1.f);
        if (k == 1) x.setParam(Silt::kDensity, 0.f);
        if (k >= 2) x.setParam(Silt::kDensity, 1.f);
        if (k == 3) {
            x.setParam(Silt::kSize, 0.f);   // a grain born every 1.25 ms a voice
            x.setParam(Silt::kTone, 0.7f);
            x.setParam(Silt::kInterval, 0.5f);
        }
        static const char* const what[4] = {"Silt, defaults (4 at once)", "Silt, 1 in 4 of the time", "Silt, 8 at once",
                                            "Silt, 8 at once, 10 ms, tone, interval"};
        time(what[k], x);
    }
    CHECK(sink == sink);
}
