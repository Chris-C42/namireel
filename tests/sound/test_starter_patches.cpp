// SPDX-License-Identifier: GPL-3.0-or-later
// The starter library (assets/patches): what it holds, and that every patch plays.
//
// Each patch is rendered offline the way a track plays it: the instrument, then FX 1, then
// FX 2, in 64-frame blocks. Synths play four notes one after another (the first, third, and
// fifth degrees and the octave, from the patch's octave, kept between C2 and C5), then a
// three-note chord; drum modules play pad 36, then a few more pads, then two together. The
// figures are printed as "[patch]" lines, which is how the patches were tuned without ears:
//   peak     after both effects, in dBFS
//   loud     RMS while playing, dBFS
//   tail     RMS over the last half second, dBFS (reverbs and echoes ring on)
//   bright   a rough mean frequency, from the ratio of the signal's slope to its level
//   width    side over mid level: 0 is mono
//
// With NR_PATCH_WAVS set to a folder, each take is also written there as a 32-bit float WAV, to
// listen to or to look at in a spectrum.
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "audio/module_data.h"
#include "doctest.h"
#include "engines/inst/sample_library.h"
#include "engines/registry.h"
#include "model/fs.h"
#include "ui/sound/patch.h"

using namespace nr;

namespace {

const ModuleRegistry& registry() {
    static ModuleRegistry r;
    static bool made = false;
    if (!made) {
        registerBuiltinModules(r);
        made = true;
    }
    return r;
}

constexpr double kSeconds = 5.0;
constexpr int kFrames = int(kSeconds * kSampleRate);
constexpr float kVelocity = 0.8f;   // what the play surface sends

struct Event {
    int frame;
    int note;
    bool on;
};

struct Take {
    std::vector<float> l, r;
    int playedUntil = 0;   // frames: the end of the last note
};

std::vector<Event> phrase(const Sound& snd, bool drums, int* playedUntil) {
    std::vector<Event> ev;
    auto note = [&ev](double at, double len, int n) {
        ev.push_back({int(at * kSampleRate), n, true});
        ev.push_back({int((at + len) * kSampleRate), n, false});
    };
    if (drums) {
        const int pads[4] = {36, 37, 38, 40};
        for (int i = 0; i < 4; ++i) note(0.5 * i, 0.1, pads[i]);
        note(2.0, 0.1, 36);
        note(2.0, 0.1, 38);
        *playedUntil = int(2.5 * kSampleRate);
    } else {
        int base = 60 + 12 * int(snd.octave);
        base = base < 36 ? 36 : (base > 60 ? 60 : base);
        const int up[4] = {0, 4, 7, 12};
        for (int i = 0; i < 4; ++i) note(0.5 * i, 0.4, base + up[i]);
        for (int i = 0; i < 3; ++i) note(2.0, 0.8, base + up[i]);
        *playedUntil = int(2.8 * kSampleRate);
    }
    return ev;
}

Take render(const Sound& snd) {
    Take t;
    const ModuleInfo* info = registry().find(snd.instrument.id.c_str());
    REQUIRE(info);
    std::unique_ptr<Instrument> inst(registry().makeInstrument(snd.instrument.id.c_str()));
    REQUIRE(inst);
    inst->prepare(kSampleRate);   // after the samples are loaded: Drift takes them here
    inst->reset();
    for (int i = 0; i < kParamsPerModule; ++i) inst->setParam(i, snd.instrument.params[(size_t)i]);
    const std::shared_ptr<const ModuleData> data = instrumentData(snd.instrument);   // the sample it names
    inst->setData(data.get());
    std::unique_ptr<Effect> fx[2];
    for (int k = 0; k < 2; ++k) {
        if (snd.fx[k].id.empty()) continue;
        fx[k].reset(registry().makeEffect(snd.fx[k].id.c_str()));
        REQUIRE(fx[k]);
        fx[k]->prepare(kSampleRate);
        fx[k]->reset();
        for (int i = 0; i < kParamsPerModule; ++i) fx[k]->setParam(i, snd.fx[k].params[(size_t)i]);
    }
    const std::vector<Event> ev = phrase(snd, info->kind == ModuleKind::Drum, &t.playedUntil);
    t.l.assign((size_t)kFrames, 0.f);
    t.r.assign((size_t)kFrames, 0.f);
    HostClock clock;
    size_t next = 0;
    for (int at = 0; at < kFrames; at += kBlock) {
        // Events land on block edges, as in the engine.
        while (next < ev.size() && ev[next].frame < at + kBlock) {
            if (ev[next].on) inst->noteOn(ev[next].note, kVelocity);
            else inst->noteOff(ev[next].note);
            ++next;
        }
        float* l = &t.l[(size_t)at];
        float* r = &t.r[(size_t)at];
        inst->render(l, r, kBlock, clock);
        for (int k = 0; k < 2; ++k)
            if (fx[k]) fx[k]->process(l, r, kBlock, clock);
        clock.beat += double(kBlock) / kSampleRate * clock.bpm / 60.0;
    }
    return t;
}

double db(double v) { return v > 1e-9 ? 20.0 * std::log10(v) : -180.0; }

struct Figures {
    bool finite = true;
    double peak = 0, loud = 0, tail = 0, bright = 0, width = 0;
};

Figures measure(const Take& t) {
    Figures f;
    double sum = 0, slope = 0, mid = 0, side = 0, tail = 0;
    const int tailFrom = kFrames - kSampleRate / 2;
    for (int i = 0; i < kFrames; ++i) {
        const float l = t.l[(size_t)i], r = t.r[(size_t)i];
        if (!std::isfinite(l) || !std::isfinite(r)) {
            f.finite = false;
            continue;
        }
        const double a = std::fabs(l) > std::fabs(r) ? std::fabs(l) : std::fabs(r);
        if (a > f.peak) f.peak = a;
        const double m = 0.5 * (l + r), s = 0.5 * (l - r);
        if (i < t.playedUntil) {
            sum += m * m + s * s;
            mid += m * m;
            side += s * s;
            if (i > 0) {
                const double pm = 0.5 * (t.l[(size_t)i - 1] + t.r[(size_t)i - 1]);
                slope += (m - pm) * (m - pm);
            }
        }
        if (i >= tailFrom) tail += 0.5 * (double(l) * l + double(r) * r);
    }
    f.loud = std::sqrt(sum / double(t.playedUntil));
    f.tail = std::sqrt(tail / double(kFrames - tailFrom));
    // For a sine of frequency f the slope's RMS is 2 sin(pi f / sr) times the level.
    const double ratio = mid > 0 ? std::sqrt(slope / mid) : 0.0;
    f.bright = std::asin(ratio * 0.5 < 1.0 ? ratio * 0.5 : 1.0) * double(kSampleRate) / 3.14159265358979;
    f.width = mid > 0 ? std::sqrt(side / mid) : 0.0;
    return f;
}

std::vector<float> mono(const Take& t) {
    std::vector<float> m((size_t)kFrames);
    for (size_t i = 0; i < m.size(); ++i) m[i] = 0.5f * (t.l[i] + t.r[i]);
    return m;
}

void writeWav(const std::string& path, const Take& t) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    const uint32_t frames = (uint32_t)t.l.size(), bytes = frames * 8u;
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f);
    u32(36u + bytes);
    std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16);
    u16(3);   // IEEE float
    u16(2);
    u32(48000);
    u32(48000u * 8u);
    u16(8);
    u16(32);
    std::fwrite("data", 1, 4, f);
    u32(bytes);
    for (uint32_t i = 0; i < frames; ++i) {
        std::fwrite(&t.l[i], 4, 1, f);
        std::fwrite(&t.r[i], 4, 1, f);
    }
    std::fclose(f);
}

