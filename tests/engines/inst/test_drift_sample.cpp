// SPDX-License-Identifier: GPL-3.0-or-later
// Drift's SAMPLE page (wave 6): the sustain loop (`loop from`), the release (loop or play out),
// lo-fi rate and bits; a sample pinned by name (DriftData) plays in place of its slot's; and the
// page's defaults leave the sound as it was.
#include <cmath>
#include <memory>
#include <set>
#include <vector>

#include "doctest.h"
#include "engines/inst/drift.h"
#include "engines/registry.h"
#include "inst_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

// x[i] = 0.1 + 0.8 i / n: what it plays says where it reads.
std::shared_ptr<const SampleData> rampSample(int frames) {
    std::shared_ptr<SampleData> s = std::make_shared<SampleData>();
    s->name = "ramp";
    s->sampleRate = 48000;
    s->channels = 1;
    s->frames.resize((size_t)frames);
    for (int i = 0; i < frames; ++i) s->frames[(size_t)i] = 0.1f + 0.8f * float(i) / float(frames);
    return s;
}

// A Drift at full level and no filter, playing `sample` on slot 0 through a DriftData.
struct Rig {
    std::shared_ptr<const SampleData> sample;
    DriftData data;
    Drift d;
    explicit Rig(const std::shared_ptr<const SampleData>& s) : sample(s) {
        setDefaults(d);
        d.setParam(Drift::kTone, 1.f);
        d.setParam(Drift::kFade, 0.f);
        d.setParam(kAmpAttack, 0.f);
        d.setParam(kAmpSustain, 1.f);
        d.setParam(kAmpVelocity, 0.f);
        d.setParam(kAmpRelease, valueFor(kAmpPage.main[3], 20.0));
        d.setParam(Drift::kSample, 0.f);
        data.slot = 0;
        data.sample = sample.get();
        d.setData(&data);
    }
};

// Where the newest voice is reading, 0..1 of the sample, block by block.
std::vector<float> positions(Drift& d, int blocks) {
    std::vector<float> out;
    for (int b = 0; b < blocks; ++b) {
        render(d, kBlock);
        LiveState l;
        d.publish(l);
        out.push_back(l.v[Drift::kLivePlay]);
    }
    return out;
}

}  // namespace

TEST_CASE("drift sample page: four new controls, every default 0") {
    const ModuleInfo& info = Drift::moduleInfo();
    REQUIRE(info.pageCount == 3);
    CHECK(std::string(info.pages[2].name) == "sample");
    const int cells[4] = {Drift::kLoopFrom, Drift::kLetGo, Drift::kRate, Drift::kBits};
    for (int i : cells) {
        const ParamInfo* p = paramAt(info, i);
        REQUIRE(p);
        CHECK(p->def == 0.f);
    }
    char buf[32];
    formatParam(*paramAt(info, Drift::kLetGo), 1.f, buf, sizeof buf);
    CHECK(std::string(buf) == "play out");
    formatParam(*paramAt(info, Drift::kBits), 4.f / 8.f, buf, sizeof buf);
    CHECK(std::string(buf) == "6");
}

TEST_CASE("drift sample page: a sustain loop plays the start once, then loops from `loop from` to the end") {
    Rig r(rampSample(9600));   // 0.2 s
    r.d.setParam(Drift::kLoop, 0.5f);   // forward
    r.d.setParam(Drift::kLoopFrom, 0.5f);
    r.d.noteOn(60, 1.f);
    const std::vector<float> pos = positions(r.d, 200);   // 0.27 s: the first pass and a few loops
    // The first pass starts at the start...
    CHECK(pos[0] < 0.02f);
    // ...and after it, playing never goes back before half way (less the crossfade).
    float lowest = 1.f;
    for (size_t b = 160; b < pos.size(); ++b) lowest = std::fmin(lowest, pos[b]);
    CHECK(lowest > 0.45f);
    CHECK(lowest < 0.6f);

    // At 0 the whole stretch loops, as before.
    Rig whole(rampSample(9600));
    whole.d.setParam(Drift::kLoop, 0.5f);
    whole.d.noteOn(60, 1.f);
    const std::vector<float> all = positions(whole.d, 400);
    lowest = 1.f;
    for (size_t b = 160; b < all.size(); ++b) lowest = std::fmin(lowest, all[b]);
    CHECK(lowest < 0.05f);
}

