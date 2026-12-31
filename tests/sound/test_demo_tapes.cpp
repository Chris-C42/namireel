// SPDX-License-Identifier: GPL-3.0-or-later
// The demo tapes a new Brick's card carries (packaging/demo-tapes/, made by
// tools/make_demo_tapes.cpp; the test "demo_tapes" checks they are what it makes now).
//
// Each tape loads with no warning and is valid; saving it again gives the very file it came
// from; it uses only modules this build has, shipped patches by their names, and samples the
// app ships; and its export (the mix, as "export mix" writes it) peaks below -1 dBFS and
// sounds as it did: a later change to an engine, an effect, a machine, or a patch that alters
// how a demo tape sounds changes a hash here. The hashes are those of the Linux x86-64 build
// the tests run on; elsewhere they are only printed, as in tests/audio/test_machine_golden.cpp.
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <unistd.h>

#include "doctest.h"

#include "app/bench.h"
#include "app/export.h"
#include "engines/inst/sample_library.h"
#include "engines/registry.h"
#include "harness.h"
#include "model/document.h"
#include "model/edit.h"
#include "model/fs.h"
#include "model/project_io.h"
#include "ui/sound/patch.h"

using namespace nr;
using namespace nrtest;

namespace {

struct DemoTape {
    const char* name;
    int tracks;            // tracks 1 to this hold clips; the rest are empty
    uint64_t exportHash;   // FNV-1a of the exported WAV file, Linux x86-64
};

const DemoTape kTapes[] = {
    {"driftwood radio", 4, 0xd8d1f74da6fad46bull},
    {"pier arcade", 5, 0x9b026ef20b5ce212ull},
};

std::string tapeDir(const char* name) { return fs::join(NR_DEMO_TAPES_DIR, name); }

// The samplers' library as the app fills it from what it ships (app_core.cpp, loadSamples).
void shippedSamples() {
    SampleLibrary& lib = sampleLibrary();
    lib.clear();
    const std::string samples = fs::join(NR_ASSET_DIR, "samples");
    lib.loadFolder(samples, true);
    lib.loadUnslotted(fs::join(NR_ASSET_DIR, "textures"), true);
    lib.loadKits(samples, true);
}

const ModuleRegistry& registry() {
    static ModuleRegistry r;
    static bool made = false;
    if (!made) {
        registerBuiltinModules(r);
        made = true;
    }
    return r;
}

uint64_t fnv(const std::string& bytes) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : bytes) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

void checkModule(const ModuleState& ms, const char* what) {
    CAPTURE(what);
    if (ms.id.empty()) return;
    CHECK_MESSAGE(registry().find(ms.id.c_str()) != nullptr, ms.id);
    if (ms.kit) {
        for (const KitPad& pad : ms.kit->pads) {
            if (pad.sample.empty()) continue;
            CHECK_MESSAGE(sampleLibrary().find(pad.sample) >= 0, pad.sample);
        }
    }
}

}  // namespace

TEST_CASE("demo tapes: each loads with no warning and saves back to the same file") {
    shippedSamples();
    PatchLibrary patches;
    patches.scan(fs::join(NR_ASSET_DIR, "patches"), std::string(), &registry());
    for (const DemoTape& demo : kTapes) {
        CAPTURE(demo.name);
        const std::string dir = tapeDir(demo.name);
        std::string text;
        REQUIRE(fs::readFile(fs::join(dir, kProjectFileName), &text));

        Document doc;
        std::string error, warnings;
        REQUIRE_MESSAGE(loadProject(dir, doc, &error, &warnings), error);
        CHECK_MESSAGE(warnings.empty(), warnings);
        std::string why;
        CHECK_MESSAGE(validate(doc.arrangement(), &why), why);
        CHECK(projectToJson(doc.project()) == text);

        const Project& p = doc.project();
        CHECK(p.name == demo.name);
        const Arrangement& a = *p.arrangement;
        CHECK_FALSE(a.loop);
        CHECK(a.markers.size() >= 4);
        CHECK(usedTakes(a).empty());   // notes and patterns only: nothing printed
        const double seconds = double(contentEndFrames(a)) / double(kSampleRate);
        CHECK(seconds >= 45.0);
        CHECK(seconds <= 90.0);
        for (int t = 0; t < kTracks; ++t) {
            CAPTURE(t);
            const TrackLane& lane = *a.tracks[size_t(t)];
            // Drums, bass, chords, the tune (and in one, a kick); the other tracks are left empty.
            CHECK(lane.clips.empty() == (t >= demo.tracks));
            CHECK(lane.regions.empty());
            const Sound& s = p.sounds[size_t(t)];
            checkModule(s.instrument, "instrument");
            checkModule(s.fx[0], "fx 1");
            checkModule(s.fx[1], "fx 2");
            checkModule(s.mod, "mod");
            // A named sound is a shipped patch, loaded as it is.
            if (!s.name.empty()) {
                bool found = false;
                for (int i = 0; i < patches.count() && !found; ++i) {
                    const Patch& patch = patches.at(i).patch;
                    if (patch.name != s.name) continue;
                    Sound fresh = s;
                    REQUIRE(applyPatch(patch, registry(), &fresh));
                    found = sameSound(fresh, s);
                }
                CHECK_MESSAGE(found, s.name);
            }
        }
    }
    sampleLibrary().clear();   // as the other tests expect to find it
}

