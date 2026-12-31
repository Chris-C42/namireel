// SPDX-License-Identifier: GPL-3.0-or-later
// The sample kit (nami.flotsam) and the library-wide sample cell in the app (wave 6): the pages
// edit the pad last hit; chopping and slice edges; a kit from a folder; tapes and patches that
// use the kit; a sample that is not on the device; Drift's sample kept by name.
#include <cstdint>
#include <string>
#include <vector>

#include "doctest.h"

#include "audio/module_data.h"
#include "engines/inst/drift.h"
#include "engines/inst/flotsam.h"
#include "engines/inst/sample_library.h"
#include "harness.h"
#include "model/document.h"
#include "model/fs.h"
#include "model/project_io.h"
#include "ui/rooms/notes_room.h"
#include "ui/sound/kit_ui.h"
#include "ui/sound/patch.h"

using namespace nr;
using namespace nrtest;

namespace {

const ModuleState& instOf(Driver& d, int track = 0) { return d.doc().project().sounds[size_t(track)].instrument; }

// SOUND, instrument slot: Select + up to Flotsam (after the synths and Shingle).
void toFlotsam(Driver& d) {
    d.down(Btn::Select);
    d.frame();
    for (int i = 0; i < 12 && instOf(d).id != "nami.flotsam"; ++i) d.tap(Btn::Up);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(instOf(d).id == "nami.flotsam");
}

PageModel& soundPages(Driver& d) { return *d.core().desk().roomAt(RoomId::Sound).model(); }

// A short mono WAV with a recognisable level.
void writeTone(const std::string& path, int frames, float level) {
    std::vector<int16_t> pcm((size_t)frames);
    for (int i = 0; i < frames; ++i) pcm[(size_t)i] = int16_t(level * 32767.f * float((i / 24) % 2 ? 1 : -1));
    REQUIRE(writeSampleFile(path, pcm.data(), frames, 1, 48000));
}

}  // namespace

TEST_CASE("kit: Flotsam starts with the default kit, and the pages show the pad last hit") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    REQUIRE(kitui::sameDefaults());
    toFlotsam(d);
    const ModuleState& ms = instOf(d);
    REQUIRE(ms.kit.get() != nullptr);   // the kit is the sound's own from the start
    const KitState def = kitui::defaultKit();
    CHECK(equal(*ms.kit, def));
    CHECK(kitui::shownPad(ms) == 0);
    // With no kit folders, the default kit is the library's first samples, one a pad.
    if (sampleLibrary().kits().empty()) CHECK(ms.kit->pads[0].sample == sampleLibrary().at(0)->name);

    // PLAY: hit pad 3 (D-pad up) and pad 6 (Y): the pages follow; no undo step.
    const int depth = d.doc().undoDepth();
    d.slider(true);
    d.tap(Btn::Up);
    CHECK(kitui::shownPad(instOf(d)) == 2);
    d.tap(Btn::Y);
    CHECK(kitui::shownPad(instOf(d)) == 5);
    d.slider(false);
    d.frame();
    CHECK(d.doc().undoDepth() == depth);
    // The pad cells show pad 6's values.
    CHECK(instOf(d).params[Flotsam::kStart] == instOf(d).kit->pads[5].v[kPadStart]);
    CHECK(soundPages(d).text(d.studio(), 0, 0, 0) == "6");
}

