// SPDX-License-Identifier: GPL-3.0-or-later
// The patch model without the app: the file format, reading by parameter id, the folder scan,
// saving, deleting, and renaming, names, and the filters.
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "doctest.h"
#include "engines/inst/sample_library.h"
#include "engines/registry.h"
#include "engines/tide.h"
#include "harness.h"
#include "model/document.h"
#include "model/fs.h"
#include "model/names.h"
#include "ui/sound/patch.h"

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

std::map<std::string, float> valuesOf(const PatchSlot& s) {
    std::map<std::string, float> m;
    for (const PatchValue& v : s.params) m[v.id] = v.value;
    return m;
}

// A module with every parameter it declares set to something other than its default.
ModuleState oddModule(const char* id, uint32_t seed) {
    const ModuleInfo* info = registry().find(id);
    REQUIRE(info);
    ModuleState ms;
    ms.id = id;
    defaultParams(*info, ms.params.data());
    for (int i = 0; i < kParamsPerModule; ++i) {
        if (!paramAt(*info, i)) continue;
        seed = seed * 1664525u + 1013904223u;
        ms.params[(size_t)i] = float(seed >> 8) / float(1u << 24);
    }
    return ms;
}

void writeText(const std::string& path, const std::string& text) { REQUIRE(fs::writeFile(path, text)); }

std::string minimal(const char* name, const char* instrument, const char* tags) {
    return std::string("{\"format\": 1, \"name\": \"") + name + "\", \"tags\": " + tags +
           ", \"instrument\": {\"id\": \"" + instrument + "\"}}";
}

}  // namespace

TEST_CASE("patch format: a whole sound survives a round trip, exactly") {
    Sound snd;
    snd.instrument = oddModule("nami.tide", 1);
    snd.fx[0] = oddModule("nami.cove", 2);
    snd.fx[0].on = false;
    snd.fx[1] = ModuleState();   // empty
    snd.octave = -2;
    snd.mod = oddModule("nami.buoy", 3);
    snd.surface = PlaySurface::Pads;   // not part of a patch

    const Patch p = patchFromSound(snd, registry(), "salt wave");
    CHECK(p.name == "salt wave");
    CHECK(p.octave == -2);
    CHECK(p.instrument.params.size() == 16);   // Tide's two pages
    CHECK(p.fx[0].params.size() == 8);
    CHECK(p.fx[1].id.empty());

    const std::string text = patchToJson(p);
    CHECK(text.find("\"format\": 1") != std::string::npos);
    CHECK(text.find("\"cutoff\": ") != std::string::npos);   // by id
    Patch back;
    std::string error;
    REQUIRE(patchFromJson(text, &back, &error));
    CHECK(back.name == "salt wave");
    CHECK(back.octave == -2);
    CHECK_FALSE(back.fx[0].on);
    CHECK(valuesOf(back.instrument) == valuesOf(p.instrument));

    Sound into;
    into.surface = PlaySurface::Chords;
    REQUIRE(applyPatch(back, registry(), &into));
    CHECK(sameSound(into, snd));   // every value to the bit, the modulation source's too
    CHECK(into.name == "salt wave");
    CHECK(into.surface == PlaySurface::Chords);   // the play surface is left alone
    CHECK(into.mod.id == "nami.buoy");

    // Tags and a format version are written; the text is readable JSON with one slot a line.
    Patch tagged = p;
    tagged.tags = {"lo-fi", "ambient"};
    const std::string t2 = patchToJson(tagged);
    CHECK(t2.find("\"tags\": [\"lo-fi\", \"ambient\"]") != std::string::npos);
    Patch b2;
    REQUIRE(patchFromJson(t2, &b2));
    CHECK(b2.tags == tagged.tags);
}