TEST_CASE("demo tapes: the export peaks below -1 dBFS and sounds as it did") {
    shippedSamples();
    TempDir out;
    for (const DemoTape& demo : kTapes) {
        CAPTURE(demo.name);
        Document doc;
        std::string error, warnings;
        REQUIRE(loadProject(tapeDir(demo.name), doc, &error, &warnings));
        // As "export mix" plans it (app/app_render.cpp): the whole song straight through, then
        // on until what rings has died away.
        TapeExport::Plan plan;
        plan.project = doc.project();
        auto straight = std::make_shared<Arrangement>(doc.arrangement());
        straight->loop = false;
        plan.project.arrangement = straight;
        plan.folder = out.path;
        plan.name = demo.name;
        plan.from = 0;
        plan.to = contentEndFrames(doc.arrangement());
        plan.tail = true;
        TapeExport job(plan, doc.takes(), registry());
        while (job.step(kSampleRate)) {
        }
        REQUIRE_MESSAGE(job.ok(), job.error());

        std::string bytes;
        REQUIRE(fs::readFile(job.files().front(), &bytes));
        REQUIRE(bytes.size() > 44);
        const size_t samples = (bytes.size() - 44) / 2;
        int peak = 0, clipped = 0;
        double sum = 0.0;
        for (size_t i = 0; i < samples; ++i) {
            const int v = int(int16_t(uint16_t((unsigned char)bytes[44 + 2 * i]) | uint16_t((unsigned char)bytes[45 + 2 * i]) << 8));
            const int a = v < 0 ? -v : v;
            if (a > peak) peak = a;
            if (a >= 32767) ++clipped;
            sum += double(v) * double(v);
        }
        const double peakDb = 20.0 * std::log10(double(peak) / 32768.0);
        const double rmsDb = 10.0 * std::log10(sum / double(samples) / (32768.0 * 32768.0));
        const uint64_t hash = fnv(bytes);
        std::printf("[demo] %-16s %.1f s, peak %.2f dBFS, RMS %.2f dBFS, export %016" PRIx64 "\n", demo.name,
                    double(job.frames()) / double(kSampleRate), peakDb, rmsDb, hash);
        CHECK(clipped == 0);
        CHECK(peakDb < -1.0);
        CHECK(rmsDb > -24.0);   // about as loud as the quick start's song, never near silent
#if defined(__x86_64__) && defined(__linux__)
        CHECK_MESSAGE(hash == demo.exportHash, "the demo tape sounds different: if that was meant, take the new hash");
#endif
    }
    sampleLibrary().clear();
}

TEST_CASE("demo tapes: the benchmark plays a tape's sample kit, as the app does") {
    // driftwood radio with only its drums heard: the sample kit (Flotsam with a shipped kit
    // folder). Before wave 10 "namireel --bench" left the kit folders out and the pads silent.
    shippedSamples();
    TempDir dir;
    const std::string tape = fs::join(dir.path, "drums");
    {
        Document doc;
        std::string error, warnings;
        REQUIRE(loadProject(tapeDir("driftwood radio"), doc, &error, &warnings));
        for (int t = 1; t < kTracks; ++t) {
            Strip s = doc.project().strips[size_t(t)];
            s.mute = true;
            doc.setStrip(t, s);
        }
        REQUIRE(saveProject(tape, doc, &error));
    }
    sampleLibrary().clear();   // as a program that has just started

    // The benchmark prints its figures; catch them in a file.
    const std::string log = fs::join(dir.path, "bench.txt");
    std::fflush(stdout);
    const int saved = dup(1);
    REQUIRE(saved >= 0);
    std::FILE* f = std::fopen(log.c_str(), "w");
    REQUIRE(f != nullptr);
    dup2(fileno(f), 1);
    AppConfig config;
    config.assetDir = NR_ASSET_DIR;
    const int status = runBench(config, {tape, "--seconds", "9", "--threads", "1"});
    std::fflush(stdout);
    dup2(saved, 1);
    close(saved);
    std::fclose(f);
    sampleLibrary().clear();
    REQUIRE(status == 0);

    std::string text;
    REQUIRE(fs::readFile(log, &text));
    const size_t at = text.find("bench: output: peak ");
    REQUIRE(at != std::string::npos);
    const double peak = std::atof(text.c_str() + at + std::strlen("bench: output: peak "));
    CAPTURE(text);
    CHECK(peak > 0.05);   // the intro's shaker and kick from bar 3 (5.9 s); silent pads gave 0.001
}