TEST_CASE("kit: chop cuts the shown pad's sample into 16 slices; a slice's edges move alone; undo") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    toFlotsam(d);
    Studio& s = d.studio();
    PageModel& pages = soundPages(d);
    // The pad page: pad 2's sample is the one to chop.
    REQUIRE(pages.step(s, 0, 0, 0, 1));   // blue: pad 2
    CHECK(kitui::shownPad(instOf(d)) == 1);
    const std::string sample = instOf(d).kit->pads[1].sample;
    REQUIRE_FALSE(sample.empty());
    const int depth = d.doc().undoDepth();

    // The kit page (page 2) green: chop 8, then 16.
    REQUIRE(pages.step(s, 2, 0, 1, 1));
    CHECK(instOf(d).kit->chop == 8);
    REQUIRE(pages.step(s, 2, 0, 1, 1));
    const KitState& k = *instOf(d).kit;
    CHECK(k.chop == 16);
    CHECK(k.source == sample);
    for (int p = 0; p < 16; ++p) {
        CAPTURE(p);
        CHECK(k.pads[size_t(p)].sample == sample);
        CHECK(k.pads[size_t(p)].v[kPadStart] == doctest::Approx(float(p) / 16.f));
        CHECK(k.pads[size_t(p)].v[kPadEnd] == doctest::Approx(float(p + 1) / 16.f));
        CHECK(kitui::padLabel(instOf(d), p) == "slice " + std::to_string(p + 1));
    }
    CHECK(d.doc().undoDepth() == depth + 2);
    CHECK(pages.text(s, 2, 0, 1) == "16");
    CHECK(pages.text(s, 2, 0, 0) == "chopped");

    // Slice 4's end moves (white is start, orange end): only pad 4 changes.
    REQUIRE(pages.step(s, 0, 0, 0, 2));   // pad 4
    const KitState before = *instOf(d).kit;
    REQUIRE(pages.nudge(s, 0, 0, 3, 0.03f));
    const KitState& after = *instOf(d).kit;
    CHECK(after.pads[3].v[kPadEnd] == doctest::Approx(4.f / 16.f + 0.03f));
    for (int p = 0; p < 16; ++p)
        if (p != 3) CHECK(equal(after.pads[size_t(p)], before.pads[size_t(p)]));
    CHECK(d.doc().undoDepth() == depth + 2);   // an edge moves like a knob

    // The instrument plays slice 4 to its new end: its data says so.
    const std::shared_ptr<const ModuleData> data = instrumentData(instOf(d));
    REQUIRE(data.get() != nullptr);
    const FlotsamData& fd = static_cast<const FlotsamData&>(*data);
    const double frames = double(sampleLibrary().at(sampleLibrary().find(sample))->frameCount());
    CHECK(fd.pads[3].end == doctest::Approx(frames * (4.0 / 16.0 + 0.03)).epsilon(0.001));

    // Undo takes the chop back, a step at a time.
    REQUIRE(d.doc().undo());
    CHECK(instOf(d).kit->chop == 8);
    REQUIRE(d.doc().undo());
    CHECK(instOf(d).kit->chop == 0);
}

TEST_CASE("kit: a tape and a patch that use the kit keep every pad; the tape stays format 1") {
    TempDir dir;
    std::string tapeDir;
    KitState kit;
    {
        Driver d(dir.path, true, NR_ASSET_DIR);
        toFlotsam(d);
        Studio& s = d.studio();
        PageModel& pages = soundPages(d);
        REQUIRE(pages.step(s, 0, 0, 0, 3));          // pad 4
        REQUIRE(pages.step(s, 0, 1, 0, 5));          // R2 blue: tune +5
        REQUIRE(pages.step(s, 1, 0, 1, 3));          // lo-fi green: bits "8"
        REQUIRE(pages.nudge(s, 1, 0, 0, 0.4f));      // lo-fi blue: rate
        REQUIRE(pages.step(s, 2, 0, 1, 2));          // chop 16 (pad 4's sample)
        kit = *instOf(d).kit;
        CHECK(projectFormatFor(d.doc().project()) == 1);
        const std::string text = projectToJson(d.doc().project());
        CHECK(text.find("\"kit\"") != std::string::npos);
        d.core().saveNow();
        tapeDir = d.core().tapeDir();

        // As a patch: written, read back, and applied to another track.
        const Patch p = patchFromSound(d.doc().project().sounds[0], d.core().registry(), "beach kit");
        Patch back;
        REQUIRE(patchFromJson(patchToJson(p), &back));
        Sound other = d.doc().project().sounds[3];
        REQUIRE(applyPatch(back, d.core().registry(), &other));
        REQUIRE(other.instrument.kit.get() != nullptr);
        CHECK(equal(*other.instrument.kit, kit));
        CHECK(sameSound(other, d.doc().project().sounds[0]));
    }
    Document doc;
    std::string error;
    REQUIRE(loadProject(tapeDir, doc, &error, nullptr));
    const ModuleState& ms = doc.project().sounds[0].instrument;
    CHECK(ms.id == "nami.flotsam");
    REQUIRE(ms.kit.get() != nullptr);
    CHECK(equal(*ms.kit, kit));
    CHECK(kitui::shownPad(ms) == 3);
}

