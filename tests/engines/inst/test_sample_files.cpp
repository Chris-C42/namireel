// SPDX-License-Identifier: GPL-3.0-or-later
// Which WAV files the sample library reads (wave 6): integer PCM of 8, 16, 24, and 32 bits and
// float of 32 and 64, mono and stereo, at their own rates; more than two channels is skipped;
// a kit folder takes its first sixteen readable files; a new sample written by the app reads
// back the same.
#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "doctest.h"
#include "dr_wav.h"
#include "engines/inst/sample_library.h"
#include "inst_test_util.h"

using namespace nr;
using namespace nrtest;

namespace {

struct TempFolder {
    std::string path;
    TempFolder() {
        char tmpl[] = "/tmp/nr_samples_XXXXXX";
        const char* p = mkdtemp(tmpl);
        path = p ? p : "/tmp/nr_samples_fallback";
    }
    ~TempFolder() {
        const std::string cmd = "rm -rf '" + path + "'";
        if (std::system(cmd.c_str()) != 0) {
        }
    }
};

// Writes a 440 Hz sine at half scale in the given encoding.
bool writeWav(const std::string& path, int channels, int rate, int bits, bool isFloat, int frames) {
    drwav_data_format fmt;
    fmt.container = drwav_container_riff;
    fmt.format = isFloat ? DR_WAVE_FORMAT_IEEE_FLOAT : DR_WAVE_FORMAT_PCM;
    fmt.channels = (drwav_uint32)channels;
    fmt.sampleRate = (drwav_uint32)rate;
    fmt.bitsPerSample = (drwav_uint32)bits;
    drwav wav;
    if (!drwav_init_file_write(&wav, path.c_str(), &fmt, nullptr)) return false;
    std::vector<unsigned char> buf((size_t)frames * (size_t)channels * (size_t)(bits / 8));
    for (int i = 0; i < frames; ++i) {
        const double x = 0.5 * std::sin(6.283185307179586 * 440.0 * i / rate);
        for (int c = 0; c < channels; ++c) {
            unsigned char* p = &buf[((size_t)i * (size_t)channels + (size_t)c) * (size_t)(bits / 8)];
            if (isFloat && bits == 32) {
                const float f = (float)x;
                std::memcpy(p, &f, 4);
            } else if (isFloat) {
                std::memcpy(p, &x, 8);
            } else if (bits == 8) {
                p[0] = (unsigned char)(128 + (int)std::lround(x * 127.0));
            } else {
                const long long v = std::llround(x * double((1ll << (bits - 1)) - 1));
                for (int b = 0; b < bits / 8; ++b) p[b] = (unsigned char)((v >> (8 * b)) & 0xff);
            }
        }
    }
    const drwav_uint64 wrote = drwav_write_pcm_frames(&wav, (drwav_uint64)frames, buf.data());
    drwav_uninit(&wav);
    return wrote == (drwav_uint64)frames;
}

}  // namespace

TEST_CASE("sample files: integer and float WAVs of every common depth load; more than two channels is skipped") {
    TempFolder dir;
    struct Case {
        const char* name;
        int channels, rate, bits;
        bool isFloat;
    };
    const Case cases[] = {
        {"a-8bit", 1, 22050, 8, false},   {"b-16bit", 2, 44100, 16, false}, {"c-24bit", 1, 48000, 24, false},
        {"d-32bit", 2, 96000, 32, false}, {"e-float", 1, 48000, 32, true},  {"f-double", 2, 32000, 64, true},
    };
    for (const Case& c : cases) REQUIRE(writeWav(dir.path + "/" + c.name + ".wav", c.channels, c.rate, c.bits, c.isFloat, 4000));
    REQUIRE(writeWav(dir.path + "/g-quad.wav", 4, 48000, 16, false, 4000));
    for (const Case& c : cases) {
        CAPTURE(c.name);
        SampleData s;
        REQUIRE(readSampleFile(dir.path + "/" + c.name + ".wav", s));
        CHECK(s.channels == c.channels);
        CHECK(s.sampleRate == c.rate);
        CHECK(s.frameCount() == 4000);
        float peak = 0.f;
        for (float x : s.frames) peak = std::fmax(peak, std::fabs(x));
        CHECK(peak == doctest::Approx(0.5f).epsilon(c.bits == 8 ? 0.03 : 0.002));
    }
    SampleData quad;
    CHECK_FALSE(readSampleFile(dir.path + "/g-quad.wav", quad));
}

TEST_CASE("sample files: a sample the app writes reads back the same, and a kit folder takes its first sixteen") {
    TempFolder dir;
    std::vector<int16_t> pcm(3000);
    for (size_t i = 0; i < pcm.size(); ++i) pcm[i] = int16_t((int(i) * 37) % 20000 - 10000);
    REQUIRE(writeSampleFile(dir.path + "/mine.wav", pcm.data(), 3000, 1, 48000));
    SampleData back;
    REQUIRE(readSampleFile(dir.path + "/mine.wav", back));
    REQUIRE(back.frameCount() == 3000);
    for (size_t i = 0; i < pcm.size(); ++i) REQUIRE(back.frames[i] == float(pcm[i]) / 32768.f);

    // A kit of eighteen files, two of them broken: the first sixteen that read, in name order.
    const std::string kit = dir.path + "/drum shed";
    REQUIRE(std::system(("mkdir -p '" + kit + "'").c_str()) == 0);
    for (int i = 1; i <= 18; ++i) {
        char name[64];
        std::snprintf(name, sizeof name, "%s/%02d-hit.wav", kit.c_str(), i);
        if (i == 3 || i == 7) {
            FILE* f = std::fopen(name, "wb");
            REQUIRE(f);
            std::fputs("not audio", f);
            std::fclose(f);
        } else {
            REQUIRE(writeWav(name, 1, 48000, 16, false, 500));
        }
    }
    // A library of its own, so the shared one the other tests use is left alone.
    SampleLibrary lib;
    CHECK(lib.loadFolder(dir.path) == 1);   // mine.wav; the kit folder is not a loose sample
    CHECK(lib.loadKits(dir.path, false) == 1);
    REQUIRE(lib.kits().size() == 1);
    const KitFolder& k = lib.kits()[0];
    CHECK(k.name == "drum shed");
    CHECK(k.count == 16);
    CHECK(lib.name(k.at(0)) == "drum shed/01-hit");
    CHECK(lib.name(k.at(2)) == "drum shed/04-hit");   // 03 could not be read
    CHECK(lib.name(k.at(15)) == "drum shed/18-hit");
    CHECK(lib.at(k.at(0))->name == "drum shed/01-hit");   // the name it was added under
    CHECK(lib.skipped() == 2);
    CHECK(lib.looseAt(0) == 0);
    CHECK(lib.looseAt(1) == -1);   // a kit's file is never a slot
    CHECK(std::string(sampleShortName("drum shed/04-hit")) == "hit");
    CHECK(std::string(sampleShortName("01-tine")) == "tine");
}