TEST_CASE("patch format: parameters are read by id; unknown ids are ignored and missing ones take the default") {
    const std::string text =
        "{\"format\": 1, \"name\": \"odd\", \"octave\": 9,"
        " \"instrument\": {\"id\": \"nami.tide\", \"params\": {\"sub\": 7, \"nonsense\": 0.9, \"cutoff\": 0.2,"
        " \"shape\": \"loud\", \"drive\": null}},"
        " \"fx\": [{\"id\": \"nami.cove\", \"params\": {\"mix\": 0.5}}, {\"id\": \"\"}, {\"id\": \"nami.grotto\"}],"
        " \"future\": {\"whatever\": true}}";
    Patch p;
    REQUIRE(patchFromJson(text, &p));
    CHECK(p.octave == kPatchMaxOctave);   // limited
    ModuleState ms;
    REQUIRE(slotState(p.instrument, registry(), &ms));
    const ModuleInfo& tide = Tide::moduleInfo();
    float defaults[kParamsPerModule];
    defaultParams(tide, defaults);
    CHECK(ms.params[Tide::kCutoff] == doctest::Approx(0.2f));
    CHECK(ms.params[Tide::kSub] == 1.f);                      // limited to 0..1
    CHECK(ms.params[Tide::kShape] == defaults[Tide::kShape]); // not a number: as if missing
    CHECK(ms.params[Tide::kDrive] == defaults[Tide::kDrive]);
    for (int i = 0; i < kParamsPerModule; ++i) {
        if (i == Tide::kCutoff || i == Tide::kSub) continue;
        CHECK(ms.params[(size_t)i] == defaults[i]);
    }
    // The order the file lists them in does not matter: they are found by id.
    Patch reversed;
    REQUIRE(patchFromJson("{\"format\": 1, \"instrument\": {\"id\": \"nami.tide\", \"params\":"
                          " {\"cutoff\": 0.2, \"sub\": 1}}}",
                          &reversed));
    ModuleState ms2;
    REQUIRE(slotState(reversed.instrument, registry(), &ms2));
    CHECK(ms2.params == ms.params);
    // A third effect slot is more than a sound has: ignored.
    CHECK(p.fx[0].id == "nami.cove");
    CHECK(p.fx[1].id.empty());
}

