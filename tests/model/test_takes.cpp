// SPDX-License-Identifier: GPL-3.0-or-later
// The take store: ids, float conversion, WAV files, and which files a save keeps.
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>
#include <string>
#include <vector>

#include "doctest.h"

#include "dr_wav.h"

#include "helpers.h"
#include "model/fs.h"
#include "model/take_files.h"
#include "model/takes.h"

// The threaded test needs a C library with threads built in, which the build distro has; the
// test target is not linked against a separate thread library.
#if defined(__linux__) && defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 34))
#define NR_TEST_THREADS 1
#include <thread>
#endif

using namespace nr;
using namespace nrtest;

namespace {

// A take whose samples are a recognisable pattern.
std::vector<int16_t> pattern(int frames, int seed) {
    std::vector<int16_t> pcm(size_t(frames) * 2);
    for (int i = 0; i < frames; ++i) {
        pcm[size_t(i) * 2] = int16_t((i * 37 + seed * 1000) % 30000 - 15000);
        pcm[size_t(i) * 2 + 1] = int16_t(-((i * 91 + seed * 777) % 30000 - 15000));
    }
    return pcm;
}

std::vector<std::string> takeFiles(const std::string& dir) {
    std::vector<std::string> names;
    fs::listDir(takesDir(dir), &names);
    return names;
}

void writeText(const std::string& path, const std::string& text) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    REQUIRE(f != nullptr);
    std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
}

using Names = std::vector<std::string>;

}  // namespace

TEST_CASE("takes: adding and finding") {
    TakeStore store;
    CHECK(store.ids().empty());
    CHECK(store.get(1) == nullptr);
    CHECK_FALSE(store.contains(1));

    const TakeId a = store.add(pattern(100, 1));
    const TakeId b = store.add(pattern(50, 2));
    CHECK(a == 1);
    CHECK(b == 2);
    CHECK(store.ids() == std::vector<TakeId>{1, 2});
    CHECK(store.contains(a));
    CHECK_FALSE(store.contains(0));
    CHECK_FALSE(store.contains(3));

    const TakePtr take = store.get(a);
    REQUIRE(take != nullptr);
    CHECK(take->id == a);
    CHECK(take->frames() == 100);
    CHECK(take->pcm == pattern(100, 1));
    CHECK(store.get(b)->frames() == 50);

    // An odd number of samples is padded to whole frames.
    const TakeId odd = store.add(std::vector<int16_t>{1, 2, 3});
    CHECK(store.get(odd)->frames() == 2);
    CHECK(store.get(odd)->pcm == std::vector<int16_t>{1, 2, 3, 0});
    // An empty take is allowed.
    const TakeId empty = store.add(std::vector<int16_t>());
    CHECK(store.get(empty)->frames() == 0);

    // A take stays alive for whoever holds it, even after the store is cleared.
    store.clear();
    CHECK(store.ids().empty());
    CHECK(store.get(a) == nullptr);
    CHECK(take->frames() == 100);
    CHECK(store.add(pattern(1, 1)) == 1);   // numbering starts again
}

