// SPDX-License-Identifier: GPL-3.0-or-later
// Sweeps to listen to: with NR_FX_WAVS set to a folder, wave 9's effects are rendered over plain
// phrases (a lead, a bass, a drum loop, a pad) with one control swept from one end to the other
// over eight seconds, each as a 32-bit float WAV. Without the variable this does nothing.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "doctest.h"
#include "dsp/denormal.h"
#include "engines/poly_synth.h"
#include "fx_test_util.h"

using namespace nr;
using namespace nrtest;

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

struct Ev {
    int frame, note;
    bool on;
};

enum Phrase { kLead, kBass, kDrums, kPad };

// Eight seconds of a phrase at 120 bpm.
std::vector<Ev> phrase(Phrase p) {
    std::vector<Ev> ev;
    auto note = [&ev](double at, double len, int n) {
        ev.push_back({int(at * kSampleRate), n, true});
        ev.push_back({int((at + len) * kSampleRate), n, false});
    };
    if (p == kLead) {
        const int tune[16] = {60, 64, 67, 72, 71, 67, 64, 62, 60, 62, 64, 67, 69, 67, 64, 60};
        for (int bar = 0; bar < 4; ++bar)
            for (int i = 0; i < 8; ++i) note(2.0 * bar + 0.25 * i, 0.22, tune[(bar * 8 + i) % 16]);
    } else if (p == kBass) {
        const int line[8] = {36, 36, 43, 36, 41, 41, 43, 34};
        for (int i = 0; i < 32; ++i) note(0.25 * i, 0.2, line[i % 8]);
    } else if (p == kDrums) {
        for (int i = 0; i < 64; ++i) {
            const double at = 0.125 * i;
            if (i % 8 == 0 || i % 8 == 5) note(at, 0.05, 36);   // kick
            if (i % 8 == 4) note(at, 0.05, 38);                 // snare
            if (i % 2 == 0) note(at, 0.05, 42);                 // hat
        }
    } else {
        const int chords[4][3] = {{48, 55, 64}, {45, 52, 60}, {41, 48, 57}, {43, 50, 59}};
        for (int c = 0; c < 4; ++c)
            for (int k = 0; k < 3; ++k) note(2.0 * c, 1.9, chords[c][k]);
    }
    return ev;
}

void writeWav(const std::string& path, const Stereo& s) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    const uint32_t frames = (uint32_t)s.frames(), bytes = frames * 8u;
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
        std::fwrite(&s.l[i], 4, 1, f);
        std::fwrite(&s.r[i], 4, 1, f);
    }
    std::fclose(f);
}

struct Sweep {
    const char* file;
    Phrase phrase;
    const char* effect;
    std::vector<std::pair<int, float>> set;   // fixed settings over the defaults
    int param;                                // the one swept, from `from` to `to`
    float from, to;
};

// The phrase's instrument: Tide for the lead, the bass, and the pad (with a slow attack and
// release), Shingle for the drums.
Stereo render(const Sweep& sw) {
    const bool drums = sw.phrase == kDrums;
    std::unique_ptr<Instrument> inst(registry().makeInstrument(drums ? "nami.shingle" : "nami.tide"));
    REQUIRE(inst);
    inst->prepare(kSampleRate);
    float defs[kParamsPerModule];
    defaultParams(inst->info(), defs);
    for (int i = 0; i < kParamsPerModule; ++i) inst->setParam(i, defs[i]);
    if (sw.phrase == kPad) {
        inst->setParam(kAmpAttack, 0.6f);
        inst->setParam(kAmpRelease, 0.75f);
    }
    std::unique_ptr<Effect> fx(registry().makeEffect(sw.effect));
    REQUIRE(fx);
    fx->prepare(kSampleRate);
    defaultParams(fx->info(), defs);
    for (int i = 0; i < kParamsPerModule; ++i) fx->setParam(i, defs[i]);
    for (const auto& s : sw.set) fx->setParam(s.first, s.second);
    const int frames = 9 * kSampleRate, sweepFrames = 8 * kSampleRate;
    Stereo out = silence(frames);
    const std::vector<Ev> ev = phrase(sw.phrase);
    size_t next = 0;
    HostClock clock;
    for (int at = 0; at < frames; at += kBlock) {
        while (next < ev.size() && ev[next].frame < at + kBlock) {
            if (ev[next].on) inst->noteOn(ev[next].note, 0.8f);
            else inst->noteOff(ev[next].note);
            ++next;
        }
        const float u = at < sweepFrames ? (float)at / (float)sweepFrames : 1.f;
        fx->setParam(sw.param, sw.from + (sw.to - sw.from) * u);
        inst->render(&out.l[(size_t)at], &out.r[(size_t)at], kBlock, clock);
        fx->process(&out.l[(size_t)at], &out.r[(size_t)at], kBlock, clock);
        clock.beat += (double)kBlock / kSampleRate * clock.bpm / 60.0;
    }
    return out;
}

}  // namespace