TEST_CASE("patch format: what is refused, and a patch that needs a module this build lacks") {
    Patch p;
    std::string error;
    CHECK_FALSE(patchFromJson("", &p, &error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(patchFromJson("{\"format\": 1, \"name\": \"cut", &p));
    CHECK_FALSE(patchFromJson("[1, 2]", &p));
    CHECK_FALSE(patchFromJson("{\"name\": \"x\", \"instrument\": {\"id\": \"nami.tide\"}}", &p));   // no format
    CHECK_FALSE(patchFromJson("{\"format\": 99, \"instrument\": {\"id\": \"nami.tide\"}}", &p, &error));
    CHECK(error.find("newer") != std::string::npos);
    CHECK_FALSE(patchFromJson("{\"format\": 1, \"name\": \"x\"}", &p));                            // no instrument
    CHECK_FALSE(patchFromJson("{\"format\": 1, \"instrument\": {\"id\": \"\"}}", &p));

    Patch future;
    REQUIRE(patchFromJson(minimal("future", "nami.future", "[]"), &future));
    CHECK(missingModule(future, registry()) == "nami.future");
    Sound snd;
    snd.instrument = oddModule("nami.tide", 4);
    const Sound before = snd;
    CHECK_FALSE(applyPatch(future, registry(), &snd));
    CHECK(sameSound(snd, before));   // untouched
}

TEST_CASE("patch format: a sample is found again by name when the slots have moved") {
    SampleLibrary& lib = sampleLibrary();
    lib.clear();
    REQUIRE(lib.loadFolder(fs::join(NR_ASSET_DIR, "samples")) >= 8);
    const std::string glass = lib.at(3)->name;

    // Saving a Drift sound keeps the sample's name beside its slot.
    Sound snd;
    snd.instrument = oddModule("nami.drift", 5);
    snd.instrument.params[0] = 3.f / 31.f;   // slot 3
    const Patch p = patchFromSound(snd, registry(), "x");
    REQUIRE(p.instrument.samples.size() == 1);
    CHECK(p.instrument.samples[0].param == "sample");
    CHECK(p.instrument.samples[0].name == glass);

    // Loading: the name wins over the slot number when the library has it ...
    Patch moved = p;
    for (PatchValue& v : moved.instrument.params)
        if (v.id == "sample") v.value = 0.f;
    ModuleState ms;
    REQUIRE(slotState(moved.instrument, registry(), &ms));
    CHECK(stepOf(ms.params[0], 32) == 3);
    // ... and the slot number stands when it does not.
    moved.instrument.samples[0].name = "no-such-sample";
    REQUIRE(slotState(moved.instrument, registry(), &ms));
    CHECK(stepOf(ms.params[0], 32) == 0);
    lib.clear();
}

TEST_CASE("patch library: the folder scan skips damaged files and keeps shipped patches before the player's") {
    TempDir dir;
    const std::string shipped = fs::join(dir.path, "assets/patches"), mine = fs::join(dir.path, "data/patches");
    REQUIRE(fs::makeDirs(shipped));
    REQUIRE(fs::makeDirs(mine));
    writeText(fs::join(shipped, "kit.json"), minimal("kit", "nami.shingle", "[\"house\"]"));
    writeText(fs::join(shipped, "pad.json"), minimal("pad", "nami.tide", "[\"ambient\"]"));
    writeText(fs::join(shipped, "lead.json"), minimal("lead", "nami.tide", "[\"chiptune\"]"));
    writeText(fs::join(shipped, "Upper.JSON"), minimal("upper", "nami.halyard", "[\"hip-hop\"]"));
    // Damaged and foreign files: every one skipped, none fatal.
    writeText(fs::join(shipped, "cut.json"), minimal("cut", "nami.tide", "[]").substr(0, 30));
    writeText(fs::join(shipped, "binary.json"), std::string("\x00\xff\xfe junk", 9));
    writeText(fs::join(shipped, "empty.json"), "");
    writeText(fs::join(shipped, "newer.json"), "{\"format\": 2, \"instrument\": {\"id\": \"nami.tide\"}}");
    writeText(fs::join(shipped, "list.json"), "[\"not\", \"a\", \"patch\"]");
    writeText(fs::join(shipped, "readme.txt"), "not a patch, and not counted");
    REQUIRE(fs::makeDirs(fs::join(shipped, "folder.json")));
    writeText(fs::join(mine, "zed.json"), minimal("zed", "nami.tide", "[]"));
    writeText(fs::join(mine, "abe.json"), minimal("", "nami.drift", "[]"));   // no name: the file's

    PatchLibrary lib;
    lib.scan(shipped, mine, &registry());
    CHECK(lib.skipped() == 5);
    REQUIRE(lib.count() == 6);
    // Shipped by instrument (synths in registry order, then drums), then style; then mine by name.
    const char* order[6] = {"pad", "lead", "upper", "kit", "abe", "zed"};
    for (int i = 0; i < 6; ++i) {
        CAPTURE(i);
        CHECK(lib.at(i).patch.name == order[i]);
        CHECK(lib.at(i).mine == (i >= 4));
    }
    CHECK(lib.find(fs::join(mine, "zed.json")) == 5);
    CHECK(lib.find(fs::join(mine, "nothing.json")) == -1);

    // A missing or empty folder is no patches, not an error.
    PatchLibrary none;
    none.scan(fs::join(dir.path, "nowhere"), "", &registry());
    CHECK(none.count() == 0);
    CHECK(none.skipped() == 0);

    // The filters.
    std::vector<int> shown;
    filterPatches(lib, kFilterAll, "nami.tide", &shown);
    CHECK(shown.size() == 6);
    filterPatches(lib, kFilterInstrument, "nami.tide", &shown);
    CHECK(shown == std::vector<int>({0, 1, 5}));
    filterPatches(lib, kFilterMine, "nami.tide", &shown);
    CHECK(shown == std::vector<int>({4, 5}));
    filterPatches(lib, kFilterStyle + 0, "", &shown);   // lo-fi and ambient
    CHECK(shown == std::vector<int>({0}));
    filterPatches(lib, kFilterStyle + 1, "", &shown);   // synth-pop and chiptune
    CHECK(shown == std::vector<int>({1}));
    filterPatches(lib, kFilterStyle + 2, "", &shown);   // house and techno
    CHECK(shown == std::vector<int>({3}));
    filterPatches(lib, kFilterStyle + 3, "", &shown);   // hip-hop and boom-bap
    CHECK(shown == std::vector<int>({2}));
    CHECK(std::string(patchFilterName(kFilterStyle + 3)) == "hip-hop");
    CHECK(std::string(patchStyleTitle(1)) == "synth-pop and chiptune");
}

TEST_CASE("patch library: saving makes the folder, never writes over a file, and only the player's own can go") {
    TempDir dir;
    const std::string shipped = fs::join(dir.path, "assets/patches"), mine = fs::join(dir.path, "data/patches");
    REQUIRE(fs::makeDirs(shipped));
    writeText(fs::join(shipped, "pad.json"), minimal("pad", "nami.tide", "[\"ambient\"]"));
    PatchLibrary lib;
    lib.scan(shipped, mine, &registry());
    REQUIRE(lib.count() == 1);
    CHECK_FALSE(fs::isDir(mine));

    Sound snd;
    snd.instrument = oddModule("nami.tide", 6);
    Patch p = patchFromSound(snd, registry(), "Salt Wave");
    std::string error;
    const int at = lib.add(mine, p, &error);
    REQUIRE(at >= 0);
    CHECK(fs::isFile(fs::join(mine, "salt-wave.json")));
    CHECK(lib.at(at).mine);
    CHECK(lib.at(at).path == fs::join(mine, "salt-wave.json"));

    // A file already there (made by hand, another name inside) is kept; the new one goes beside it.
    writeText(fs::join(mine, "harbour.json"), minimal("something else", "nami.tide", "[]"));
    p.name = "harbour";
    const int second = lib.add(mine, p, &error);
    REQUIRE(second >= 0);
    CHECK(lib.at(second).path == fs::join(mine, "harbour-2.json"));
    std::string kept;
    REQUIRE(fs::readFile(fs::join(mine, "harbour.json"), &kept));
    CHECK(kept.find("something else") != std::string::npos);

    // What was written reads back as the same sound.
    PatchLibrary again;
    again.scan(shipped, mine, &registry());
    CHECK(again.skipped() == 0);
    const int found = again.find(fs::join(mine, "salt-wave.json"));
    REQUIRE(found >= 0);
    Sound back;
    REQUIRE(applyPatch(again.at(found).patch, registry(), &back));
    CHECK(sameSound(back, snd));

    // Deleting: shipped refused, the player's own gone with its file.
    CHECK_FALSE(lib.remove(lib.find(fs::join(shipped, "pad.json")), &error));
    CHECK(fs::isFile(fs::join(shipped, "pad.json")));
    const int own = lib.find(fs::join(mine, "salt-wave.json"));
    REQUIRE(lib.remove(own, &error));
    CHECK_FALSE(fs::exists(fs::join(mine, "salt-wave.json")));
    CHECK(lib.find(fs::join(mine, "salt-wave.json")) == -1);

    // No folder: refused, nothing thrown.
    CHECK(lib.add("", p, &error) == -1);
}

TEST_CASE("patch library: made-up names are two seaside words, numbered when taken") {
    PatchLibrary lib;
    const std::string a = lib.freeName(0x1234u), b = lib.freeName(0x1234u);
    CHECK(a == b);   // the same seed, the same name
    CHECK(a.find(' ') != std::string::npos);
    CHECK(a.find(' ') == a.rfind(' '));   // exactly two words
    // Different sounds get different seeds, and the names vary.
    std::vector<std::string> names;
    for (uint32_t seed = 0; seed < 64; seed += 7) names.push_back(lib.freeName(seed * 2654435761u));
    int distinct = 0;
    for (size_t i = 0; i < names.size(); ++i) {
        bool seen = false;
        for (size_t j = 0; j < i; ++j) seen = seen || names[j] == names[i];
        distinct += seen ? 0 : 1;
    }
    CHECK(distinct >= 6);

    TempDir dir;
    Sound snd;
    snd.instrument = oddModule("nami.tide", 7);
    const uint32_t seed = soundSeed(snd);
    const std::string first = lib.freeName(seed);
    REQUIRE(lib.add(dir.path, patchFromSound(snd, registry(), first)) >= 0);
    CHECK(lib.nameTaken(first));
    std::string shouted = first;
    for (char& ch : shouted)
        if (ch >= 'a' && ch <= 'z') ch = char(ch - 'a' + 'A');
    CHECK(lib.nameTaken(shouted));   // case does not count
    const std::string second = lib.freeName(seed);
    CHECK(second == first + " 2");
    REQUIRE(lib.add(dir.path, patchFromSound(snd, registry(), second)) >= 0);
    CHECK(lib.freeName(seed) == first + " 3");

    // A different sound, a different seed.
    Sound other = snd;
    other.instrument.params[Tide::kCutoff] += 0.01f;
    CHECK(soundSeed(other) != seed);

    CHECK(patchFileName("Salt  Wave 2!") == "salt-wave-2.json");
    CHECK(patchFileName("") == "patch.json");
    CHECK(patchFileName("../..//") == "patch.json");
    CHECK(patchFileName("ä") == "patch.json");
}

TEST_CASE("patch library: made-up names are the tapes' words, so a seed names a patch as it names a tape") {
    PatchLibrary lib;
    for (uint32_t seed : {0u, 7u, 23u, 255u, 0x1234u, 2654435761u}) CHECK(lib.freeName(seed) == twoWordName(seed));
    CHECK(lib.freeName(0) == "salt wave");
    CHECK(lib.freeName(16 + 7) == "reef shell");
}

TEST_CASE("patch library: renaming moves the file with the name, and refuses what a name cannot be") {
    TempDir dir;
    const std::string shipped = fs::join(dir.path, "assets/patches"), mine = fs::join(dir.path, "data/patches");
    REQUIRE(fs::makeDirs(shipped));
    writeText(fs::join(shipped, "dust-jar.json"), minimal("dust jar", "nami.tide", "[\"lo-fi\"]"));
    PatchLibrary lib;
    lib.scan(shipped, mine, &registry());
    Sound snd;
    snd.instrument = oddModule("nami.tide", 9);
    std::string error;
    REQUIRE(lib.add(mine, patchFromSound(snd, registry(), "salt wave"), &error) >= 0);
    REQUIRE(lib.add(mine, patchFromSound(snd, registry(), "reef shell"), &error) >= 0);
    const std::string salt = fs::join(mine, "salt-wave.json");

    // Accepted: tidied as a tape's name is, written under the new file name, the old file gone.
    int at = lib.rename(lib.find(salt), "  Night   Ferry!", &error);
    REQUIRE(at >= 0);
    CHECK(lib.at(at).patch.name == "night ferry");
    CHECK(lib.at(at).path == fs::join(mine, "night-ferry.json"));
    CHECK(lib.at(at).mine);
    CHECK_FALSE(fs::exists(salt));
    Patch back;
    REQUIRE(readPatchFile(fs::join(mine, "night-ferry.json"), &back));
    CHECK(back.name == "night ferry");
    Sound heard;
    REQUIRE(applyPatch(back, registry(), &heard));
    CHECK(sameSound(heard, snd));   // only the name changed
    // The order follows the new name: "night ferry" now comes before "reef shell".
    CHECK(lib.at(lib.count() - 1).patch.name == "reef shell");
    CHECK(lib.count() == 3);

    // Refused, each with a reason for the player, and nothing on the card changes.
    const int night = lib.find(fs::join(mine, "night-ferry.json"));
    CHECK(lib.rename(night, "", &error) == -1);
    CHECK(error == "a name needs a letter or a number");
    CHECK(lib.rename(night, "?! ", &error) == -1);
    CHECK(error == "a name needs a letter or a number");
    CHECK(lib.rename(night, "--", &error) == -1);   // tidyName keeps hyphens, but a name needs more
    CHECK(error == "a name needs a letter or a number");
    CHECK(lib.rename(night, "Reef Shell", &error) == -1);   // case does not count
    CHECK(error == "there is a patch called reef shell");
    CHECK(lib.rename(night, "dust jar", &error) == -1);     // a shipped patch's name is taken too
    CHECK(error == "there is a patch called dust jar");
    CHECK(lib.rename(lib.find(fs::join(shipped, "dust-jar.json")), "my jar", &error) == -1);
    CHECK(error == "shipped patches keep their names");
    CHECK(fs::isFile(fs::join(shipped, "dust-jar.json")));
    CHECK(lib.rename(-1, "x", &error) == -1);
    CHECK(lib.rename(lib.count(), "x", &error) == -1);
    CHECK(lib.at(night).patch.name == "night ferry");
    CHECK(fs::isFile(fs::join(mine, "night-ferry.json")));

    // The same name again: nothing to do, and nothing wrong.
    CHECK(lib.rename(night, "Night Ferry", &error) == night);
    CHECK(fs::isFile(fs::join(mine, "night-ferry.json")));

    // A file already in the way (made by hand) is kept; the renamed patch goes beside it.
    writeText(fs::join(mine, "harbour.json"), "not a patch at all");
    at = lib.rename(night, "harbour", &error);
    REQUIRE(at >= 0);
    CHECK(lib.at(at).path == fs::join(mine, "harbour-2.json"));
    std::string text;
    REQUIRE(fs::readFile(fs::join(mine, "harbour.json"), &text));
    CHECK(text == "not a patch at all");
    CHECK_FALSE(fs::exists(fs::join(mine, "night-ferry.json")));

    // A name whose file name it already has (a hand-written name in capitals) is written
    // where it is.
    writeText(fs::join(mine, "tide-pool.json"), minimal("Tide Pool", "nami.tide", "[]"));
    lib.scan(shipped, mine, &registry());
    const int pool = lib.find(fs::join(mine, "tide-pool.json"));
    REQUIRE(pool >= 0);
    at = lib.rename(pool, "tide pool", &error);
    REQUIRE(at >= 0);
    CHECK(lib.at(at).path == fs::join(mine, "tide-pool.json"));
    REQUIRE(readPatchFile(fs::join(mine, "tide-pool.json"), &back));
    CHECK(back.name == "tide pool");

    // What is on the card reads back as the library has it.
    PatchLibrary again;
    again.scan(shipped, mine, &registry());
    CHECK(again.skipped() == 1);   // harbour.json, the hand-made file
    std::vector<std::string> names;
    for (int i = 0; i < again.count(); ++i) names.push_back(again.at(i).patch.name);
    CHECK(names == std::vector<std::string>({"dust jar", "harbour", "reef shell", "tide pool"}));
}
