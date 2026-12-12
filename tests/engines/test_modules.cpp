// SPDX-License-Identifier: GPL-3.0-or-later
// Tests every registered module must pass, whatever it is. They walk the registry, so a new
// engine or effect is covered as soon as it is added to builtin.cpp.
//
// The block-size property tested here: control-rate work runs on a fixed 16-frame grid
// counted from reset(), not from the start of a call, so the output depends only on which
// frame each event lands on. The host always calls with frames <= kBlock (normally exactly
// kBlock); any other way of cutting the same stream into calls of 1..kBlock frames gives
// the same samples, bit for bit.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engine_test_util.h"
#include "engines/poly_synth.h"
#include "engines/registry.h"

using namespace nr;
using namespace nrtest;

namespace {

ModuleRegistry& registry() {
    static ModuleRegistry reg;
    static bool done = false;
    if (!done) {
        registerBuiltinModules(reg);
        done = true;
    }
    return reg;
}

std::vector<const ModuleInfo*> modulesOf(ModuleKind kind) {
    std::vector<const ModuleInfo*> out;
    for (int i = 0; i < registry().count(kind); ++i) out.push_back(registry().at(kind, i));
    return out;
}

std::vector<const ModuleInfo*> instruments() {
    std::vector<const ModuleInfo*> out = modulesOf(ModuleKind::Synth);
    for (const ModuleInfo* m : modulesOf(ModuleKind::Drum)) out.push_back(m);
    return out;
}

std::unique_ptr<Instrument> makeInstrument(const ModuleInfo* m) {
    std::unique_ptr<Instrument> inst(registry().makeInstrument(m->id));
    REQUIRE(inst);
    inst->prepare(kSampleRate);
    float defs[kParamsPerModule];
    defaultParams(*m, defs);
    for (int i = 0; i < kParamsPerModule; ++i) inst->setParam(i, defs[i]);
    return inst;
}

std::unique_ptr<Effect> makeEffect(const ModuleInfo* m) {
    std::unique_ptr<Effect> fx(registry().makeEffect(m->id));
    REQUIRE(fx);
    fx->prepare(kSampleRate);
    float defs[kParamsPerModule];
    defaultParams(*m, defs);
    for (int i = 0; i < kParamsPerModule; ++i) fx->setParam(i, defs[i]);
    return fx;
}

// Noise bursts with gaps: something for an effect to chew on.
Stereo testSignal(int frames, uint32_t seed, float level = 0.8f) {
    Stereo s = silence(frames);
    Rng rng(seed);
    for (int i = 0; i < frames; ++i) {
        const bool on = (i / 3000) % 3 != 2;
        s.l[(size_t)i] = on ? level * rng.bipolar() : 0.f;
        s.r[(size_t)i] = on ? level * rng.bipolar() : 0.f;
    }
    return s;
}

// One step of a random performance on an instrument. `notes` tracks what is held.
void randomEvents(Instrument& inst, const ModuleInfo& info, Rng& rng, std::vector<int>& notes, bool extremes) {
    const int changes = rng.below(4);
    for (int c = 0; c < changes; ++c) {
        const int index = rng.below(kParamsPerModule);
        float v = rng.unit();
        if (extremes && rng.below(3) == 0) v = rng.below(2) ? 1.f : 0.f;
        // Leave the volume alone some of the time so the test is not mostly silence.
        if (paramAt(info, index) && std::strcmp(paramAt(info, index)->id, "volume") == 0 && rng.below(4) != 0) continue;
        inst.setParam(index, v);
    }
    const int action = rng.below(12);
    if (action < 4) {
        const int note = 24 + rng.below(84);
        inst.noteOn(note, 0.05f + 0.95f * rng.unit());
        notes.push_back(note);
    } else if (action < 6 && !notes.empty()) {
        const size_t k = (size_t)rng.below((int)notes.size());
        inst.noteOff(notes[k]);
        notes.erase(notes.begin() + (long)k);
    } else if (action == 6) {
        inst.setPitchBend(24.f * rng.bipolar());
    } else if (action == 7) {
        inst.setMod(rng.unit());
    } else if (action == 8) {
        inst.setTranspose(12.f * rng.bipolar());
    } else if (action == 9 && rng.below(8) == 0) {
        inst.allNotesOff();
        notes.clear();
    }
}

}  // namespace

