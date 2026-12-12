// SPDX-License-Identifier: GPL-3.0-or-later
// The sample library's names, kits, and gone samples (wave 7): a rename keeps the index and the
// audio and leaves a record that the old name follows; records are flattened and a name given
// back drops its record; a deleted sample is found by no name but its audio stays readable; a
// look at the folder again brings in new files and kit folders, and a changed file replaces its
// sample (a loose one in its own slot).
#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "doctest.h"
#include "engines/inst/sample_library.h"

using namespace nr;

namespace {

struct TempFolder {
    std::string path;
    TempFolder() {
        char tmpl[] = "/tmp/nr_library_XXXXXX";
        const char* p = mkdtemp(tmpl);
        path = p ? p : "/tmp/nr_library_fallback";
    }
    ~TempFolder() {
        const std::string cmd = "rm -rf '" + path + "'";
        if (std::system(cmd.c_str()) != 0) {
        }
    }
};

SampleData tone(const std::string& name, int frames, float level) {
    SampleData s;
    s.name = name;
    s.frames.resize((size_t)frames);
    for (int i = 0; i < frames; ++i) s.frames[(size_t)i] = level * float(std::sin(0.05 * i));
    return s;
}

void writeTone(const std::string& path, int frames, float level) {
    std::vector<int16_t> pcm((size_t)frames);
    for (int i = 0; i < frames; ++i) pcm[(size_t)i] = int16_t(level * 32767.f * float(std::sin(0.05 * i)));
    REQUIRE(writeSampleFile(path, pcm.data(), frames, 1, 48000));
}

// A read of a folder as the app's worker does it: everything listed, everything read.
std::vector<SampleLibrary::ReadFile> readAll(const SampleFolderScan& scan, const SampleLibrary& lib) {
    std::vector<SampleLibrary::ReadFile> out;
    std::vector<const SampleFile*> files;
    for (const SampleFile& f : scan.loose) files.push_back(&f);
    for (const SampleFolderScan::Kit& k : scan.kits)
        for (const SampleFile& f : k.files) files.push_back(&f);
    const std::vector<SampleFile> known = lib.filesUnder("");   // nothing: read everything
    (void)known;
    for (const SampleFile* f : files) {
        SampleData d;
        if (!readSampleFile(f->path, d)) continue;
        d.name = f->name;
        d.kit = f->kit;
        REQUIRE(prepareSample(d));
        SampleLibrary::ReadFile r;
        r.path = f->path;
        r.sample = std::make_shared<const SampleData>(std::move(d));
        out.push_back(r);
    }
    return out;
}

}  // namespace

TEST_CASE("sample library: a rename keeps the index and the audio, and the old name still finds it") {
    SampleLibrary lib;
    const int a = lib.add(tone("reef wave", 4800, 0.5f));
    const int b = lib.add(tone("salt spray", 4800, 0.3f));
    REQUIRE(a == 0);
    REQUIRE(b == 1);
    const SampleData* audio = lib.raw(a);
    const uint32_t rev = lib.revision();

    CHECK(lib.nameFree("kick", a));
    CHECK_FALSE(lib.nameFree("salt spray", a));
    CHECK_FALSE(lib.nameFree("SALT SPRAY", a));   // capitals do not count
    REQUIRE(lib.rename(a, "kick", ""));
    CHECK(lib.revision() != rev);
    CHECK(lib.name(a) == "kick");
    CHECK(lib.raw(a) == audio);              // the same audio, the same place
    CHECK(lib.at(a)->name == "reef wave");   // what it was added under
    CHECK(lib.find("kick") == a);
    CHECK(lib.find("reef wave") == a);       // the record leads on
    REQUIRE(lib.renames().size() == 1);
    CHECK(lib.renames()[0].from == "reef wave");
    CHECK(lib.renames()[0].to == "kick");
    // The old name is kept for its old users: no other sample may have it...
    CHECK_FALSE(lib.nameFree("reef wave", b));
    CHECK_FALSE(lib.nameFree("reef wave"));
    // ...but the sample may have it back.
    CHECK(lib.nameFree("reef wave", a));

    // Renamed again: the first record leads straight to the newest name.
    REQUIRE(lib.rename(a, "big kick", ""));
    CHECK(lib.find("reef wave") == a);
    CHECK(lib.find("kick") == a);
    REQUIRE(lib.renames().size() == 2);
    for (const SampleRename& r : lib.renames()) CHECK(r.to == "big kick");

    // Back to its first name: that record goes, the others lead to it.
    REQUIRE(lib.rename(a, "reef wave", ""));
    CHECK(lib.find("kick") == a);
    CHECK(lib.find("big kick") == a);
    for (const SampleRename& r : lib.renames()) {
        CHECK(r.from != "reef wave");
        CHECK(r.to == "reef wave");
    }
    // A sample with the name itself wins over a record.
    std::vector<SampleRename> recs = lib.renames();
    SampleRename odd;
    odd.from = "salt spray";
    odd.to = "reef wave";
    recs.push_back(odd);
    lib.setRenames(recs);
    CHECK(lib.find("salt spray") == b);
}