TEST_CASE("takes: addFloat converts to 16 bits with dither and clips") {
    TakeStore store;
    const int n = 2000;
    std::vector<float> left(2000, 0.f), right(2000, 0.f);
    for (int i = 0; i < n; ++i) {
        left[size_t(i)] = 0.5f * std::sin(float(i) * 0.05f);
        right[size_t(i)] = 0.f;
    }
    const TakePtr take = store.get(store.addFloat(left.data(), right.data(), n));
    REQUIRE(take != nullptr);
    REQUIRE(take->frames() == n);
    double sum = 0;
    for (int i = 0; i < n; ++i) {
        // Within one and a half steps of the exact value: one step of dither, half of rounding.
        CHECK(std::fabs(double(take->pcm[size_t(i) * 2]) - double(left[size_t(i)]) * 32767.0) <= 1.51);
        CHECK(std::abs(int(take->pcm[size_t(i) * 2 + 1])) <= 1);   // silence is only dither
        sum += take->pcm[size_t(i) * 2 + 1];
    }
    CHECK(std::fabs(sum / n) < 0.2);   // and the dither has no offset to speak of

    // Full scale and beyond: clipped, never wrapped round.
    const float loud[6] = {1.f, -1.f, 4.f, -4.f, 1e30f, -1e30f};
    const TakePtr clipped = store.get(store.addFloat(loud, loud, 6));
    CHECK(clipped->pcm[0] >= 32766);
    CHECK(clipped->pcm[2] <= -32766);
    CHECK(clipped->pcm[4] == 32767);
    CHECK(clipped->pcm[6] == -32768);
    CHECK(clipped->pcm[8] == 32767);
    CHECK(clipped->pcm[10] == -32768);

    // Not-a-number and infinities do not get through as garbage.
    const float bad[3] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                          -std::numeric_limits<float>::infinity()};
    const TakePtr mended = store.get(store.addFloat(bad, bad, 3));
    CHECK(std::abs(int(mended->pcm[0])) <= 1);
    CHECK(mended->pcm[2] == 32767);
    CHECK(mended->pcm[4] == -32768);

    // The same input always gives the same take.
    const TakePtr again = store.get(store.addFloat(left.data(), right.data(), n));
    CHECK(again->pcm == take->pcm);

    // Nothing to read from: an empty take, not a crash.
    CHECK(store.get(store.addFloat(nullptr, nullptr, 100))->frames() == 0);
    CHECK(store.get(store.addFloat(left.data(), right.data(), -5))->frames() == 0);
    CHECK(store.get(store.addFloat(left.data(), right.data(), 0))->frames() == 0);
}

TEST_CASE("takes: file names") {
    CHECK(takeFileName(1) == "000001.wav");
    CHECK(takeFileName(123456) == "123456.wav");
    CHECK(takeFileName(1234567) == "1234567.wav");
    CHECK(takesDir("/x/y") == "/x/y/takes");

    TakeId id = 0;
    CHECK(parseTakeFileName("000001.wav", &id));
    CHECK(id == 1);
    CHECK(parseTakeFileName("123456.wav", &id));
    CHECK(id == 123456);
    CHECK(parseTakeFileName("1234567.wav", &id));
    CHECK(id == 1234567);
    CHECK(parseTakeFileName("4294967295.wav", &id));
    CHECK(id == 4294967295u);
    for (const char* bad : {"1.wav", "0000001.wav", "000000.wav", "000001.WAV", "000001.wav.tmp", "00001a.wav",
                            "000001.wave", "000001", "notes.txt", "", ".wav", "4294967296.wav", "99999999999.wav",
                            "-00001.wav", " 00001.wav"}) {
        CAPTURE(bad);
        CHECK_FALSE(parseTakeFileName(bad, &id));
    }
    CHECK(parseTakeFileName("000042.wav", nullptr));
}

TEST_CASE("takes: the WAV round trip") {
    TempDir dir("takes");
    TakeStore store;
    const TakeId a = store.add(pattern(1000, 1));
    const TakeId b = store.add(pattern(1, 2));
    const TakeId c = store.add(pattern(40000, 3));   // longer than one read chunk
    const TakeId e = store.add(std::vector<int16_t>());
    REQUIRE(store.save(dir.path));
    CHECK(takeFiles(dir.path) == Names{"000001.wav", "000002.wav", "000003.wav", "000004.wav"});

    TakeStore loaded;
    loaded.add(pattern(5, 9));   // replaced by the load
    REQUIRE(loaded.load(dir.path));
    CHECK(loaded.ids() == std::vector<TakeId>{a, b, c, e});
    CHECK(loaded.get(a)->id == a);
    CHECK(loaded.get(a)->pcm == pattern(1000, 1));
    CHECK(loaded.get(b)->pcm == pattern(1, 2));
    CHECK(loaded.get(c)->pcm == pattern(40000, 3));
    CHECK(loaded.get(e)->frames() == 0);
    // New takes are numbered after the loaded ones.
    CHECK(loaded.add(pattern(3, 3)) == 5);

    // The files are ordinary 16-bit stereo WAVs at the engine's rate.
    drwav wav;
    REQUIRE(drwav_init_file(&wav, fs::join(takesDir(dir.path), "000001.wav").c_str(), nullptr));
    CHECK(wav.channels == 2);
    CHECK(wav.sampleRate == unsigned(kSampleRate));
    CHECK(wav.bitsPerSample == 16);
    CHECK(wav.totalPCMFrameCount == 1000);
    drwav_uninit(&wav);

    // Loading a folder with no takes folder is a project without takes, not an error.
    TempDir bare("bare");
    CHECK(loaded.load(bare.path));
    CHECK(loaded.ids().empty());
    CHECK(loaded.add(pattern(1, 1)) == 1);
    CHECK(loaded.load(fs::join(bare.path, "does-not-exist")));
    CHECK(loaded.ids().empty());
}