TEST_CASE("kit: a sample that is not on the device is silent and keeps its name") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    toFlotsam(d);
    ModuleState ms = instOf(d);
    KitState k = *ms.kit;
    k.pads[0].sample = "gone/missing-one";
    kitui::putKit(ms, k);
    d.doc().setModule(0, kSlotInstrument, ms);
    d.frame();
    const std::shared_ptr<const ModuleData> data = instrumentData(instOf(d));
    REQUIRE(data.get() != nullptr);
    CHECK(static_cast<const FlotsamData&>(*data).pads[0].sample == nullptr);
    CHECK(static_cast<const FlotsamData&>(*data).pads[1].sample != nullptr);
    CHECK(kitui::padLabel(instOf(d), 0) == "missing-one");
    CHECK(soundPages(d).text(d.studio(), 0, 0, 1) == "missing");
    // Saved and loaded, the name is still there.
    const std::string text = projectToJson(d.doc().project());
    CHECK(text.find("gone/missing-one") != std::string::npos);

    // Drift pinned to a sample that is not here: silent at that slot, and says so.
    ModuleState drift;
    drift.id = "nami.drift";
    defaultParams(Drift::moduleInfo(), drift.params.data());
    drift.sample = "not-here";
    CHECK(kitui::driftSample(drift) < 0);
    CHECK(kitui::driftMissing(drift) == "not-here");
    const std::shared_ptr<const ModuleData> dd = instrumentData(drift);
    REQUIRE(dd.get() != nullptr);
    CHECK(static_cast<const DriftData&>(*dd).sample == nullptr);
    CHECK(static_cast<const DriftData&>(*dd).slot == 0);
}

TEST_CASE("kit: a folder of WAVs in the samples folder is a kit, its first sixteen files in name order") {
    TempDir dir;
    const std::string kitDir = fs::join(fs::join(dir.path, "samples"), "tin shed");
    REQUIRE(fs::makeDirs(kitDir));
    for (int i = 0; i < 18; ++i) {
        char name[32];
        std::snprintf(name, sizeof name, "%02d-hit.wav", 18 - i);   // written out of order
        writeTone(fs::join(kitDir, name), 2400 + 10 * i, 0.5f);
    }
    // A file that is not a WAV this build reads is skipped, and the kit goes on without it.
    REQUIRE(fs::writeFile(fs::join(kitDir, "00-broken.wav"), "not a wav file at all"));
    Driver d(dir.path, true, NR_ASSET_DIR);
    const SampleLibrary& lib = sampleLibrary();
    int folder = -1;
    for (size_t i = 0; i < lib.kits().size(); ++i)
        if (lib.kits()[i].name == "tin shed") folder = int(i);
    REQUIRE(folder >= 0);
    CHECK(lib.kits()[size_t(folder)].count == 16);
    CHECK(lib.skipped() >= 1);
    const KitState k = kitui::kitFromFolder(folder);
    CHECK(k.pads[0].sample == "tin shed/01-hit");
    CHECK(k.pads[15].sample == "tin shed/16-hit");
    CHECK(k.source == "tin shed");

    // The kit cell loads it; the pad rows are named by the files. (From pads filled by hand, so
    // the cell has somewhere to go.)
    toFlotsam(d);
    PageModel& pages = soundPages(d);
    ModuleState own = instOf(d);
    kitui::putKit(own, emptyKit());
    d.doc().setModule(0, kSlotInstrument, own);
    CHECK(pages.text(d.studio(), 2, 0, 0) == "own");
    const int kits = int(lib.kits().size());
    for (int i = 0; i < kits && kitui::kitFolderOf(*instOf(d).kit) != folder; ++i) pages.step(d.studio(), 2, 0, 0, 1);
    REQUIRE(kitui::kitFolderOf(*instOf(d).kit) == folder);
    CHECK(pages.text(d.studio(), 2, 0, 0) == "tin shed");
    CHECK(kitui::padLabel(instOf(d), 0) == "hit");
    CHECK(std::string(d.doc().undoLabel()) == "kit");
}