TEST_CASE("registry finds, makes, and lists the built-in modules") {
    ModuleRegistry& reg = registry();
    REQUIRE(reg.find("nami.tide"));
    REQUIRE(reg.find("nami.cove"));
    CHECK(reg.find("nami.tide")->kind == ModuleKind::Synth);
    CHECK(reg.find("nami.cove")->kind == ModuleKind::Effect);
    CHECK(reg.find("nami.nothing") == nullptr);
    CHECK(reg.find(nullptr) == nullptr);
    CHECK(reg.find("") == nullptr);

    CHECK(reg.count(ModuleKind::Synth) >= 1);
    CHECK(reg.count(ModuleKind::Effect) >= 1);
    CHECK(reg.at(ModuleKind::Synth, 0) == reg.find("nami.tide"));
    CHECK(reg.at(ModuleKind::Effect, 0) == reg.find("nami.cove"));
    CHECK(reg.at(ModuleKind::Synth, reg.count(ModuleKind::Synth)) == nullptr);
    CHECK(reg.at(ModuleKind::Synth, -1) == nullptr);
    CHECK(reg.at(ModuleKind::Mod, 0) == reg.find("nami.buoy"));
    CHECK(reg.at(ModuleKind::Sequencer, 0) == nullptr);
    std::unique_ptr<Modulator> buoy(reg.makeModulator("nami.buoy"));
    REQUIRE(buoy);
    CHECK(&buoy->info() == reg.find("nami.buoy"));
    CHECK(reg.makeModulator("nami.tide") == nullptr);   // the wrong kind
    CHECK(reg.makeEffect("nami.buoy") == nullptr);
    CHECK(reg.makeInstrument("nami.buoy") == nullptr);

    std::unique_ptr<Instrument> tide(reg.makeInstrument("nami.tide"));
    std::unique_ptr<Effect> cove(reg.makeEffect("nami.cove"));
    REQUIRE(tide);
    REQUIRE(cove);
    CHECK(&tide->info() == reg.find("nami.tide"));
    CHECK(&cove->info() == reg.find("nami.cove"));
    // The wrong kind, or an unknown id, makes nothing.
    CHECK(reg.makeEffect("nami.tide") == nullptr);
    CHECK(reg.makeInstrument("nami.cove") == nullptr);
    CHECK(reg.makeInstrument("nami.nothing") == nullptr);
    CHECK(reg.makeEffect(nullptr) == nullptr);

    // Registering everything again adds nothing.
    ModuleRegistry twice;
    registerBuiltinModules(twice);
    const int synths = twice.count(ModuleKind::Synth), effects = twice.count(ModuleKind::Effect);
    registerBuiltinModules(twice);
    CHECK(twice.count(ModuleKind::Synth) == synths);
    CHECK(twice.count(ModuleKind::Effect) == effects);
}