uint64_t hashOf(const Take& t) {
    uint64_t h = 1469598103934665603ull;
    for (const std::vector<float>* v : {&t.l, &t.r}) {
        const unsigned char* p = reinterpret_cast<const unsigned char*>(v->data());
        for (size_t i = 0; i < v->size() * sizeof(float); ++i) {
            h ^= p[i];
            h *= 1099511628211ull;
        }
    }
    return h;
}

void loadAssets(PatchLibrary& lib) {
    SampleLibrary& samples = sampleLibrary();
    samples.clear();
    REQUIRE(samples.loadFolder(fs::join(NR_ASSET_DIR, "samples")) == 8);
    REQUIRE(samples.loadUnslotted(fs::join(NR_ASSET_DIR, "textures"), true) == 12);
    lib.scan(fs::join(NR_ASSET_DIR, "patches"), "", &registry());
}

}  // namespace

TEST_CASE("starter patches: in four styles, over seven instruments, each effect used") {
    PatchLibrary lib;
    loadAssets(lib);
    CHECK(lib.skipped() == 0);

    // The 28 of wave 4 are still there as they were (pinned by hash below, with wave 8's); wave 8
    // added at least eight for each of its two engines, and wave 9 at least four for each of its
    // two effects, on any instrument.
    const int kInstruments = 7;   // wave 11: at least eight for Silt too
    int perInstrument[kInstruments] = {};
    const char* instruments[kInstruments] = {"nami.tide", "nami.halyard", "nami.drift", "nami.shingle", "nami.beacon",
                                             "nami.arcade", "nami.silt"};
    int perStyle[kPatchStyles] = {0, 0, 0, 0};
    const int kEffects = 8;   // wave 12: at least four for Eddy too
    int perEffect[kEffects] = {0, 0, 0, 0, 0, 0, 0, 0};
    const char* effects[kEffects] = {"nami.cove", "nami.grotto", "nami.sluice", "nami.swell", "nami.barnacle", "nami.breaker",
                                     "nami.spindrift", "nami.eddy"};
    for (int i = 0; i < lib.count(); ++i) {
        const PatchEntry& e = lib.at(i);
        const Patch& p = e.patch;
        CAPTURE(p.name);
        CHECK_FALSE(e.mine);
        CHECK(missingModule(p, registry()).empty());
        // Short lower-case names, and the file is named after the patch.
        CHECK(p.name.size() >= 3);
        CHECK(p.name.size() <= 16);
        for (char ch : p.name) CHECK(((ch >= 'a' && ch <= 'z') || ch == ' '));
        CHECK(e.path == fs::join(fs::join(NR_ASSET_DIR, "patches"), patchFileName(p.name)));
        for (int k = 0; k < i; ++k) CHECK(lib.at(k).patch.name != p.name);
        bool known = false;
        for (int k = 0; k < kInstruments; ++k) {
            perInstrument[k] += p.instrument.id == instruments[k] ? 1 : 0;
            known = known || p.instrument.id == instruments[k];
        }
        CHECK(known);
        int styles = 0;
        for (int s = 0; s < kPatchStyles; ++s) {
            if (patchHasStyle(p, s)) {
                ++perStyle[s];
                ++styles;
            }
        }
        CHECK(styles == 1);   // each patch belongs to one style
        // Every parameter is written, each id one the module has: a typo would be ignored
        // silently on loading, so it is caught here. The same for a modulation source, and for
        // the depths, which must name parameters of their own slot.
        const PatchSlot* slots[5] = {&p.instrument, &p.fx[0], &p.fx[1], &p.mod, &p.modB};
        for (const PatchSlot* sl : slots) {
            if (sl->id.empty()) continue;
            const ModuleInfo* info = registry().find(sl->id.c_str());
            REQUIRE(info);
            int declared = 0;
            for (int x = 0; x < kParamsPerModule; ++x) declared += paramAt(*info, x) ? 1 : 0;
            CHECK((int)sl->params.size() == declared);
            auto knows = [&](const std::string& id) {
                for (int x = 0; x < kParamsPerModule; ++x) {
                    const ParamInfo* pi = paramAt(*info, x);
                    if (pi && id == pi->id) return true;
                }
                return false;
            };
            for (const PatchValue& v : sl->params) {
                CAPTURE(v.id);
                CHECK(knows(v.id));
            }
            for (const PatchValue& v : sl->depth) {
                CAPTURE(v.id);
                CHECK(knows(v.id));
            }
            for (int k = 0; k < kEffects; ++k) perEffect[k] += sl->id == effects[k] ? 1 : 0;
        }
        // Drift and Silt patches name a shipped sample, and find it.
        if (p.instrument.id == "nami.drift" || p.instrument.id == "nami.silt") {
            REQUIRE(p.instrument.samples.size() == 1);
            bool found = false;
            for (int k = 0; k < sampleLibrary().count(); ++k)
                found = found || sampleLibrary().at(k)->name == p.instrument.samples[0].name;
            CHECK(found);
        }
    }
    CHECK(perInstrument[0] >= 8);
    CHECK(perInstrument[1] >= 7);
    CHECK(perInstrument[2] >= 6);
    CHECK(perInstrument[3] >= 7);
    for (int k = 4; k < kInstruments; ++k) {
        CAPTURE(instruments[k]);
        if (registry().find(instruments[k])) CHECK(perInstrument[k] >= 8);
    }
    int total = 0;
    for (int k = 0; k < kInstruments; ++k) total += perInstrument[k];
    CHECK(total == lib.count());
    for (int s = 0; s < kPatchStyles; ++s) CHECK(perStyle[s] >= 7);
    for (int k = 0; k < kEffects; ++k) {
        CAPTURE(effects[k]);
        if (k < 5) CHECK(perEffect[k] >= 3);
        else if (registry().find(effects[k])) CHECK(perEffect[k] >= 4);
    }
    sampleLibrary().clear();
}