TEST_CASE("takes: a save with a keep list writes what is listed and deletes the rest") {
    TempDir dir("keep");
    TakeStore store;
    for (int i = 1; i <= 5; ++i) store.add(pattern(100, i));

    // Only listed takes are written.
    const std::vector<TakeId> first = {1, 2, 3};
    REQUIRE(store.save(dir.path, &first));
    CHECK(takeFiles(dir.path) == Names{"000001.wav", "000002.wav", "000003.wav"});

    // Files of takes no longer listed are deleted; newly listed ones are written.
    const std::vector<TakeId> second = {2, 5, 77};   // 77 does not exist: nothing to write
    REQUIRE(store.save(dir.path, &second));
    CHECK(takeFiles(dir.path) == Names{"000002.wav", "000005.wav"});
    // Deleting a file does not drop the take from memory: undo may still need it.
    CHECK(store.ids().size() == 5);
    CHECK(store.get(1)->pcm == pattern(100, 1));

    // A take that comes back onto the list is written again.
    const std::vector<TakeId> third = {1, 2};
    REQUIRE(store.save(dir.path, &third));
    CHECK(takeFiles(dir.path) == Names{"000001.wav", "000002.wav"});
    TakeStore check;
    REQUIRE(check.load(dir.path));
    CHECK(check.get(1)->pcm == pattern(100, 1));
    CHECK(check.get(2)->pcm == pattern(100, 2));

    // An empty list deletes every take file; no list at all writes every take and deletes none.
    const std::vector<TakeId> none;
    REQUIRE(store.save(dir.path, &none));
    CHECK(takeFiles(dir.path).empty());
    REQUIRE(store.save(dir.path));
    CHECK(takeFiles(dir.path).size() == 5);
}

TEST_CASE("takes: saving cleans up after itself and leaves other files alone") {
    TempDir dir("stray");
    TakeStore store;
    store.add(pattern(10, 1));
    REQUIRE(store.save(dir.path));
    const std::string folder = takesDir(dir.path);
    writeText(fs::join(folder, "notes.txt"), "mine");
    writeText(fs::join(folder, "1.wav"), "not ours: the name is not in the store's form");
    writeText(fs::join(folder, "000009.wav.tmp"), "left by an interrupted save");

    // Without a keep list nothing is ever deleted.
    REQUIRE(store.save(dir.path));
    CHECK(takeFiles(dir.path) == Names{"000001.wav", "000009.wav.tmp", "1.wav", "notes.txt"});

    const std::vector<TakeId> keep = {1};
    REQUIRE(store.save(dir.path, &keep));
    CHECK(takeFiles(dir.path) == Names{"000001.wav", "1.wav", "notes.txt"});
    CHECK_FALSE(fs::exists(fs::join(folder, "000001.wav.tmp")));
}

TEST_CASE("takes: a second folder gets every take, and a lost file is written again") {
    TempDir first("first");
    TempDir second("second");
    TakeStore store;
    store.add(pattern(10, 1));
    store.add(pattern(20, 2));
    REQUIRE(store.save(first.path));
    // "Save as": the takes are not in the new folder yet, whatever was saved before.
    REQUIRE(store.save(second.path));
    CHECK(takeFiles(second.path) == Names{"000001.wav", "000002.wav"});
    // A trailing separator is the same folder, not a new one.
    REQUIRE(store.save(second.path + "/"));

    // Someone deletes a file behind our back: the next save puts it back.
    REQUIRE(fs::removeFile(fs::join(takesDir(second.path), "000002.wav")));
    REQUIRE(store.save(second.path));
    CHECK(takeFiles(second.path) == Names{"000001.wav", "000002.wav"});
    TakeStore check;
    REQUIRE(check.load(second.path));
    CHECK(check.get(2)->pcm == pattern(20, 2));

    // Saving somewhere that cannot be a folder fails without throwing.
    writeText(first.file("plain-file"), "x");
    CHECK_FALSE(store.save(first.file("plain-file")));
}