TEST_CASE("every ModuleInfo is well formed") {
    std::set<std::string> ids;
    const ModuleKind kinds[] = {ModuleKind::Synth, ModuleKind::Drum, ModuleKind::Effect, ModuleKind::Mod, ModuleKind::Sequencer};
    int modules = 0;
    for (ModuleKind kind : kinds) {
        for (const ModuleInfo* m : modulesOf(kind)) {
            ++modules;
            REQUIRE(m->id);
            CAPTURE(m->id);
            CHECK(ids.insert(m->id).second);  // unique across the registry
            CHECK(std::strchr(m->id, '.') != nullptr);
            REQUIRE(m->name);
            CHECK(std::strlen(m->name) > 0);
            REQUIRE(m->blurb);
            CHECK(std::strlen(m->blurb) > 0);
            CHECK(std::strchr(m->blurb, '\n') == nullptr);
            CHECK(m->kind == kind);
            CHECK(m->pageCount >= 1);
            CHECK(m->pageCount <= kPagesPerModule);
            REQUIRE(m->pages);

            std::set<std::string> paramIds;
            int used = 0;
            for (int i = 0; i < kParamsPerModule; ++i) {
                const ParamInfo* p = paramAt(*m, i);
                if (!p) continue;
                ++used;
                CAPTURE(i);
                CAPTURE(p->id);
                CHECK(paramIds.insert(p->id).second);  // unique within the module
                REQUIRE(p->name);
                CHECK(std::strlen(p->name) > 0);
                REQUIRE(p->unit);
                CHECK(p->def >= 0.f);
                CHECK(p->def <= 1.f);
                if (p->curve == ParamCurve::Stepped) {
                    CHECK(p->steps >= 2);
                    // The default sits exactly on a step.
                    const float pos = p->def * (float)(p->steps - 1);
                    CHECK(std::fabs(pos - std::round(pos)) < 1e-4f);
                    CHECK(p->hi == (float)(p->steps - 1));
                    if (p->labels) {
                        // One label per step, none empty, none repeated.
                        std::set<std::string> labels;
                        for (int s = 0; s < p->steps; ++s) {
                            REQUIRE(p->labels[s]);
                            CHECK(std::strlen(p->labels[s]) > 0);
                            CHECK(labels.insert(p->labels[s]).second);
                        }
                        CHECK((int)labels.size() == p->steps);
                    }
                } else {
                    CHECK(p->steps == 0);
                    CHECK(p->labels == nullptr);
                    CHECK(p->lo != p->hi);
                    if (p->curve == ParamCurve::Exp) {
                        CHECK(p->lo > 0.f);
                        CHECK(p->hi > 0.f);
                    }
                }
            }
            CHECK(used >= 1);
            for (int page = 0; page < m->pageCount; ++page) {
                REQUIRE(m->pages[page].name);
                CHECK(std::strlen(m->pages[page].name) > 0);
            }
            // Synths keep the shared AMP page on page 1.
            if (kind == ModuleKind::Synth) {
                REQUIRE(m->pageCount >= 2);
                CHECK(std::strcmp(m->pages[0].name, "engine") == 0);
                CHECK(std::strcmp(m->pages[1].name, "amp") == 0);
                const char* expect[8] = {"attack", "decay", "sustain", "release", "mode", "glide", "velocity", "volume"};
                for (int k = 0; k < 8; ++k) {
                    const ParamInfo* p = paramAt(*m, 8 + k);
                    REQUIRE(p);
                    CHECK(std::strcmp(p->id, expect[k]) == 0);
                }
            }
        }
    }
    CHECK(modules >= 2);
}

TEST_CASE("the exported AMP page") {
    CHECK(std::strcmp(kAmpPage.name, "amp") == 0);
    CHECK(std::strcmp(kAmpPage.main[0].id, "attack") == 0);
    CHECK(std::strcmp(kAmpPage.main[3].id, "release") == 0);
    CHECK(kAmpPage.alt[0].curve == ParamCurve::Stepped);
    CHECK(kAmpPage.alt[0].steps == 3);
    CHECK(std::strcmp(kAmpPage.alt[0].labels[0], "poly") == 0);
    CHECK(std::strcmp(kAmpPage.alt[0].labels[1], "mono") == 0);
    CHECK(std::strcmp(kAmpPage.alt[0].labels[2], "legato") == 0);
    CHECK(kAmpAttack == 8);
    CHECK(kAmpRelease == 11);
    CHECK(kAmpMode == 12);
    CHECK(kAmpVolume == 15);
    // The default volume is 0 dB.
    char buf[32];
    formatParam(kAmpPage.alt[3], kAmpPage.alt[3].def, buf, sizeof buf);
    CHECK(std::string(buf) == "0 db");
}