TEST_CASE("starter patches: each one plays, finite and audible, never far past full scale, and no two alike") {
    PatchLibrary lib;
    loadAssets(lib);
    REQUIRE(lib.count() > 0);
    std::vector<Sound> sounds;
    std::vector<std::vector<float>> takes;
    std::printf("[patch] %-16s %-8s %-24s %7s %7s %7s %7s %6s\n", "name", "inst", "fx", "peak", "loud", "tail",
                "bright", "width");
    for (int i = 0; i < lib.count(); ++i) {
        const Patch& p = lib.at(i).patch;
        CAPTURE(p.name);
        Sound snd;
        REQUIRE(applyPatch(p, registry(), &snd));
        const Take t = render(snd);
        const Figures f = measure(t);
        const std::string fx = (p.fx[0].id.empty() ? std::string("-") : p.fx[0].id.substr(5)) + "+" +
                               (p.fx[1].id.empty() ? std::string("-") : p.fx[1].id.substr(5));
        std::printf("[patch] %-16s %-8s %-24s %7.1f %7.1f %7.1f %7.0f %6.2f\n", p.name.c_str(),
                    p.instrument.id.substr(5).c_str(), fx.c_str(), db(f.peak), db(f.loud), db(f.tail), f.bright,
                    f.width);
        CHECK(f.finite);
        CHECK(f.peak > 0.1);          // audible: within 20 dB of full scale at its loudest
        CHECK(f.loud > 0.01);         // and not a click: -40 dBFS or more while playing
        CHECK(f.peak < 1.41);         // never more than 3 dB past full scale, before the mixer
        sounds.push_back(snd);
        takes.push_back(mono(t));
        if (const char* dir = std::getenv("NR_PATCH_WAVS")) writeWav(std::string(dir) + "/" + patchFileName(p.name) + ".wav", t);
        // The 28 patches of wave 4 sound exactly as they did before wave 8's engines were added,
        // and those and wave 8's 18 as they did before wave 9's effects (hashes of the Linux
        // x86-64 build the tests run on; elsewhere only printed).
        static const std::map<std::string, uint64_t> kBefore = {
#include "starter_patch_hashes.inc"
        };
        const uint64_t h = hashOf(t);
        std::printf("[patch-hash] %-16s %016" PRIx64 "\n", p.name.c_str(), h);
        const auto before = kBefore.find(p.name);
#if defined(__x86_64__) && defined(__linux__)
        if (before != kBefore.end()) CHECK(h == before->second);
#else
        (void)before;
#endif
    }
    // No two are the same: not in their settings, and not to the ear (a correlation short of
    // 0.98 over the whole take, or a level 1 dB apart).
    for (size_t a = 0; a < sounds.size(); ++a) {
        for (size_t b = 0; b < a; ++b) {
            CAPTURE(lib.at((int)a).patch.name);
            CAPTURE(lib.at((int)b).patch.name);
            CHECK_FALSE(sameSound(sounds[a], sounds[b]));
            double ab = 0, aa = 0, bb = 0;
            for (size_t k = 0; k < takes[a].size(); ++k) {
                ab += double(takes[a][k]) * takes[b][k];
                aa += double(takes[a][k]) * takes[a][k];
                bb += double(takes[b][k]) * takes[b][k];
            }
            const double corr = ab / std::sqrt(aa * bb + 1e-30);
            const double levels = std::fabs(10.0 * std::log10((aa + 1e-30) / (bb + 1e-30)));
            CHECK((corr < 0.98 || levels > 1.0));
        }
    }
    sampleLibrary().clear();
}