TEST_CASE("fx listening sweeps (NR_FX_WAVS)") {
    const char* dir = std::getenv("NR_FX_WAVS");
    if (!dir) return;
    enableFlushToZero();
    const Sweep sweeps[] = {
        // Breaker: drive from the bottom to the top for each kind, on a lead; then the others.
        {"breaker-warm-drive-lead", kLead, "nami.breaker", {{4, 0.f}}, 0, 0.f, 1.f},
        {"breaker-crunch-drive-lead", kLead, "nami.breaker", {{4, 1.f / 3.f}}, 0, 0.f, 1.f},
        {"breaker-fuzz-drive-lead", kLead, "nami.breaker", {{4, 2.f / 3.f}}, 0, 0.f, 1.f},
        {"breaker-fold-drive-lead", kLead, "nami.breaker", {{4, 1.f}}, 0, 0.f, 1.f},
        {"breaker-crunch-drive-drums", kDrums, "nami.breaker", {{4, 1.f / 3.f}}, 0, 0.f, 1.f},
        {"breaker-warm-drive-bass", kBass, "nami.breaker", {{4, 0.f}}, 0, 0.f, 1.f},
        {"breaker-fuzz-tight-bass", kBass, "nami.breaker", {{4, 2.f / 3.f}, {0, 0.6f}}, 5, 0.f, 1.f},
        {"breaker-crunch-tone-lead", kLead, "nami.breaker", {{4, 1.f / 3.f}, {0, 0.6f}}, 1, 0.f, 1.f},
        {"breaker-crunch-cabinet-lead", kLead, "nami.breaker", {{4, 1.f / 3.f}, {0, 0.6f}}, 2, 0.f, 1.f},
        {"breaker-crunch-size-lead", kLead, "nami.breaker", {{4, 1.f / 3.f}, {0, 0.6f}, {2, 1.f}}, 6, 0.f, 1.f},
        {"breaker-fuzz-bias-lead", kLead, "nami.breaker", {{4, 2.f / 3.f}, {0, 0.5f}}, 7, 0.f, 1.f},
        {"breaker-warm-mix-drums", kDrums, "nami.breaker", {{4, 0.f}, {0, 0.8f}}, 3, 0.f, 1.f},
        // Spindrift: each control in turn, on the phrase it is meant for.
        {"spindrift-shimmer-pad", kPad, "nami.spindrift", {}, 2, 0.f, 1.f},
        {"spindrift-mix-pad", kPad, "nami.spindrift", {}, 3, 0.f, 1.f},
        {"spindrift-interval-lead", kLead, "nami.spindrift", {{2, 0.f}, {3, 0.5f}}, 0, 0.f, 1.f},
        {"spindrift-detune-lead", kLead, "nami.spindrift", {{2, 0.f}, {0, 4.f / 11.f}, {3, 0.5f}}, 1, 0.f, 1.f},
        {"spindrift-detune-bass", kBass, "nami.spindrift", {{2, 0.f}, {0, 4.f / 11.f}, {3, 0.5f}}, 1, 0.f, 1.f},
        {"spindrift-fifth-rise-pad", kPad, "nami.spindrift", {{0, 8.f / 11.f}, {2, 0.9f}, {3, 0.5f}}, 6, 0.f, 1.f},
        {"spindrift-octave-down-pad", kPad, "nami.spindrift", {{0, 1.f / 11.f}, {3, 0.5f}}, 2, 0.f, 1.f},
        {"spindrift-shimmer-drums", kDrums, "nami.spindrift", {{3, 0.4f}}, 2, 0.f, 1.f},
    };
    for (const Sweep& sw : sweeps) {
        if (!registry().find(sw.effect)) continue;
        CAPTURE(sw.file);
        const Stereo s = render(sw);
        CHECK(allFinite(s));
        const std::string path = std::string(dir) + "/" + sw.file + ".wav";
        writeWav(path, s);
        std::printf("[listen] %-30s peak %.3f, rms %.4f -> %s\n", sw.file, (double)peak(s), rms(s.l, 0, s.frames()), path.c_str());
    }
}