TEST_CASE("defaultParams and formatParam") {
    for (ModuleKind kind : {ModuleKind::Synth, ModuleKind::Effect}) {
        for (const ModuleInfo* m : modulesOf(kind)) {
            CAPTURE(m->id);
            float defs[kParamsPerModule];
            for (float& d : defs) d = -7.f;
            defaultParams(*m, defs);
            for (int i = 0; i < kParamsPerModule; ++i) {
                const ParamInfo* p = paramAt(*m, i);
                CAPTURE(i);
                if (!p) {
                    CHECK(defs[i] == 0.f);
                    continue;
                }
                CHECK(defs[i] == p->def);
                // Every setting prints as something short, with its unit.
                for (float v : {0.f, 0.25f, 0.5f, 1.f, -3.f, 9.f}) {
                    char buf[48];
                    std::memset(buf, '#', sizeof buf);
                    formatParam(*p, v, buf, sizeof buf);
                    const std::string text(buf);
                    CHECK(!text.empty());
                    CHECK(text.size() < 24);
                    if (p->curve == ParamCurve::Stepped) {
                        if (p->labels) CHECK(text == p->labels[stepOf(clamp(v, 0.f, 1.f), p->steps)]);
                    } else if (p->unit[0]) {
                        CHECK(text.size() > std::strlen(p->unit));
                        CHECK(text.compare(text.size() - std::strlen(p->unit), std::string::npos, p->unit) == 0);
                    }
                }
                // Out-of-range values print as the ends of the range.
                char lo[48], under[48], hi[48], over[48];
                formatParam(*p, 0.f, lo, sizeof lo);
                formatParam(*p, -1.f, under, sizeof under);
                formatParam(*p, 1.f, hi, sizeof hi);
                formatParam(*p, 2.f, over, sizeof over);
                CHECK(std::string(lo) == under);
                CHECK(std::string(hi) == over);
                // A tiny buffer is filled safely.
                char tiny[4] = {'x', 'x', 'x', 'x'};
                formatParam(*p, 0.5f, tiny, sizeof tiny);
                CHECK(std::memchr(tiny, '\0', sizeof tiny) != nullptr);
                char none[1] = {'x'};
                formatParam(*p, 0.5f, none, 0);
                CHECK(none[0] == 'x');
            }
        }
    }

    // Known values.
    char buf[32];
    const ModuleInfo* tide = registry().find("nami.tide");
    formatParam(*paramAt(*tide, 1), 0.f, buf, sizeof buf);  // cutoff
    CHECK(std::string(buf) == "40.0 hz");
    formatParam(*paramAt(*tide, 1), 1.f, buf, sizeof buf);
    CHECK(std::string(buf) == "18000 hz");
    formatParam(*paramAt(*tide, 0), 0.5f, buf, sizeof buf);  // shape
    CHECK(std::string(buf) == "50 %");
    formatParam(*paramAt(*tide, kAmpMode), 0.5f, buf, sizeof buf);
    CHECK(std::string(buf) == "mono");
    formatParam(*paramAt(*tide, kAmpMode), 1.f, buf, sizeof buf);
    CHECK(std::string(buf) == "legato");
    formatParam(*paramAt(*tide, kAmpVolume), 0.f, buf, sizeof buf);
    CHECK(std::string(buf) == "-48 db");
    formatParam(*paramAt(*tide, kAmpVolume), 1.f, buf, sizeof buf);
    CHECK(std::string(buf) == "6 db");
    const ModuleInfo* cove = registry().find("nami.cove");
    formatParam(*paramAt(*cove, 0), 0.f, buf, sizeof buf);  // time
    CHECK(std::string(buf) == "20.0 ms");
    formatParam(*paramAt(*cove, 0), 1.f, buf, sizeof buf);
    CHECK(std::string(buf) == "1500 ms");
    formatParam(*paramAt(*cove, 4), 0.5f, buf, sizeof buf);  // sync
    CHECK(std::string(buf) == "1/8.");
    formatParam(*paramAt(*cove, 7), 1.f, buf, sizeof buf);  // hold
    CHECK(std::string(buf) == "on");
    // An unlabelled selector counts from one; a value that rounds to zero has no minus sign.
    const ParamInfo plain = selector("x", "x", 4, 0);
    formatParam(plain, 1.f, buf, sizeof buf);
    CHECK(std::string(buf) == "4");
    const ParamInfo pan = param("pan", "pan", 0.5f, -50.f, 50.f, "", ParamCurve::Linear, true);
    formatParam(pan, 0.498f, buf, sizeof buf);
    CHECK(std::string(buf) == "0");
}