TEST_CASE("textures: shipped, reached by name, and none of Drift's slots, even after the player's own") {
    TempDir dir;
    REQUIRE(fs::makeDirs(fs::join(dir.path, "samples")));
    const std::vector<int16_t> tone(4800, 8000);
    REQUIRE(writeSampleFile(fs::join(dir.path, "samples/mine.wav"), tone.data(), 4800, 1, kSampleRate));
    Driver d(dir.path, true, NR_ASSET_DIR);
    const SampleLibrary& lib = sampleLibrary();
    int textures = 0;
    double seconds = 0.0;
    for (int i = 0; i < lib.count(); ++i) {
        if (lib.name(i).compare(0, 9, "textures/") != 0) continue;
        CAPTURE(lib.name(i));
        ++textures;
        seconds += lib.raw(i)->seconds();
        CHECK(lib.find(lib.name(i)) == i);
        CHECK(lib.info(i).shipped);
        CHECK(lib.info(i).kit.empty());
        CHECK(lib.slotOf(i) == -1);
    }
    CHECK(textures == 12);
    CHECK(seconds > 30.0);
    // The player's own sample is in the slot it had before there were textures.
    CHECK(lib.name(lib.looseAt(8)) == "mine");
    CHECK(lib.looseAt(9) == -1);
    // A sound pinned to one keeps its name, and plays.
    ModuleState ms;
    ms.id = "nami.drift";
    kitui::pinDrift(ms, lib.find("textures/08-fog organ"));
    CHECK(ms.sample == "textures/08-fog organ");
    CHECK(kitui::driftSample(ms) == lib.find("textures/08-fog organ"));
}

TEST_CASE("kit: the shipped kits load after the loose samples; Drift's slots stay the loose samples") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    const SampleLibrary& lib = sampleLibrary();
    // Wave 11's three sort after the first three, so those are where they were.
    const char* names[6] = {"dry dock", "net loft", "pier head", "signal box", "tar barrel", "wreck bell"};
    REQUIRE(lib.kits().size() == 6);
    size_t bytes = 0;
    for (int k = 0; k < 6; ++k) {
        const KitFolder& f = lib.kits()[size_t(k)];
        CHECK(f.name == names[k]);
        CHECK(f.count == 16);
        CHECK(f.shipped);
        for (int p = 0; p < f.count; ++p) {
            const SampleData* s = lib.raw(f.at(p));
            REQUIRE(s != nullptr);
            CHECK(s->channels == 1);
            CHECK(s->seconds() <= 1.0);
            CHECK(lib.slotOf(f.at(p)) == -1);   // never one of Drift's slots
            CHECK(lib.info(f.at(p)).shipped);
            bytes += size_t(s->frameCount()) * 2;
        }
    }
    CHECK(bytes < size_t(2.5 * 1024 * 1024));   // as files: 16-bit mono
    for (int i = 0; i < 8; ++i) CHECK(lib.looseAt(i) == i);
    CHECK(lib.looseAt(8) == -1);
    // A new Flotsam starts with the first.
    CHECK(kitui::defaultKit().source == "dry dock");
    // A kit sound without pads of its own plays (and names) the default kit's.
    ModuleState bare;
    bare.id = "nami.flotsam";
    CHECK(kitui::padLabel(bare, 0) == "kick");
    CHECK(kitui::padLabel(bare, 15) == "cymbal");
}

