// SPDX-License-Identifier: GPL-3.0-or-later
// nami.drift and the sample library: loading, the played stretch, pitch, stereo, clicks,
// and what it publishes.
#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "doctest.h"
#include "engines/inst/drift.h"
#include "engines/inst/sample_library.h"
#include "inst_test_util.h"

using namespace nr;
using namespace nrtest;

namespace nrtest {

int loadBundledSamples() {
    static int loaded = -1;
    if (loaded < 0) loaded = sampleLibrary().loadFolder(bundledSamplesDir());
    return loaded;
}

}  // namespace nrtest

namespace {

// The app loads the bundled samples at start-up, before any sampler exists. This test
// program does the same before main(), so every test (the generic ones in test_modules.cpp
// included) sees a library like the app's.
const int kBundledAtStart = loadBundledSamples();

// Swaps the shared library's contents for one test, then puts the bundled samples back. No
// sampler instance may outlive it (the library's threading rule).
struct LibrarySwap {
    LibrarySwap() { sampleLibrary().clear(); }
    ~LibrarySwap() {
        sampleLibrary().clear();
        sampleLibrary().loadFolder(bundledSamplesDir());
    }
};

SampleData ramp(int frames, int rate) {
    SampleData s;
    s.name = "ramp";
    s.sampleRate = rate;
    s.channels = 1;
    s.frames.resize((size_t)frames);
    for (int i = 0; i < frames; ++i) s.frames[(size_t)i] = (float)i / (float)frames;
    return s;
}

SampleData sine(double hz, double seconds, int rate, double amp = 0.5) {
    SampleData s;
    s.name = "sine";
    s.sampleRate = rate;
    s.channels = 1;
    const int n = (int)(seconds * rate);
    s.frames.resize((size_t)n);
    for (int i = 0; i < n; ++i) s.frames[(size_t)i] = (float)(amp * std::sin(2.0 * kTestPi * hz * i / rate));
    return s;
}

SampleData stereoTones(double hzL, double hzR, double ampR, double seconds) {
    SampleData s;
    s.name = "stereo";
    s.sampleRate = 48000;
    s.channels = 2;
    const int n = (int)(seconds * 48000);
    s.frames.resize((size_t)n * 2);
    for (int i = 0; i < n; ++i) {
        s.frames[2 * (size_t)i] = (float)(0.5 * std::sin(2.0 * kTestPi * hzL * i / 48000.0));
        s.frames[2 * (size_t)i + 1] = (float)(ampR * std::sin(2.0 * kTestPi * hzR * i / 48000.0));
    }
    return s;
}

// A Drift held at full level: no filter, instant attack, full sustain, no velocity.
void plain(Drift& d) {
    d.setParam(Drift::kTone, 1.f);
    d.setParam(Drift::kFade, 0.f);
    d.setParam(kAmpAttack, 0.f);
    d.setParam(kAmpSustain, 1.f);
    d.setParam(kAmpRelease, valueFor(kAmpPage.main[3], 20.0));
    d.setParam(kAmpVelocity, 0.f);
}

// What a ramp sample's output says about where in the sample it is playing.
double gainOf(const Drift& d) {
    (void)d;
    const ParamInfo& v = kAmpPage.alt[3];
    return 0.5 * std::pow(10.0, (v.lo + (v.hi - v.lo) * v.def) / 20.0);  // voice gain times volume
}

size_t lastAbove(const std::vector<float>& x, float level) {
    size_t last = 0;
    for (size_t i = 0; i < x.size(); ++i)
        if (std::fabs(x[i]) > level) last = i;
    return last;
}

void put16(std::vector<unsigned char>& b, int v) {
    b.push_back((unsigned char)(v & 0xff));
    b.push_back((unsigned char)((v >> 8) & 0xff));
}
void put32(std::vector<unsigned char>& b, uint32_t v) {
    for (int k = 0; k < 4; ++k) b.push_back((unsigned char)((v >> (8 * k)) & 0xff));
}

// Writes a 16-bit PCM WAV of `channels` channels, each frame the same sine.
void writeWav(const std::string& path, int channels, int rate, int frames, double hz) {
    std::vector<unsigned char> b;
    const uint32_t data = (uint32_t)(frames * channels * 2);
    b.insert(b.end(), {'R', 'I', 'F', 'F'});
    put32(b, 36 + data);
    b.insert(b.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    put32(b, 16);
    put16(b, 1);
    put16(b, channels);
    put32(b, (uint32_t)rate);
    put32(b, (uint32_t)(rate * channels * 2));
    put16(b, channels * 2);
    put16(b, 16);
    b.insert(b.end(), {'d', 'a', 't', 'a'});
    put32(b, data);
    for (int i = 0; i < frames; ++i)
        for (int c = 0; c < channels; ++c) put16(b, (int)std::lround(16000.0 * std::sin(2.0 * kTestPi * hz * i / rate)));
    FILE* f = std::fopen(path.c_str(), "wb");
    REQUIRE(f);
    std::fwrite(b.data(), 1, b.size(), f);
    std::fclose(f);
}

void writeBytes(const std::string& path, const std::string& bytes) {
    FILE* f = std::fopen(path.c_str(), "wb");
    REQUIRE(f);
    if (!bytes.empty()) std::fwrite(bytes.data(), 1, bytes.size(), f);
    std::fclose(f);
}

}  // namespace

TEST_CASE("sample library: the bundled samples load") {
    CHECK(kBundledAtStart == 8);
    const SampleLibrary& lib = sampleLibrary();
    REQUIRE(lib.count() == 8);
    const char* names[8] = {"01-tine", "02-chiff", "03-vowel", "04-glass", "05-sweep", "06-knock", "07-stab", "08-sub"};
    double seconds = 0.0;
    for (int i = 0; i < 8; ++i) {
        auto s = lib.at(i);
        REQUIRE(s.get() != nullptr);
        CAPTURE(i);
        CHECK(s->name == names[i]);
        CHECK(s->sampleRate == 48000);
        CHECK(s->channels == 1);
        CHECK(s->frameCount() > 48000 / 4);
        float top = 0.f;
        for (float o : s->outline) {
            CHECK(o >= 0.f);
            CHECK(o <= 1.f);
            top = std::fmax(top, o);
        }
        CHECK(top == doctest::Approx(0.8f).epsilon(0.01));  // the script normalises to 0.8
        seconds += (double)s->frameCount() / 48000.0;
    }
    std::printf("bundled samples: %.2f s in all\n", seconds);
    CHECK(seconds < 10.9);  // under 1 MB of 16-bit mono
    CHECK(!lib.at(8));
    CHECK(!lib.at(-1));
}

TEST_CASE("sample library: reads a folder in name order and skips what it cannot read") {
    char tmpl[] = "/tmp/nr_samples_XXXXXX";
    const char* dirPath = mkdtemp(tmpl);
    REQUIRE(dirPath);
    const std::string dir = dirPath;
    const std::vector<std::string> files = {"F-UPPER.WAV", "a-damaged.wav", "b-good.wav", "c-empty.wav",
                                            "d-three.wav", "e-notes.txt",   "g-long.wav"};
    writeWav(dir + "/F-UPPER.WAV", 1, 8000, 800, 500.0);
    static const char kDamaged[] = "RIFF\x10\x00\x00\x00WAVEjunkjunkjunk not a wave at all";
    writeBytes(dir + "/a-damaged.wav", std::string(kDamaged, sizeof kDamaged - 1));   // (it asked for 46 of 42 bytes)
    writeWav(dir + "/b-good.wav", 2, 44100, 4410, 441.0);
    writeBytes(dir + "/c-empty.wav", "");
    writeWav(dir + "/d-three.wav", 3, 48000, 480, 1000.0);
    writeBytes(dir + "/e-notes.txt", "not a sample");
    writeWav(dir + "/g-long.wav", 1, 1000, 31000, 50.0);  // 31 s: cut to 30

    {
        LibrarySwap swap;
        SampleLibrary& lib = sampleLibrary();
        CHECK(lib.loadFolder(dir + "/no-such-folder") == 0);
        CHECK(lib.loadFolder(dir) == 3);
        REQUIRE(lib.count() == 3);
        auto upper = lib.at(0), good = lib.at(1), longer = lib.at(2);
        CHECK(upper->name == "F-UPPER");
        CHECK(upper->channels == 1);
        CHECK(upper->sampleRate == 8000);
        CHECK(upper->frameCount() == 800);
        CHECK(good->name == "b-good");
        CHECK(good->channels == 2);
        CHECK(good->sampleRate == 44100);
        CHECK(good->frameCount() == 4410);
        // The values come through (16000 / 32768 of full scale, the same on both channels).
        float top = 0.f;
        for (float x : good->frames) top = std::fmax(top, std::fabs(x));
        CHECK(top == doctest::Approx(16000.0 / 32768.0).epsilon(0.001));
        CHECK(good->frames[200] == good->frames[201]);
        CHECK(longer->name == "g-long");
        CHECK(longer->frameCount() == 30000);
        // A folder name with or without a trailing slash.
        CHECK(lib.loadFolder(dir + "/") == 3);
        CHECK(lib.count() == 6);

        // Samples added from memory are cleaned and outlined; bad ones are refused.
        SampleData wild = sine(100.0, 0.01, 48000);
        wild.frames[3] = NAN;
        wild.frames[4] = 7.f;
        const int at = lib.add(wild);
        REQUIRE(at == 6);
        CHECK(lib.at(at)->frames[3] == 0.f);
        CHECK(lib.at(at)->frames[4] == 1.f);
        SampleData none;
        CHECK(lib.add(none) == -1);
        SampleData odd = sine(100.0, 0.01, 48000);
        odd.channels = 3;
        CHECK(lib.add(odd) == -1);
        lib.clear();
        CHECK(lib.count() == 0);
    }
    CHECK(sampleLibrary().count() == 8);  // the bundled set is back
    for (const std::string& f : files) unlink((dir + "/" + f).c_str());
    rmdir(dir.c_str());
}

TEST_CASE("Drift: module info and the default sound") {
    const ModuleInfo& info = Drift::moduleInfo();
    CHECK(std::string(info.id) == "nami.drift");
    CHECK(std::string(info.name) == "Drift");
    CHECK(info.kind == ModuleKind::Synth);
    const char* ids[8] = {"sample", "start", "length", "tone", "tune", "loop", "reverse", "fade"};
    for (int i = 0; i < 8; ++i) {
        REQUIRE(paramAt(info, i));
        CHECK(std::string(paramAt(info, i)->id) == ids[i]);
    }
    CHECK(paramAt(info, Drift::kSample)->steps == 32);
    CHECK(paramAt(info, Drift::kTune)->steps == 49);
    CHECK(std::string(paramAt(info, Drift::kTune)->labels[24]) == "0 st");
    CHECK(std::string(paramAt(info, Drift::kTune)->labels[48]) == "+24 st");
    CHECK(std::string(paramAt(info, Drift::kLoop)->labels[2]) == "back & forth");
    // Every bundled sample makes sound at defaults, at about Tide's level.
    for (int slot = 0; slot < 8; ++slot) {
        Drift d;
        d.setParam(Drift::kSample, stepValue(slot, 32));
        d.noteOn(60, 0.8f);
        const Stereo out = render(d, 24000);
        CAPTURE(slot);
        CHECK(peak(out) > 0.1f);
        CHECK(peak(out) < 0.5f);
    }
}

TEST_CASE("Drift: start and length pick the stretch that plays, forwards and in reverse") {
    LibrarySwap swap;
    const int n = 48000;
    sampleLibrary().add(ramp(n, 48000));
    struct Case {
        float start, length;
        bool reverse;
    };
    for (const Case& c : {Case{0.f, 1.f, false}, Case{0.25f, 0.5f, false}, Case{0.5f, 0.2f, false}, Case{0.25f, 0.5f, true}}) {
        Drift d;
        plain(d);
        d.setParam(Drift::kStart, c.start);
        d.setParam(Drift::kLength, c.length);
        d.setParam(Drift::kReverse, c.reverse ? 1.f : 0.f);
        d.noteOn(60, 1.f);
        const Stereo out = render(d, 72000);
        const double g = gainOf(d);
        const double S = c.start * n, E = S + c.length * (n - S);
        CAPTURE(c.start);
        CAPTURE(c.length);
        CAPTURE(c.reverse);
        // Where it is 100 frames in, and half way through.
        const double half = 0.5 * (E - S);
        const double at100 = c.reverse ? E - 1.0 - 100.0 : S + 100.0;
        const double atHalf = c.reverse ? E - 1.0 - half : S + half;
        CHECK(out.l[100] / g * n == doctest::Approx(at100).epsilon(0.002));
        CHECK(out.l[(size_t)half] / g * n == doctest::Approx(atHalf).epsilon(0.002));
        // It stops at the end of the stretch (a 2 ms fade, plus the edge smoother's few
        // milliseconds of tail), and stays stopped.
        const size_t last = lastAbove(out.l, 1e-4f);
        CHECK(std::fabs((double)last - (E - S)) < 300.0);
        CHECK(peak(out, (size_t)(E - S) + 600) == 0.f);
    }
    // An octave up plays it in half the time.
    Drift d;
    plain(d);
    d.noteOn(72, 1.f);
    CHECK(std::fabs((double)lastAbove(render(d, 48000).l, 1e-4f) - 24000.0) < 300.0);
}

TEST_CASE("Drift: loops forwards and back and forth") {
    LibrarySwap swap;
    const int n = 48000;
    sampleLibrary().add(ramp(n, 48000));
    const double S = 0.25 * n, E = S + 0.5 * (n - S), L = E - S;
    {
        Drift d;
        plain(d);
        d.setParam(Drift::kStart, 0.25f);
        d.setParam(Drift::kLength, 0.5f);
        d.setParam(Drift::kLoop, 0.5f);  // forward
        d.noteOn(60, 1.f);
        const Stereo out = render(d, 96000);
        const double g = gainOf(d);
        // The loop repeats exactly every L frames and stays inside the stretch (less the
        // 2 ms crossfade that runs into the stretch before the start).
        for (size_t t : {3000, 7000, 11000}) CHECK(std::fabs(out.l[t + (size_t)L] - out.l[t]) / g * n < 1.0);
        for (size_t t : {3000, 7000, 11000}) CHECK(std::fabs(out.l[t + 3 * (size_t)L] - out.l[t]) / g * n < 1.0);
        double lo = 1e9, hi = 0.0;
        for (size_t t = 200; t < out.frames(); ++t) {
            lo = std::fmin(lo, out.l[t] / g * n);
            hi = std::fmax(hi, out.l[t] / g * n);
        }
        std::printf("forward loop over [%.0f, %.0f): played from %.0f to %.0f\n", S, E, lo, hi);
        CHECK(lo > S - 100.0);
        CHECK(hi < E);
        CHECK(peak(out, 90000) > 0.1f);  // still going
    }
    {
        Drift d;
        plain(d);
        d.setParam(Drift::kStart, 0.25f);
        d.setParam(Drift::kLength, 0.5f);
        d.setParam(Drift::kLoop, 1.f);  // back and forth
        d.noteOn(60, 1.f);
        const Stereo out = render(d, 96000);
        const double g = gainOf(d);
        // Up from S to E, down to S, up again.
        CHECK(out.l[(size_t)(L + 3000)] / g * n == doctest::Approx(E - 3000.0).epsilon(0.002));
        CHECK(out.l[(size_t)(2 * L + 3000)] / g * n == doctest::Approx(S + 3000.0).epsilon(0.002));
        CHECK(out.l[(size_t)(3 * L + 3000)] / g * n == doctest::Approx(E - 3000.0).epsilon(0.002));
        // And in reverse it sets off downwards.
        Drift r;
        plain(r);
        r.setParam(Drift::kStart, 0.25f);
        r.setParam(Drift::kLength, 0.5f);
        r.setParam(Drift::kLoop, 1.f);
        r.setParam(Drift::kReverse, 1.f);
        r.noteOn(60, 1.f);
        const Stereo back = render(r, 48000);
        CHECK(back.l[3000] / g * n == doctest::Approx(E - 1.0 - 3000.0).epsilon(0.002));
        CHECK(back.l[(size_t)(L + 3000)] / g * n == doctest::Approx(S + 3000.0).epsilon(0.002));
    }
}

TEST_CASE("Drift: in tune at its root and an octave either way, at 48 and 44.1 kHz") {
    const double c4 = noteHz(60);
    for (int rate : {48000, 44100}) {
        LibrarySwap swap;
        sampleLibrary().add(sine(c4, 3.0, rate));
        for (int note : {48, 60, 72}) {
            Drift d;
            plain(d);
            d.noteOn(note, 1.f);
            const Stereo out = render(d, 48000);
            const double got = crossingHz(out.l, 4800, 43200);
            const double c = cents(got, noteHz(note));
            std::printf("sample at %d Hz, note %d: %.3f Hz (%+.3f cents)\n", rate, note, got, c);
            CAPTURE(rate);
            CAPTURE(note);
            CHECK(std::fabs(c) < 1.0);
        }
        // The tune selector moves it in whole semitones.
        Drift t;
        plain(t);
        t.setParam(Drift::kTune, stepValue(24 + 7, 49));
        t.noteOn(60, 1.f);
        CHECK(std::fabs(cents(crossingHz(render(t, 48000).l, 4800, 43200), noteHz(67))) < 1.0);
    }
}

TEST_CASE("Drift: an empty library, or an empty slot, is silent and safe") {
    {
        LibrarySwap swap;  // nothing loaded at all
        Drift d;
        for (int note : {36, 60, 84}) d.noteOn(note, 1.f);
        const Stereo out = render(d, 9600);
        CHECK(peak(out) == 0.f);
        CHECK(allFinite(out));
        LiveState live;
        d.publish(live);
        CHECK(live.v[Drift::kLiveLoaded] == 0.f);
        CHECK(live.v[Drift::kLivePlay] == 0.f);
        for (float s : live.scope) CHECK(s == 0.f);
        for (int i = 0; i < kParamsPerModule; ++i) d.setParam(i, 1.f);
        d.noteOn(60, 1.f);
        CHECK(peak(render(d, 4800)) == 0.f);
    }
    // With the eight bundled samples, slot 20 is empty.
    Drift d;
    d.setParam(Drift::kSample, stepValue(20, 32));
    d.noteOn(60, 1.f);
    CHECK(peak(render(d, 9600)) == 0.f);
    // Moving to an empty slot under a playing note lets it fade instead of cutting it.
    Drift m;
    m.setParam(kAmpMode, 0.5f);
    m.noteOn(60, 1.f);
    Stereo a = render(m, 4800);
    m.setParam(Drift::kSample, stepValue(20, 32));
    m.noteOn(62, 1.f);
    Stereo b = render(m, 4800);
    CHECK(std::fabs(b.l[0] - a.l.back()) < 0.05f);
    CHECK(peak(b, 480) == 0.f);
}

TEST_CASE("Drift: stereo samples play in stereo, and the side follows the envelope exactly") {
    LibrarySwap swap;
    sampleLibrary().add(stereoTones(440.0, 660.0, 0.5, 2.0));
    sampleLibrary().add(stereoTones(440.0, 660.0, 0.0, 2.0));  // left only
    {
        Drift d;
        plain(d);
        d.noteOn(60, 1.f);
        const Stereo out = render(d, 24000);
        const double l440 = toneAmplitude(out.l, 2400, 24000, 440.0), l660 = toneAmplitude(out.l, 2400, 24000, 660.0);
        const double r440 = toneAmplitude(out.r, 2400, 24000, 440.0), r660 = toneAmplitude(out.r, 2400, 24000, 660.0);
        std::printf("stereo sample: left 440 %.4f / 660 %.6f; right 440 %.6f / 660 %.4f\n", l440, l660, r440, r660);
        CHECK(l440 > 0.2);
        CHECK(r660 > 0.2);
        CHECK(l660 < 1e-3 * l440);
        CHECK(r440 < 1e-3 * r660);
    }
    // A sample with nothing on the right: through attack, decay, a volume move, velocity
    // changes, retriggers, and the release, the right channel stays empty. That only holds
    // if Drift's mirror of PolySynth's envelope, gain, and volume matches it sample for sample.
    Drift d;
    plain(d);
    d.setParam(Drift::kSample, stepValue(1, 32));
    d.setParam(kAmpMode, 0.5f);  // mono: always the centre voice
    d.setParam(kAmpAttack, valueFor(kAmpPage.main[0], 30.0));
    d.setParam(kAmpDecay, valueFor(kAmpPage.main[1], 200.0));
    d.setParam(kAmpSustain, 0.5f);
    d.setParam(kAmpVelocity, 1.f);
    d.setParam(kAmpRelease, valueFor(kAmpPage.main[3], 150.0));
    Stereo out;
    d.noteOn(60, 0.5f);
    out.append(render(d, 9000));
    d.setParam(kAmpVolume, 0.6f);
    out.append(render(d, 3000));
    d.noteOn(64, 1.f);  // a steal: the gain slides
    out.append(render(d, 7000));
    d.setParam(kAmpVolume, 0.95f);
    d.noteOn(67, 0.3f);
    out.append(render(d, 5000));
    d.noteOff(67);
    d.noteOff(64);
    d.noteOff(60);
    out.append(render(d, 12000));
    std::printf("left-only sample through envelopes and steals: left peak %.4f, right peak %.3g\n", (double)peak(out.l),
                (double)peak(out.r));
    CHECK(peak(out.l) > 0.03f);
    CHECK(peak(out.r) < 1e-5f * peak(out.l));
}

TEST_CASE("Drift: loops, retriggers, and moving the controls do not click") {
    LibrarySwap swap;
    sampleLibrary().add(sine(220.0, 1.0, 48000));
    auto stepAfter = [](Drift& d, int frames, const std::vector<float>& before) {
        const Stereo s = render(d, frames);
        return std::fmax(maxStep(s.l, 0, s.frames()), std::fabs(s.l[0] - before.back()));
    };
    // A forward loop whose length is no whole number of cycles: the crossfade covers it.
    {
        Drift d;
        plain(d);
        d.setParam(Drift::kStart, 0.1f);
        d.setParam(Drift::kLength, 0.1234f);
        d.setParam(Drift::kLoop, 0.5f);
        d.noteOn(60, 1.f);
        const Stereo out = render(d, 96000);
        const float natural = maxStep(out.l, 200, 4000);
        const float worst = maxStep(out.l, 200, 96000);
        std::printf("forward loop: largest step %.5f within a cycle, %.5f across many wraps\n", (double)natural, (double)worst);
        CHECK(worst < 1.5f * natural);
    }
    // A one-shot whose end is pulled in under the play head, and whose start jumps.
    {
        Drift d;
        plain(d);
        d.noteOn(60, 1.f);
        const Stereo a = render(d, 24000);
        const float natural = maxStep(a.l, 200, 24000);
        d.setParam(Drift::kLength, 0.1f);  // now ends long before where it is playing
        const float worst = stepAfter(d, 4800, a.l);
        std::printf("end pulled in under the head: largest step %.5f (a cycle: %.5f)\n", (double)worst, (double)natural);
        CHECK(worst < 1.5f * natural);
    }
    // Retriggers on a sounding voice, and bends and tape moves.
    {
        Drift d;
        plain(d);
        d.setParam(kAmpMode, 0.5f);
        d.setParam(Drift::kLoop, 0.5f);
        d.noteOn(60, 1.f);
        Stereo a = render(d, 7001);
        const float natural = maxStep(a.l, 200, 7001);
        d.noteOn(60, 1.f);
        float worst = stepAfter(d, 4800, a.l);
        a = render(d, 3333);
        d.noteOn(67, 1.f);
        worst = std::fmax(worst, stepAfter(d, 4800, a.l));
        a = render(d, 100);
        d.setPitchBend(5.f);
        worst = std::fmax(worst, stepAfter(d, 4800, a.l));
        a = render(d, 100);
        d.setTranspose(-12.f);
        worst = std::fmax(worst, stepAfter(d, 4800, a.l));
        std::printf("retriggers, bends, tape moves: largest step %.5f (a cycle at the root: %.5f)\n", (double)worst, (double)natural);
        // The highest pitch reached is 12 semitones up (67 + 5), which doubles the step.
        CHECK(worst < 2.2f * natural);
    }
}

TEST_CASE("Drift: publishes the sample's outline and where it is playing") {
    Drift d;
    LiveState live;
    d.publish(live);
    auto tine = sampleLibrary().at(0);
    REQUIRE(tine.get() != nullptr);
    CHECK(live.v[Drift::kLiveLoaded] == 1.f);
    CHECK(live.v[Drift::kLiveSlot] == 0.f);
    CHECK(live.v[Drift::kLiveStart] == 0.f);
    CHECK(live.v[Drift::kLiveEnd] == 1.f);
    CHECK(live.v[Drift::kLivePlay] == 0.f);
    for (int k = 0; k < 128; ++k) CHECK(live.scope[k] == tine->outline[k]);

    d.setParam(Drift::kStart, 0.2f);
    d.setParam(Drift::kLength, 0.5f);
    render(d, 64);
    d.publish(live);
    CHECK(live.v[Drift::kLiveStart] == doctest::Approx(0.2f).epsilon(0.001));
    CHECK(live.v[Drift::kLiveEnd] == doctest::Approx(0.6f).epsilon(0.001));
    d.setParam(Drift::kStart, 0.f);
    d.setParam(Drift::kLength, 1.f);
    d.noteOn(60, 1.f);
    render(d, 24000);  // half a second into a 1.6 second sample
    d.publish(live);
    CHECK(live.v[Drift::kLivePlay] == doctest::Approx(0.5 / 1.6).epsilon(0.01));
    CHECK(live.voices == 1);
    CHECK(live.lastNote == 60);
    CHECK(live.level > 0.f);

    d.setParam(Drift::kSample, stepValue(3, 32));
    render(d, 64);
    d.publish(live);
    CHECK(live.v[Drift::kLiveSlot] == doctest::Approx(3.f / 31.f));
    auto glass = sampleLibrary().at(3);
    for (int k = 0; k < 128; ++k) CHECK(live.scope[k] == glass->outline[k]);
}

TEST_CASE("Drift: deterministic, and the same however the stream is cut") {
    LibrarySwap swap;
    // A stereo sample and a mono one, so both paths and the side mirror are exercised.
    SampleData st = stereoTones(330.0, 495.0, 0.4, 1.0);
    for (size_t i = 0; i < st.frames.size(); i += 7) st.frames[i] *= 0.5f;  // something less regular
    sampleLibrary().add(st);
    sampleLibrary().add(sine(262.0, 0.7, 44100));
    auto perform = [](Drift& d, int frame) {
        if (frame % 1700 == 0) d.noteOn(48 + (frame / 1700) * 7 % 30, 0.4f + 0.15f * (float)((frame / 1700) % 4));
        if (frame % 1700 == 900) d.noteOff(48 + ((frame - 900) / 1700) * 7 % 30);
        if (frame % 2300 == 0) {
            const int which = (frame / 2300) % 9;
            const float v = 0.1f + 0.8f * (float)((frame / 2300) % 5) / 4.f;
            if (which == 0) d.setParam(Drift::kSample, stepValue((frame / 2300) % 3, 32));
            else if (which == 5) d.setParam(Drift::kLoop, v);
            else if (which == 6) d.setParam(Drift::kReverse, v > 0.5f ? 1.f : 0.f);
            else if (which == 8) d.setParam(kAmpVolume, 0.5f + 0.4f * v);
            else d.setParam(which, v);
        }
        if (frame % 3100 == 0) d.setPitchBend(-3.f + (float)((frame / 3100) % 7));
        if (frame % 3900 == 0) d.setTranspose(-4.f + 2.f * (float)((frame / 3900) % 5));
        if (frame == 30000) d.setParam(kAmpMode, 0.5f);
        if (frame == 60000) d.setParam(kAmpMode, 0.f);
    };
    Stereo outs[3];
    for (int pass = 0; pass < 3; ++pass) {
        Drift d;
        d.setParam(kAmpRelease, 0.3f);
        Rng cuts(5u + (uint32_t)pass);
        outs[pass] = silence(96000);
        int at = 0;
        while (at < 96000) {
            if (at % 100 == 0) perform(d, at);
            int n = pass == 0 ? 100 - at % 100 : 1 + cuts.below(pass == 1 ? 7 : 64);
            if (n > 100 - at % 100) n = 100 - at % 100;
            d.render(&outs[pass].l[(size_t)at], &outs[pass].r[(size_t)at], n, HostClock());
            at += n;
        }
    }
    CHECK(peak(outs[0]) > 0.05f);
    CHECK(allFinite(outs[0]));
    CHECK(outs[0].sameAs(outs[1]));
    CHECK(outs[0].sameAs(outs[2]));
    // Not all mid: the stereo sample left a difference between the channels.
    double side = 0.0;
    for (size_t i = 0; i < outs[0].frames(); ++i) side = std::fmax(side, std::fabs(outs[0].l[i] - outs[0].r[i]));
    CHECK(side > 0.01);
}