TEST_CASE("instruments: defaults make sound, on both channels, and replace the buffer") {
    for (const ModuleInfo* m : instruments()) {
        CAPTURE(m->id);
        auto inst = makeInstrument(m);
        // Nothing played: silence, and the buffer's old contents are gone.
        Stereo quiet = render(*inst, 4800);
        CHECK(peak(quiet) == 0.f);

        // A drum module answers only to its pads (notes 36 to 51), so it gets its first pad.
        const int note = m->kind == ModuleKind::Drum ? 36 : 60;
        inst->noteOn(note, 0.8f);
        Stereo out = render(*inst, 24000);
        CHECK(allFinite(out));
        CHECK(peak(out.l) > 0.05f);
        CHECK(peak(out.r) > 0.05f);
        CHECK(peak(out) < 1.f);  // one note sits comfortably under full scale
        CHECK(rms(out.l, 12000, 24000) > 0.01);  // and it is still sounding half a second in
        std::printf("%s: one note at defaults peaks at %.3f, rms %.3f\n", m->id, (double)peak(out), rms(out.l, 12000, 24000));

        LiveState live;
        inst->publish(live);
        CHECK(live.voices == 1);
        CHECK(live.lastNote == note);
        CHECK(live.level > 0.f);
        CHECK(live.level <= 1.f);
    }
}

TEST_CASE("effects: defaults pass signal, and echoes and reverbs leave a tail") {
    for (const ModuleInfo* m : modulesOf(ModuleKind::Effect)) {
        CAPTURE(m->id);
        auto fx = makeEffect(m);
        // Silence in, silence out.
        Stereo quiet = silence(9600);
        process(*fx, quiet);
        CHECK(peak(quiet) == 0.f);

        // A 20 ms burst, then two seconds of nothing.
        Stereo io = silence(96000);
        Rng rng(7);
        for (int i = 0; i < 960; ++i) io.l[(size_t)i] = io.r[(size_t)i] = 0.7f * rng.bipolar();
        const Stereo dry = io;
        process(*fx, io);
        CHECK(allFinite(io));
        // The burst itself comes through...
        CHECK(rms(io.l, 0, 960) > 0.3 * rms(dry.l, 0, 960));
        CHECK(rms(io.r, 0, 960) > 0.3 * rms(dry.r, 0, 960));
        // ...and from an echo or a reverb something comes back after it has ended. A filter,
        // a chorus, or a lo-fi effect has no tail to speak of.
        const std::string id = m->id;
        if (id == "nami.cove" || id == "nami.grotto") CHECK(peak(io, 2400, 96000) > 0.02f);
        std::printf("%s: after a 20 ms burst the tail peaks at %.3f\n", m->id, (double)peak(io, 2400, 96000));

        LiveState live;
        fx->publish(live);
        CHECK(live.level >= 0.f);
        CHECK(live.level <= 1.f);
    }
}

TEST_CASE("instruments: finite and bounded under random parameter sweeps") {
    enableFlushToZero();
    for (const ModuleInfo* m : instruments()) {
        float worst = 0.f;
        bool finite = true;
        for (uint32_t seed = 1; seed <= 6; ++seed) {
            auto inst = makeInstrument(m);
            Rng rng(seed * 7919u);
            std::vector<int> notes;
            HostClock clock;
            for (int block = 0; block < 3000; ++block) {  // 4 seconds each
                if (block % 3 == 0) randomEvents(*inst, *m, rng, notes, seed % 2 == 0);
                float l[kBlock], r[kBlock];
                inst->render(l, r, kBlock, clock);
                for (int i = 0; i < kBlock; ++i) {
                    if (!std::isfinite(l[i]) || !std::isfinite(r[i])) finite = false;
                    worst = std::fmax(worst, std::fmax(std::fabs(l[i]), std::fabs(r[i])));
                }
                LiveState live;
                inst->publish(live);
                for (float v : live.v) finite = finite && std::isfinite(v);
                for (float v : live.scope) finite = finite && std::isfinite(v) && v >= -1.f && v <= 1.f;
                finite = finite && live.level >= 0.f && live.level <= 1.f && live.voices <= 64;
            }
        }
        std::printf("%s: worst |output| over random sweeps %.3f\n", m->id, (double)worst);
        CAPTURE(m->id);
        CHECK(finite);
        CHECK(worst > 0.01f);
        CHECK(worst < 4.f);
    }
}