TEST_CASE("takes: loading copes with mono files, damaged files, and strangers") {
    TempDir dir("odd");
    const std::string folder = takesDir(dir.path);
    REQUIRE(fs::makeDirs(folder));

    // A mono WAV named like a take: both channels get the one signal.
    {
        drwav_data_format fmt;
        fmt.container = drwav_container_riff;
        fmt.format = DR_WAVE_FORMAT_PCM;
        fmt.channels = 1;
        fmt.sampleRate = 48000;
        fmt.bitsPerSample = 16;
        drwav wav;
        REQUIRE(drwav_init_file_write(&wav, fs::join(folder, "000002.wav").c_str(), &fmt, nullptr));
        const int16_t samples[4] = {10, -20, 30, -40};
        REQUIRE(drwav_write_pcm_frames(&wav, 4, samples) == 4);
        drwav_uninit(&wav);
    }
    // A good stereo take, a file that is not audio at all, and files that are not takes.
    {
        TakeStore maker;
        maker.add(pattern(8, 1));
        REQUIRE(maker.save(dir.path));
    }
    writeText(fs::join(folder, "000007.wav"), "this is not a wav file");
    writeText(fs::join(folder, "000008.wav"), "");
    writeText(fs::join(folder, "readme.txt"), "hello");
    writeText(fs::join(folder, "9.wav"), "RIFF");

    TakeStore store;
    CHECK_FALSE(store.load(dir.path));   // it says something was unreadable...
    CHECK(store.ids() == std::vector<TakeId>{1, 2});   // ...and still loads the rest
    CHECK(store.get(1)->pcm == pattern(8, 1));
    CHECK(store.get(2)->pcm == std::vector<int16_t>{10, 10, -20, -20, 30, 30, -40, -40});

    // New takes are numbered past the damaged files, so they are never overwritten.
    CHECK(store.add(pattern(3, 3)) == 9);

    // A save that deletes unlisted takes still leaves the damaged files for the user.
    const std::vector<TakeId> keep = {1};
    REQUIRE(store.save(dir.path, &keep));
    CHECK(takeFiles(dir.path) == Names{"000001.wav", "000007.wav", "000008.wav", "9.wav", "readme.txt"});
}

TEST_CASE("takes: a file shorter than its header says loads what is there") {
    TempDir dir("short");
    TakeStore maker;
    maker.add(pattern(1000, 4));
    REQUIRE(maker.save(dir.path));
    const std::string path = fs::join(takesDir(dir.path), "000001.wav");
    std::string bytes;
    REQUIRE(fs::readFile(path, &bytes));
    REQUIRE(bytes.size() == 44 + 4000);
    bytes.resize(44 + 1200);   // cut off after 300 frames; the header still claims 1000
    writeText(path, bytes);

    TakeStore store;
    store.load(dir.path);
    const TakePtr take = store.get(1);
    if (take) {   // either refused or cut short, but never padded with rubbish
        CHECK(take->frames() <= 1000);
        const std::vector<int16_t> whole = pattern(1000, 4);
        for (size_t i = 0; i < take->pcm.size() && i < 600; ++i) REQUIRE(take->pcm[i] == whole[i]);
    }
}

#ifdef NR_TEST_THREADS
TEST_CASE("takes: adding from several threads while another reads") {
    TakeStore store;
    const int perThread = 500;
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&store, t]() {
            for (int i = 0; i < perThread; ++i) {
                const TakeId id = store.add(std::vector<int16_t>{int16_t(t), int16_t(i)});
                const TakePtr take = store.get(id);
                if (!take || take->id != id) std::abort();
            }
        });
    }
    threads.emplace_back([&store]() {
        for (int i = 0; i < 2000; ++i) {
            for (TakeId id : store.ids()) {
                if (!store.contains(id)) std::abort();
            }
        }
    });
    for (std::thread& t : threads) t.join();

    const std::vector<TakeId> ids = store.ids();
    CHECK(ids.size() == 4 * perThread);
    CHECK(std::set<TakeId>(ids.begin(), ids.end()).size() == ids.size());
    CHECK(ids.front() == 1);
    CHECK(ids.back() == TakeId(4 * perThread));
}
#endif
