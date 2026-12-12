// SPDX-License-Identifier: GPL-3.0-or-later
// nami.flotsam, the sample kit: each pad plays its stretch of its sample and nothing else; a
// sample chopped into slices plays slice by slice; reverse, choke, lo-fi rate and bits, decay;
// silent pads; and the kit a sound without one plays.
#include <cmath>
#include <memory>
#include <set>
#include <vector>

#include "doctest.h"

#include "engines/inst/flotsam.h"
#include "inst_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

// A mono sample whose value is its own position: x[i] = 0.1 + 0.8 * i / frames. Where a voice is
// reading can be told from what it plays.
std::shared_ptr<const SampleData> rampSample(int frames) {
    std::shared_ptr<SampleData> s = std::make_shared<SampleData>();
    s->name = "ramp";
    s->sampleRate = kSampleRate;
    s->channels = 1;
    s->frames.resize((size_t)frames);
    for (int i = 0; i < frames; ++i) s->frames[(size_t)i] = 0.1f + 0.8f * float(i) / float(frames);
    return s;
}

// Pad values at the defaults with a stretch.
std::vector<float> padValues(float start, float end) {
    std::vector<float> v(Flotsam::padDefaults(), Flotsam::padDefaults() + 9);
    v[0] = start;
    v[1] = end;
    return v;
}

struct Kit {
    FlotsamData data;
    Flotsam inst;
    explicit Kit(const std::shared_ptr<const SampleData>& s) {
        for (int p = 0; p < 16; ++p) data.keep[p] = s;
        setDefaults(inst);
        inst.setParam(Flotsam::kVolume, 48.f / 54.f);   // exactly 0 dB
        inst.setData(&data);
    }
    void pad(int p, const std::vector<float>& v) { data.pads[p] = Flotsam::padFrom(data.keep[p].get(), v.data()); }
};

// The first frame at or after `from` above `level`, or -1.
int firstAbove(const std::vector<float>& x, size_t from, float level) {
    for (size_t i = from; i < x.size(); ++i)
        if (std::fabs(x[i]) > level) return (int)i;
    return -1;
}
int lastAbove(const std::vector<float>& x, float level) {
    for (size_t i = x.size(); i-- > 0;)
        if (std::fabs(x[i]) > level) return (int)i;
    return -1;
}

}  // namespace

TEST_CASE("flotsam: a pad plays its stretch of the sample and nothing else") {
    const int n = 48000;
    Kit k(rampSample(n));
    k.pad(0, padValues(0.25f, 0.5f));
    k.inst.noteOn(36, 1.f);
    const Stereo out = render(k.inst, 24000);
    const int first = firstAbove(out.l, 0, 1e-4f), last = lastAbove(out.l, 1e-4f);
    REQUIRE(first >= 0);
    CHECK(first < 4);
    // A quarter of the sample, to within its 2 ms fade at the end.
    CHECK(last >= 12000 - 100);
    CHECK(last < 12000);
    // It reads from a quarter of the way in: the ramp's value there, once its 0.5 ms fade-in is over.
    CHECK(out.l[100] == doctest::Approx(0.1f + 0.8f * (0.25f * n + 100.f) / n).epsilon(0.01));
    CHECK(out.l[11000] == doctest::Approx(0.1f + 0.8f * (0.25f * n + 11000.f) / n).epsilon(0.01));
    CHECK(out.l[200] == doctest::Approx(out.r[200]));   // mono, centred
}

TEST_CASE("flotsam: chopped into 16, each pad plays its own slice; moving a slice's edges moves only it") {
    const int n = 32000;
    Kit k(rampSample(n));
    for (int p = 0; p < 16; ++p) k.pad(p, padValues(float(p) / 16.f, float(p + 1) / 16.f));
    for (int p = 0; p < 16; ++p) {
        k.inst.reset();
        k.inst.noteOn(36 + p, 1.f);
        const Stereo out = render(k.inst, 4000);
        CAPTURE(p);
        // 50 frames in: past the fade-in, reading slice p.
        const float want = 0.1f + 0.8f * (float(p) / 16.f * n + 50.f) / n;
        CHECK(out.l[50] == doctest::Approx(want).epsilon(0.01));
        const int last = lastAbove(out.l, 1e-4f);
        CHECK(last >= 2000 - 100);
        CHECK(last < 2000);   // a sixteenth of 32000 frames
    }
    // Slice 3's end moved to the middle of slice 5: it plays on to there; slice 4 is as it was.
    k.pad(2, padValues(2.f / 16.f, 4.5f / 16.f));
    k.inst.reset();
    k.inst.noteOn(38, 1.f);
    Stereo out = render(k.inst, 8000);
    CHECK(lastAbove(out.l, 1e-4f) >= 5000 - 100);
    k.inst.reset();
    k.inst.noteOn(39, 1.f);
    out = render(k.inst, 8000);
    CHECK(lastAbove(out.l, 1e-4f) < 2000);
    CHECK(out.l[50] == doctest::Approx(0.1f + 0.8f * (3.f / 16.f * n + 50.f) / n).epsilon(0.01));
}