TEST_CASE("instruments: finite and bounded with every value at 0 and at 1") {
    enableFlushToZero();
    for (const ModuleInfo* m : instruments()) {
        for (float setting : {0.f, 1.f}) {
            auto inst = makeInstrument(m);
            for (int i = 0; i < kParamsPerModule; ++i) inst->setParam(i, setting);
            Stereo out;
            // A chord, a bend, a run of fast notes, and a release.
            for (int note : {36, 48, 55, 60, 64, 67, 72, 84, 96, 108}) inst->noteOn(note, 1.f);
            out.append(render(*inst, 24000));
            inst->setPitchBend(setting > 0.5f ? 12.f : -12.f);
            inst->setMod(setting);
            out.append(render(*inst, 24000));
            for (int k = 0; k < 40; ++k) {
                inst->noteOn(30 + k * 2, 1.f);
                out.append(render(*inst, 600));
                inst->noteOff(30 + k * 2);
            }
            inst->allNotesOff();
            out.append(render(*inst, 48000));
            CAPTURE(m->id);
            CAPTURE(setting);
            CHECK(allFinite(out));
            std::printf("%s: all values at %.0f, worst |output| %.3f\n", m->id, (double)setting, (double)peak(out));
            CHECK(peak(out) < 4.f);
        }
    }
}

TEST_CASE("effects: finite and bounded under random parameter sweeps and at the extremes") {
    enableFlushToZero();
    for (const ModuleInfo* m : modulesOf(ModuleKind::Effect)) {
        float worst = 0.f;
        bool finite = true;
        for (uint32_t seed = 1; seed <= 6; ++seed) {
            auto fx = makeEffect(m);
            Rng rng(seed * 104729u);
            HostClock clock;
            for (int block = 0; block < 3000; ++block) {
                if (block % 3 == 0) {
                    const int changes = rng.below(4);
                    for (int c = 0; c < changes; ++c) {
                        float v = rng.unit();
                        if (seed % 2 == 0 && rng.below(3) == 0) v = rng.below(2) ? 1.f : 0.f;
                        fx->setParam(rng.below(kParamsPerModule), v);
                    }
                    if (rng.below(50) == 0) clock.bpm = 40.0 + 200.0 * rng.unit();
                }
                float l[kBlock], r[kBlock];
                const bool on = (block / 40) % 3 != 2;
                for (int i = 0; i < kBlock; ++i) {
                    l[i] = on ? rng.bipolar() : 0.f;
                    r[i] = on ? rng.bipolar() : 0.f;
                }
                fx->process(l, r, kBlock, clock);
                for (int i = 0; i < kBlock; ++i) {
                    if (!std::isfinite(l[i]) || !std::isfinite(r[i])) finite = false;
                    worst = std::fmax(worst, std::fmax(std::fabs(l[i]), std::fabs(r[i])));
                }
                LiveState live;
                fx->publish(live);
                for (float v : live.v) finite = finite && std::isfinite(v);
                for (float v : live.scope) finite = finite && std::isfinite(v) && v >= -1.f && v <= 1.f;
                finite = finite && live.level >= 0.f && live.level <= 1.f;
            }
        }
        std::printf("%s: worst |output| over random sweeps (input within +-1) %.3f\n", m->id, (double)worst);
        CAPTURE(m->id);
        CHECK(finite);
        CHECK(worst < 4.f);

        for (float setting : {0.f, 1.f}) {
            auto fx = makeEffect(m);
            for (int i = 0; i < kParamsPerModule; ++i) fx->setParam(i, setting);
            Stereo io = testSignal(48000 * 6, 99, 1.f);
            process(*fx, io);
            CAPTURE(setting);
            CHECK(allFinite(io));
            std::printf("%s: all values at %.0f, worst |output| %.3f\n", m->id, (double)setting, (double)peak(io));
            CHECK(peak(io) < 4.f);
        }
    }
}