TEST_CASE("kit: drawing the new pages costs a handful of calls and no heap") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    StatCanvas stat;
    Room& room = d.core().desk().roomAt(RoomId::Sound);
    auto measure = [&](const char* what) {
        d.target = &stat;
        long calls = 0, allocs = 0;
        for (int i = 0; i < 10; ++i) {
            stat.reset();
            d.frame();
            calls += stat.total.leanCalls + stat.total.texts;
            allocs += d.drawAllocs;
        }
        d.target = &d.canvas;
        std::printf("[drawcost] %-30s draw calls %5.0f  allocs %4.1f\n", what, double(calls) / 10.0, double(allocs) / 10.0);
        CHECK(calls / 10 < 260);
        CHECK(allocs <= 10);
    };
    toFlotsam(d);
    d.frames(90);   // the pick list and the message are gone
    measure("flotsam pad page");
    // Every pad sounding: the lights.
    for (int p = 0; p < 16; ++p) d.core().engine().noteOn(0, 36 + p, 0.9f);
    d.frames(2);
    measure("flotsam pad page, 16 pads lit");
    d.tap(Btn::R2);
    measure("flotsam pad page, row 2");
    d.tap(Btn::R2);
    d.tap(Btn::R1);
    measure("flotsam lo-fi page");
    d.tap(Btn::R1);
    measure("flotsam kit page");
    room.page = 0;
    d.stick(false, 0.f, 1.f);   // green: the sample list
    d.frames(4);
    d.stick(false, 0.f, 0.f);
    measure("flotsam sample list");
    // Drift's SAMPLE page, and the record panel.
    d.down(Btn::Select);
    d.frame();
    for (int i = 0; i < 12 && instOf(d).id != "nami.drift"; ++i) d.tap(Btn::Down);
    d.up(Btn::Select);
    d.frames(90);
    REQUIRE(instOf(d).id == "nami.drift");
    room.page = 2;
    d.frames(2);
    measure("drift sample page");
}

TEST_CASE("drift: the sample cell runs through the whole library and keeps the sample by name") {
    TempDir dir;
    // Forty of the player's own samples: more than Drift's 32 slots.
    const std::string mine = fs::join(dir.path, "samples");
    REQUIRE(fs::makeDirs(mine));
    for (int i = 0; i < 40; ++i) {
        char name[32];
        std::snprintf(name, sizeof name, "mine-%02d.wav", i);
        writeTone(fs::join(mine, name), 4800, 0.3f + 0.01f * float(i));
    }
    Driver d(dir.path, true, NR_ASSET_DIR);
    const SampleLibrary& lib = sampleLibrary();
    REQUIRE(lib.count() >= 48);
    // Drift on track 1.
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Up);
    d.tap(Btn::Up);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(instOf(d).id == "nami.drift");
    PageModel& pages = soundPages(d);
    const int last = lib.count() - 1;
    REQUIRE(pages.step(d.studio(), 0, 0, 0, last));
    d.frame();
    d.tap(Btn::A);   // the highlight is chosen (wave 7)
    CHECK(kitui::driftSample(instOf(d)) == last);
    CHECK(instOf(d).sample == lib.at(last)->name);
    CHECK(stepOf(instOf(d).params[Drift::kSample], Drift::kSlots) == Drift::kSlots - 1);
    CHECK(pages.text(d.studio(), 0, 0, 0) == std::string(sampleShortName(lib.at(last)->name.c_str())));
    // One more step is the "record" row; it sets nothing.
    REQUIRE(pages.step(d.studio(), 0, 0, 0, 1));
    CHECK(pages.text(d.studio(), 0, 0, 0) == "record");
    CHECK(kitui::driftSample(instOf(d)) == last);

    // The instrument plays the pinned sample at slot 32, not the library's 32nd.
    const std::shared_ptr<const ModuleData> data = instrumentData(instOf(d));
    REQUIRE(data.get() != nullptr);
    CHECK(static_cast<const DriftData&>(*data).sample == lib.raw(last));
    CHECK(static_cast<const DriftData&>(*data).slot == Drift::kSlots - 1);

    // A tape written with the pin reads it back; a tape without one plays its slot as before.
    const std::string text = projectToJson(d.doc().project());
    Project p;
    REQUIRE(projectFromJson(text, &p));
    CHECK(p.sounds[0].instrument.sample == lib.at(last)->name);
    ModuleState old = p.sounds[0].instrument;
    old.sample.clear();
    old.params[Drift::kSample] = 3.f / 31.f;
    CHECK(instrumentData(old).get() == nullptr);
    CHECK(kitui::driftSample(old) == 3);
}