TEST_CASE("flotsam: reverse plays the stretch from its end; pitch reads it faster") {
    const int n = 48000;
    Kit k(rampSample(n));
    std::vector<float> v = padValues(0.f, 0.5f);
    v[5] = 1.f;   // reverse
    k.pad(0, v);
    k.inst.noteOn(36, 1.f);
    Stereo out = render(k.inst, 30000);
    CHECK(out.l[100] == doctest::Approx(0.1f + 0.8f * (0.5f * n - 101.f) / n).epsilon(0.01));
    CHECK(lastAbove(out.l, 1e-4f) < 24000);

    // Twelve semitones up: an octave, the stretch in half the time.
    v = padValues(0.f, 0.5f);
    v[2] = (24.f + 12.f) / 48.f;
    k.pad(1, v);
    k.inst.reset();
    k.inst.noteOn(37, 1.f);
    out = render(k.inst, 30000);
    const int last = lastAbove(out.l, 1e-4f);
    CHECK(last >= 12000 - 100);
    CHECK(last < 12000);
}

TEST_CASE("flotsam: choke cuts the other pads within 8 ms; without it they ring on") {
    Kit k(rampSample(48000));
    k.pad(0, padValues(0.f, 1.f));
    k.pad(1, padValues(0.f, 1.f));
    k.inst.setParam(Flotsam::kChoke, 1.f);
    k.inst.noteOn(36, 1.f);
    render(k.inst, 960);
    k.inst.noteOn(37, 1.f);
    render(k.inst, 960);   // 20 ms: pad 1's tail is over
    LiveState live;
    k.inst.publish(live);
    CHECK(live.v[0] == 0.f);
    CHECK(live.v[1] > 0.5f);

    k.inst.reset();
    k.inst.setParam(Flotsam::kChoke, 0.f);
    k.inst.noteOn(36, 1.f);
    render(k.inst, 960);
    k.inst.noteOn(37, 1.f);
    render(k.inst, 960);
    k.inst.publish(live);
    CHECK(live.v[0] > 0.5f);
    CHECK(live.v[1] > 0.5f);
}

TEST_CASE("flotsam: lo-fi holds the rate down and cuts the bits; decay shortens a pad") {
    const int n = 48000;
    Kit k(rampSample(n));
    // Bits: 4 bits is steps of 1/8: the ramp plays as a staircase of a few levels.
    std::vector<float> v = padValues(0.f, 1.f);
    v[8] = 6.f / 8.f;   // "4"
    REQUIRE(Flotsam::bits(v[8]) == 4);
    k.pad(0, v);
    k.inst.noteOn(36, 1.f);
    Stereo out = render(k.inst, 40000);
    std::set<int> levels;
    for (int i = 100; i < 40000; ++i) levels.insert((int)std::lround(out.l[(size_t)i] * 1000.f));
    CHECK(levels.size() <= 9);
    for (int i = 100; i < 40000; i += 997) CHECK(std::fabs(out.l[(size_t)i] * 8.f - std::round(out.l[(size_t)i] * 8.f)) < 0.01f);

    // Rate: held at about 2 kHz, a new value every 24 frames or so.
    v = padValues(0.f, 1.f);
    v[7] = 0.82f;
    const float hz = Flotsam::rateHz(v[7]);
    CHECK(hz < 3000.f);
    k.pad(1, v);
    k.inst.reset();
    k.inst.noteOn(37, 1.f);
    out = render(k.inst, 20000);
    int changes = 0;
    for (int i = 1001; i < 20000; ++i) changes += out.l[(size_t)i] != out.l[(size_t)i - 1];
    CHECK(changes == doctest::Approx(19000.0 * hz / 48000.0).epsilon(0.05));

    // Decay: 100 ms to -60 dB instead of a second of ramp.
    v = padValues(0.f, 1.f);
    v[6] = std::log(100.f / 20.f) / std::log(4000.f / 20.f);
    CHECK(Flotsam::decaySeconds(v[6]) == doctest::Approx(0.1f).epsilon(0.02));
    k.pad(2, v);
    k.inst.reset();
    k.inst.noteOn(38, 1.f);
    out = render(k.inst, 20000);
    // 60 dB down after 100 ms: the ramp's 0.1 (and a little more) is then near 1e-4.
    CHECK(lastAbove(out.l, 1e-4f) < 5600);
    CHECK(lastAbove(out.l, 1e-4f) > 4000);
    // Half way, 30 dB down (the ramp has risen a little meanwhile).
    CHECK(std::fabs(out.l[2400]) < 0.05f * std::fabs(out.l[10]));
}

TEST_CASE("flotsam: a pad without a sample is silent; a sound without a kit plays the default one") {
    std::shared_ptr<const SampleData> s = rampSample(4800);
    Kit k(s);
    k.data.pads[0] = Flotsam::padFrom(nullptr, padValues(0.f, 1.f).data());
    k.pad(1, padValues(0.f, 1.f));
    k.inst.noteOn(36, 1.f);
    Stereo out = render(k.inst, 2000);
    CHECK(peak(out) == 0.f);
    LiveState live;
    k.inst.publish(live);
    CHECK(live.scope[Flotsam::kOutline + 0] == -1.f);   // no sample
    CHECK(live.scope[Flotsam::kOutline + 1] == -0.5f);  // a sample, silent

    // No data at all: the default kit, made from the library in prepare().
    Flotsam plain;
    setDefaults(plain);
    plain.setData(nullptr);
    int samples[16];
    Flotsam::defaultSamples(samples);
    REQUIRE(samples[0] >= 0);
    plain.noteOn(36, 1.f);
    out = render(plain, 4800);
    CHECK(peak(out) > 0.01f);
}