TEST_CASE("instruments: two fresh instances given the same calls produce identical output") {
    for (const ModuleInfo* m : instruments()) {
        Stereo outs[2];
        for (int k = 0; k < 2; ++k) {
            auto inst = makeInstrument(m);
            Rng rng(4242);
            std::vector<int> notes;
            HostClock clock;
            for (int block = 0; block < 1500; ++block) {
                if (block % 4 == 0) randomEvents(*inst, *m, rng, notes, false);
                outs[k].append(render(*inst, kBlock, clock));
            }
        }
        CAPTURE(m->id);
        CHECK(peak(outs[0]) > 0.01f);
        CHECK(outs[0].sameAs(outs[1]));

        // reset() brings a used instance back to the same starting point.
        auto used = makeInstrument(m);
        auto fresh = makeInstrument(m);
        used->noteOn(50, 1.f);
        used->noteOn(57, 0.5f);
        render(*used, 9000);
        used->reset();
        used->noteOn(64, 0.7f);
        fresh->noteOn(64, 0.7f);
        CHECK(render(*used, 12000).sameAs(render(*fresh, 12000)));
    }
}

TEST_CASE("effects: two fresh instances given the same calls produce identical output") {
    for (const ModuleInfo* m : modulesOf(ModuleKind::Effect)) {
        Stereo outs[2];
        for (int k = 0; k < 2; ++k) {
            auto fx = makeEffect(m);
            Rng rng(1717);
            outs[k] = testSignal(96000, 5);
            HostClock clock;
            for (int at = 0; at < 96000; at += kBlock) {
                if ((at / kBlock) % 5 == 0) fx->setParam(rng.below(8), rng.unit());
                fx->process(&outs[k].l[(size_t)at], &outs[k].r[(size_t)at], kBlock, clock);
            }
        }
        CAPTURE(m->id);
        CHECK(outs[0].sameAs(outs[1]));

        auto used = makeEffect(m);
        auto fresh = makeEffect(m);
        Stereo warm = testSignal(30000, 3);
        process(*used, warm);
        used->reset();
        Stereo a = testSignal(30000, 8), b = a;
        process(*used, a);
        process(*fresh, b);
        CHECK(a.sameAs(b));
    }
}

TEST_CASE("synths: noteOff leads to silence within the release time plus a margin") {
    for (const ModuleInfo* m : modulesOf(ModuleKind::Synth)) {
        const ParamInfo* release = paramAt(*m, kAmpRelease);
        REQUIRE(release);
        for (float setting : {release->def, 0.f, 0.75f}) {
            auto inst = makeInstrument(m);
            inst->setParam(kAmpRelease, setting);
            const double releaseSec = shownValue(*release, setting) / 1000.0;
            for (int note : {40, 60, 64, 67, 90}) inst->noteOn(note, 1.f);
            Stereo held = render(*inst, 24000);
            CHECK(peak(held, 20000) > 0.01f);
            for (int note : {40, 60, 64, 67, 90}) inst->noteOff(note);
            const int tail = (int)(releaseSec * kSampleRate) + 2400;  // 50 ms of margin
            Stereo during = render(*inst, tail);
            Stereo after = render(*inst, 9600);
            CAPTURE(m->id);
            CAPTURE(releaseSec);
            CHECK(peak(during, 0, 480) > 0.001f);  // it does not just stop dead
            CHECK(peak(after) == 0.f);
            LiveState live;
            inst->publish(live);
            CHECK(live.voices == 0);
            CHECK(live.level == 0.f);
        }
    }
}