TEST_CASE("sample library: a deleted sample is found by no name, leaves its kit, and its audio stays readable") {
    SampleLibrary lib;
    const int a = lib.add(tone("alpha", 9600, 0.5f));
    const int b = lib.add(tone("beta", 4800, 0.5f));
    std::shared_ptr<const SampleData> held = lib.at(a);   // a snapshot holds it, say
    const SampleData* raw = lib.raw(a);                   // and a voice reads it
    const std::vector<float> before = raw->frames;
    REQUIRE(lib.remove(a));
    CHECK(lib.gone(a));
    CHECK(lib.at(a).get() == nullptr);
    CHECK(lib.raw(a) == nullptr);
    CHECK(lib.find("alpha") == -1);
    CHECK(lib.info(a).gone);
    CHECK(lib.count() == 2);          // the indices stay
    CHECK(lib.looseAt(0) == a);       // its slot is silent, not taken by the next
    CHECK(lib.looseAt(1) == b);
    CHECK(lib.goneBytes() == size_t(9600) * sizeof(float));
    // The audio a voice was reading is still there, unchanged.
    CHECK(raw->frames == before);
    held.reset();
    CHECK(raw->frames == before);
    CHECK_FALSE(lib.remove(a));       // once
    // The name is free again for a new sample.
    CHECK(lib.nameFree("alpha"));
    const int c = lib.add(tone("alpha", 2400, 0.2f));
    CHECK(lib.find("alpha") == c);
}

TEST_CASE("sample library: records written and read, flattened the same way the library keeps them") {
    std::vector<SampleRename> r = renamedRecords({}, "a", "b");
    REQUIRE(r.size() == 1);
    r = renamedRecords(r, "b", "c");
    REQUIRE(r.size() == 2);
    CHECK(r[0].from == "a");
    CHECK(r[0].to == "c");
    CHECK(r[1].from == "b");
    CHECK(r[1].to == "c");
    r = renamedRecords(r, "c", "a");
    REQUIRE(r.size() == 2);
    for (const SampleRename& x : r) {
        CHECK(x.to == "a");
        CHECK(x.from != "a");
    }
    CHECK(sampleNamePrefix("03-hat") == "03-");
    CHECK(sampleNamePrefix("hat") == "");
    CHECK(sampleNamePrefix("12 open hat") == "12 ");
}

TEST_CASE("sample library: the folder looked at again brings in new files and kits, and follows a changed file") {
    TempFolder dir;
    writeTone(dir.path + "/one.wav", 4800, 0.5f);
    REQUIRE(std::system(("mkdir -p '" + dir.path + "/drum shed'").c_str()) == 0);
    writeTone(dir.path + "/drum shed/01-kick.wav", 2400, 0.5f);
    SampleLibrary lib;
    CHECK(lib.loadFolder(dir.path) == 1);
    CHECK(lib.loadKits(dir.path, false) == 1);
    const int one = lib.find("one");
    REQUIRE(one >= 0);
    CHECK(lib.info(one).file == dir.path + "/one.wav");
    CHECK(lib.filesUnder(dir.path).size() == 2);

    // Nothing changed: nothing happens.
    SampleFolderScan scan = scanSampleFolder(dir.path);
    REQUIRE(scan.ok);
    CHECK(lib.applyScan(dir.path, scan, {}) == 0);

    // A new loose file, a file added to the kit, a new kit folder, and "one" changed.
    writeTone(dir.path + "/two.wav", 4800, 0.4f);
    writeTone(dir.path + "/drum shed/02-snare.wav", 2400, 0.5f);
    REQUIRE(std::system(("mkdir -p '" + dir.path + "/tin hut'").c_str()) == 0);
    writeTone(dir.path + "/tin hut/01-clank.wav", 1200, 0.5f);
    writeTone(dir.path + "/tin hut/02-clonk.wav", 1200, 0.5f);
    writeTone(dir.path + "/one.wav", 9600, 0.5f);   // a longer file: its size tells it apart
    const SampleData* oldOne = lib.raw(one);
    const int slot = lib.slotOf(one);
    scan = scanSampleFolder(dir.path);
    REQUIRE(scan.ok);
    CHECK(lib.applyScan(dir.path, scan, readAll(scan, lib)) > 0);

    CHECK(lib.find("two") >= 0);
    const int newOne = lib.find("one");
    REQUIRE(newOne >= 0);
    CHECK(newOne != one);
    CHECK(lib.gone(one));
    CHECK(lib.raw(newOne)->frameCount() == 9600);
    CHECK(oldOne->frameCount() == 4800);            // still readable
    CHECK(lib.looseAt(slot) == newOne);             // the changed file keeps its slot
    CHECK(lib.slotOf(lib.find("two")) == slot + 1);
    REQUIRE(lib.kits().size() == 2);
    CHECK(lib.kits()[0].name == "drum shed");
    CHECK(lib.kits()[0].count == 2);
    CHECK(lib.name(lib.kits()[0].at(1)) == "drum shed/02-snare");
    CHECK(lib.kits()[1].name == "tin hut");
    CHECK(lib.kits()[1].count == 2);

    // A file taken away goes; a kit folder taken away goes from the kits.
    REQUIRE(std::system(("rm -rf '" + dir.path + "/tin hut' '" + dir.path + "/two.wav'").c_str()) == 0);
    scan = scanSampleFolder(dir.path);
    CHECK(lib.applyScan(dir.path, scan, {}) > 0);
    CHECK(lib.find("two") == -1);
    CHECK(lib.find("tin hut/01-clank") == -1);
    REQUIRE(lib.kits().size() == 1);
    CHECK(lib.kits()[0].name == "drum shed");

    // A folder that cannot be read changes nothing.
    CHECK(lib.applyScan(dir.path, scanSampleFolder(dir.path + "/not there"), {}) == 0);
    CHECK(lib.find("one") == newOne);
}