TEST_CASE("drift sample page: release 'play out' leaves the loop at the key's release; 'loop' rings on") {
    for (int out = 0; out < 2; ++out) {
        CAPTURE(out);
        Rig r(rampSample(4800));   // 0.1 s
        r.d.setParam(Drift::kLoop, 0.5f);
        r.d.setParam(Drift::kLetGo, float(out));
        r.d.setParam(kAmpRelease, valueFor(kAmpPage.main[3], 2000.0));   // a long release
        r.d.noteOn(60, 1.f);
        render(r.d, 9600);
        r.d.noteOff(60);
        const Stereo after = render(r.d, 24000);   // half a second
        const float late = peak(after, 12000, 24000);
        if (out) CHECK(late == 0.f);       // played out to the end of the stretch and stopped
        else CHECK(late > 0.05f);          // still looping through the release
    }
}

TEST_CASE("drift sample page: lo-fi holds the rate and cuts the bits; at 0 they are not there") {
    Rig r(rampSample(48000));
    r.d.setParam(Drift::kBits, 6.f / 8.f);   // 4 bits: steps of 1/8
    r.d.noteOn(60, 1.f);
    Stereo out = render(r.d, 30000);
    std::set<int> levels;
    for (size_t i = 2000; i < 30000; ++i) levels.insert((int)std::lround(out.l[i] * 100000.f));
    CHECK(levels.size() <= 8);

    Rig h(rampSample(48000));
    h.d.setParam(Drift::kRate, 0.82f);   // about 2 kHz
    h.d.noteOn(60, 1.f);
    out = render(h.d, 30000);
    int changes = 0;
    for (size_t i = 2001; i < 30000; ++i) changes += out.l[i] != out.l[i - 1];
    const double hz = 48000.0 * std::pow(1000.0 / 48000.0, 0.82);
    CHECK(changes == doctest::Approx(28000.0 * hz / 48000.0).epsilon(0.05));

    // Both at 0: the ramp plays smoothly, every frame a new value.
    Rig plainRig(rampSample(48000));
    plainRig.d.noteOn(60, 1.f);
    out = render(plainRig.d, 30000);
    changes = 0;
    for (size_t i = 2001; i < 30000; ++i) changes += out.l[i] != out.l[i - 1];
    CHECK(changes > 27000);
}

TEST_CASE("drift: a pinned sample plays in place of its slot's, and only while the control is on that slot") {
    std::shared_ptr<const SampleData> ramp = rampSample(9600);
    Rig r(ramp);
    r.d.noteOn(60, 1.f);
    Stereo out = render(r.d, 2000);
    // The ramp's value there, times the voice's gain (0.5) and the volume at its default.
    const ParamInfo& vol = kAmpPage.alt[3];
    const double gain = 0.5 * std::pow(10.0, (vol.lo + (vol.hi - vol.lo) * vol.def) / 20.0);
    CHECK(out.l[1000] == doctest::Approx(gain * (0.1 + 0.8 * 1000.0 / 9600.0)).epsilon(0.02));
    LiveState l;
    r.d.publish(l);
    CHECK(l.v[Drift::kLiveLoaded] == 1.f);
    // Another slot: the library's sample there, not the pinned one (an empty slot is silent).
    r.d.allNotesOff();
    render(r.d, 4800);
    r.d.setParam(Drift::kSample, 31.f / 31.f);
    r.d.noteOn(60, 1.f);
    out = render(r.d, 2000);
    const float atSlot31 = out.l[1000];
    CHECK(std::fabs(atSlot31 - float(gain * (0.1 + 0.8 * 1000.0 / 9600.0))) > 0.01f);
    // A pin to a sample the library lacks: silence at its slot.
    DriftData missing;
    missing.slot = 0;
    missing.sample = nullptr;
    Drift d2;
    setDefaults(d2);
    d2.setData(&missing);
    d2.noteOn(60, 1.f);
    CHECK(peak(render(d2, 4800)) == 0.f);
}