TEST_CASE("synths: allNotesOff leaves nothing stuck, and reset is silent at once") {
    for (const ModuleInfo* m : modulesOf(ModuleKind::Synth)) {
        const ParamInfo* release = paramAt(*m, kAmpRelease);
        const int tail = (int)(shownValue(*release, release->def) / 1000.0 * kSampleRate) + 2400;
        for (int mode = 0; mode < 3; ++mode) {
            auto inst = makeInstrument(m);
            inst->setParam(kAmpMode, (float)mode / 2.f);
            Rng rng(31);
            // Hammer it: more notes than voices, repeats, notes never released.
            for (int k = 0; k < 60; ++k) {
                inst->noteOn(30 + rng.below(70), 0.9f);
                render(*inst, 700);
                if (k % 3 == 0) inst->noteOff(30 + rng.below(70));
            }
            LiveState live;
            inst->publish(live);
            CAPTURE(m->id);
            CAPTURE(mode);
            CHECK(live.voices >= 1);
            inst->allNotesOff();
            render(*inst, tail);
            CHECK(peak(render(*inst, 9600)) == 0.f);
            inst->publish(live);
            CHECK(live.voices == 0);
            // And it plays again afterwards.
            inst->noteOn(60, 1.f);
            CHECK(peak(render(*inst, 4800)) > 0.01f);

            // reset(): not even one more sample.
            inst->noteOn(72, 1.f);
            render(*inst, 4800);
            inst->reset();
            CHECK(peak(render(*inst, 4800)) == 0.f);
            inst->publish(live);
            CHECK(live.voices == 0);
        }
    }
}

TEST_CASE("the output does not depend on how the stream is cut into calls") {
    // Events at fixed frames, some of them off the 16-frame control grid and off the block
    // grid; one pass in 64-frame blocks split only at the events, the others in calls of
    // random length from 1 to 64 frames. All must match bit for bit.
    const int total = 48000;
    for (const ModuleInfo* m : instruments()) {
        Stereo outs[4];
        for (int pass = 0; pass < 4; ++pass) {
            auto inst = makeInstrument(m);
            Rng events(555), cuts(1000u + (uint32_t)pass);
            std::vector<int> notes;
            HostClock clock;
            outs[pass] = silence(total);
            int at = 0, nextEvent = 0;
            while (at < total) {
                if (at == nextEvent) {
                    randomEvents(*inst, *m, events, notes, false);
                    nextEvent = at + 100 + events.below(900);  // any frame at all
                }
                int n = pass == 0 ? kBlock : 1 + cuts.below(kBlock);
                if (pass == 1) n = 1 + cuts.below(7);  // tiny calls
                if (n > nextEvent - at) n = nextEvent - at;
                if (n > total - at) n = total - at;
                inst->render(&outs[pass].l[(size_t)at], &outs[pass].r[(size_t)at], n, clock);
                at += n;
            }
        }
        CAPTURE(m->id);
        CHECK(peak(outs[0]) > 0.01f);
        CHECK(outs[0].sameAs(outs[1]));
        CHECK(outs[0].sameAs(outs[2]));
        CHECK(outs[0].sameAs(outs[3]));
    }
    for (const ModuleInfo* m : modulesOf(ModuleKind::Effect)) {
        Stereo outs[4];
        for (int pass = 0; pass < 4; ++pass) {
            auto fx = makeEffect(m);
            Rng events(777), cuts(2000u + (uint32_t)pass);
            HostClock clock;
            outs[pass] = testSignal(total, 12);
            int at = 0, nextEvent = 0;
            while (at < total) {
                if (at == nextEvent) {
                    fx->setParam(events.below(8), events.unit());
                    nextEvent = at + 100 + events.below(900);
                }
                int n = pass == 0 ? kBlock : 1 + cuts.below(kBlock);
                if (pass == 1) n = 1 + cuts.below(7);
                if (n > nextEvent - at) n = nextEvent - at;
                if (n > total - at) n = total - at;
                fx->process(&outs[pass].l[(size_t)at], &outs[pass].r[(size_t)at], n, clock);
                at += n;
            }
        }
        CAPTURE(m->id);
        CHECK(outs[0].sameAs(outs[1]));
        CHECK(outs[0].sameAs(outs[2]));
        CHECK(outs[0].sameAs(outs[3]));
    }
}
