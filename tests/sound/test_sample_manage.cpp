// SPDX-License-Identifier: GPL-3.0-or-later
// Sample management in the app (wave 7): renaming carries through the open tape and its undo
// history, and a tape on the card that still says the old name finds the sample; deleting moves
// the file to the trash, and a sample in use goes silent and keeps its name; audio that is
// playing while its sample is deleted plays on; files and kit folders copied to the card while
// the app runs come in; hearing a sample changes nothing in the track's sound; the browser's
// buttons.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "doctest.h"

#include "app/app_core.h"
#include "audio/module_data.h"
#include "engines/inst/drift.h"
#include "engines/inst/flotsam.h"
#include "engines/inst/sample_library.h"
#include "engines/poly_synth.h"
#include "harness.h"
#include "model/compare.h"
#include "model/document.h"
#include "model/fs.h"
#include "model/project_io.h"
#include "ui/rooms/desk.h"
#include "ui/rooms/system_sheet.h"
#include "ui/sound/kit_ui.h"

using namespace nr;
using namespace nrtest;

namespace {

void writeTone(const std::string& path, int frames, float level) {
    std::vector<int16_t> pcm((size_t)frames);
    for (int i = 0; i < frames; ++i) pcm[(size_t)i] = int16_t(level * 32767.f * float(std::sin(6.283185307 * 220.0 * i / 48000.0)));
    REQUIRE(writeSampleFile(path, pcm.data(), frames, 1, 48000));
}

std::string samplesDir(const TempDir& dir) { return fs::join(dir.path, "samples"); }

// Track `t`'s instrument becomes a Drift playing `name`, as one undo step.
void driftOn(Driver& d, int t, const std::string& name) {
    Sound snd = d.doc().project().sounds[(size_t)t];
    ModuleState ms;
    ms.id = "nami.drift";
    defaultParams(Drift::moduleInfo(), ms.params.data());
    kitui::pinDrift(ms, sampleLibrary().find(name));
    REQUIRE(ms.sample == name);
    snd.instrument = ms;
    d.doc().setSound(t, snd, "drift");
}

// Track `t`'s instrument becomes a Flotsam with `name` on pad `pad`, as one undo step.
void kitOn(Driver& d, int t, int pad, const std::string& name) {
    Sound snd = d.doc().project().sounds[(size_t)t];
    ModuleState ms;
    ms.id = "nami.flotsam";
    defaultParams(Flotsam::moduleInfo(), ms.params.data());
    kitui::putKit(ms, kitui::withSample(emptyKit(), pad, name));
    snd.instrument = ms;
    d.doc().setSound(t, snd, "kit");
}

const ModuleState& instOf(Driver& d, int t) { return d.doc().project().sounds[(size_t)t].instrument; }

// The system sheet's "samples" row, A: the sample browser.
SampleBrowser& openBrowser(Driver& d) {
    d.tap(Btn::Menu);
    SystemSheet& sheet = d.core().desk().sheet();
    REQUIRE(sheet.isOpen());
    REQUIRE(d.app().selectSheetRow("samples"));
    REQUIRE(sheet.selected() == SystemSheet::kSamples);
    d.tap(Btn::A);
    REQUIRE(sheet.samples().isOpen());
    return sheet.samples();
}

std::string flash(Driver& d) { return d.studio().flash; }

}  // namespace

TEST_CASE("rename: the open tape, its undo history, and a tape on the card that still says the old name") {
    TempDir dir;
    REQUIRE(fs::makeDirs(samplesDir(dir)));
    writeTone(fs::join(samplesDir(dir), "alpha.wav"), 4800, 0.5f);
    writeTone(fs::join(samplesDir(dir), "beta.wav"), 4800, 0.3f);
    std::string other;
    {
        Driver d(dir.path, true, NR_ASSET_DIR);
        SampleLibrary& lib = sampleLibrary();
        const int alpha = lib.find("alpha");
        REQUIRE(alpha >= 0);
        CHECK_FALSE(lib.info(alpha).shipped);
        driftOn(d, 0, "alpha");    // step 1
        kitOn(d, 1, 2, "alpha");   // step 2
        const int depth = d.doc().undoDepth();
        d.core().saveNow();
        // A copy of the tape on the card, made before the rename: it says "alpha".
        d.core().duplicateTape(d.core().tapeName());
        d.frames(2);
        d.core().refreshTapes();
        d.frames(2);
        const std::vector<TapeInfo>& tapes = d.core().tapes();
        for (const TapeInfo& t : tapes)
            if (!t.open) other = t.name;
        REQUIRE_FALSE(other.empty());

        // A shipped sample keeps its name; a name another sample has, or none, is refused.
        CHECK_FALSE(d.core().renameSample(lib.find("01-tine"), "mine now"));
        CHECK_FALSE(d.core().renameSample(alpha, "beta"));
        CHECK(flash(d) == "there is a sample called beta");
        CHECK_FALSE(d.core().renameSample(alpha, "  "));

        REQUIRE(d.core().renameSample(alpha, "Kick Drum"));   // tidied: lower case
        CHECK(lib.name(alpha) == "kick drum");
        CHECK(lib.find("alpha") == alpha);
        CHECK(fs::isFile(fs::join(samplesDir(dir), "kick drum.wav")));
        CHECK_FALSE(fs::exists(fs::join(samplesDir(dir), "alpha.wav")));
        std::string records;
        REQUIRE(fs::readFile(fs::join(samplesDir(dir), "renamed.json"), &records));
        CHECK(records.find("\"alpha\"") != std::string::npos);
        CHECK(records.find("\"kick drum\"") != std::string::npos);

        // The open tape's sounds take the new name, and so does what undo and redo bring back.
        CHECK(instOf(d, 0).sample == "kick drum");
        CHECK(instOf(d, 1).kit->pads[2].sample == "kick drum");
        CHECK(kitui::driftSample(instOf(d, 0)) == alpha);
        CHECK(d.doc().undoDepth() == depth);   // no history step of its own
        REQUIRE(d.doc().undo());
        REQUIRE(d.doc().undo());
        CHECK(instOf(d, 0).id == "nami.tide");
        REQUIRE(d.doc().redo());
        REQUIRE(d.doc().redo());
        CHECK(instOf(d, 0).sample == "kick drum");
        CHECK(instOf(d, 1).kit->pads[2].sample == "kick drum");
        CHECK(d.core().dirty());   // saved with the new names in a moment
        d.core().saveNow();

        // The old name is kept for those who still say it: a new sample may not take it.
        CHECK_FALSE(d.core().renameSample(lib.find("beta"), "alpha"));
        CHECK(flash(d) == "alpha was another sample's name: tapes still use it");

        // The copy on the card still says "alpha" and plays the same sample. Opening it brings
        // its names up to date without making it want saving.
        d.core().openTape(other);
        d.frames(2);
        REQUIRE(d.core().tapeName() == other);
        CHECK(instOf(d, 0).sample == "kick drum");
        CHECK(kitui::driftSample(instOf(d, 0)) == alpha);
        CHECK(instOf(d, 1).kit->pads[2].sample == "kick drum");
        CHECK_FALSE(d.core().dirty());
        std::string text;
        REQUIRE(fs::readFile(fs::join(fs::join(fs::join(dir.path, "tapes"), other), kProjectFileName), &text));
        CHECK(text.find("\"alpha\"") != std::string::npos);
        // Without the records, the copy would name a sample the device does not have.
        Project p;
        REQUIRE(projectFromJson(text, &p));
        CHECK(p.sounds[0].instrument.sample == "alpha");
        const std::shared_ptr<const ModuleData> data = instrumentData(p.sounds[0].instrument);
        REQUIRE(data.get() != nullptr);
        CHECK(static_cast<const DriftData&>(*data).sample == lib.raw(alpha));   // the record leads there
    }
    // The next start: the file is "kick drum", and the records come back with it.
    Driver d(dir.path, true, NR_ASSET_DIR);
    const SampleLibrary& lib = sampleLibrary();
    const int kick = lib.find("kick drum");
    REQUIRE(kick >= 0);
    CHECK(lib.find("alpha") == kick);
    // Renamed back: the record goes the other way.
    REQUIRE(d.core().renameSample(kick, "alpha"));
    CHECK(lib.find("alpha") == kick);
    CHECK(lib.find("kick drum") == kick);
    REQUIRE(lib.renames().size() == 1);
    CHECK(lib.renames()[0].from == "kick drum");
}

TEST_CASE("delete: to the trash; a sample in use goes silent and keeps its name; shipped ones stay") {
    TempDir dir;
    REQUIRE(fs::makeDirs(samplesDir(dir)));
    writeTone(fs::join(samplesDir(dir), "alpha.wav"), 4800, 0.5f);
    writeTone(fs::join(samplesDir(dir), "beta.wav"), 4800, 0.3f);
    Driver d(dir.path, true, NR_ASSET_DIR);
    SampleLibrary& lib = sampleLibrary();
    const int alpha = lib.find("alpha"), beta = lib.find("beta");
    driftOn(d, 0, "alpha");
    d.frames(2);
    CHECK(d.core().sampleUsers(alpha) == 1u);
    CHECK(d.core().sampleUsers(beta) == 0u);

    // Not in use: it simply goes.
    REQUIRE(d.core().deleteSample(beta));
    CHECK(lib.gone(beta));
    CHECK(flash(d) == "deleted beta");
    const std::string trash = fs::join(fs::join(dir.path, "trash"), "samples");
    CHECK(fs::isFile(fs::join(trash, "beta.wav")));
    CHECK_FALSE(fs::exists(fs::join(samplesDir(dir), "beta.wav")));

    // In use: it goes, the status strip says where it is silent, and the sound keeps the name.
    const int depth = d.doc().undoDepth();
    REQUIRE(d.core().deleteSample(alpha));
    CHECK(lib.gone(alpha));
    CHECK(flash(d) == "deleted alpha: t1 silent there");
    CHECK(instOf(d, 0).sample == "alpha");
    CHECK(kitui::driftSample(instOf(d, 0)) == -1);
    CHECK(kitui::driftMissing(instOf(d, 0)) == "alpha");
    CHECK(d.doc().undoDepth() == depth);   // no history step
    // Played now, it is silent.
    d.frames(2);
    const int64_t from = d.heardFrames();
    d.core().engine().noteOn(0, 60, 1.f);
    d.frames(10);
    d.core().engine().noteOff(0, 60);
    CHECK(peakAbs(d.audio(), from, d.heardFrames()) < 1e-4);
    // A second of the same name goes to the trash beside the first.
    writeTone(fs::join(samplesDir(dir), "beta.wav"), 2400, 0.3f);
    d.core().rescanSamples();
    const int beta2 = lib.find("beta");
    REQUIRE(beta2 >= 0);
    REQUIRE(d.core().deleteSample(beta2));
    CHECK(fs::isFile(fs::join(trash, "beta 2.wav")));

    // Shipped samples stay.
    CHECK_FALSE(d.core().deleteSample(lib.find("01-tine")));
    CHECK(flash(d) == "shipped samples stay");
    CHECK(lib.find("01-tine") >= 0);
}

TEST_CASE("delete: audio that is playing when its sample is deleted plays on, and its memory stays whole") {
    TempDir dir;
    REQUIRE(fs::makeDirs(samplesDir(dir)));
    writeTone(fs::join(samplesDir(dir), "long one.wav"), 96000, 0.5f);   // two seconds
    Driver d(dir.path, true, NR_ASSET_DIR);
    SampleLibrary& lib = sampleLibrary();
    const int at = lib.find("long one");
    REQUIRE(at >= 0);
    // Track 2: no effects, so no echo lingers.
    driftOn(d, 1, "long one");
    ModuleState ms = instOf(d, 1);
    ms.params[kAmpSustain] = 1.f;
    ms.params[kAmpRelease] = 0.f;   // let go in 5 ms
    d.doc().setModule(1, kSlotInstrument, ms);
    d.frames(2);
    const SampleData* audio = lib.raw(at);
    const std::vector<float> copy = audio->frames;

    d.core().engine().noteOn(1, 60, 1.f);
    d.frames(10);
    const int64_t before = d.heardFrames();
    CHECK(rms(d.audio(), before - 4000, before) > 0.02);
    REQUIRE(d.core().deleteSample(at));
    CHECK(lib.gone(at));
    // The engine has the tape's snapshot again (the name resolves to nothing now), and the voice
    // already sounding goes on reading the sample it started with: its audio is still there.
    d.frames(30);
    const int64_t after = d.heardFrames();
    CHECK(rms(d.audio(), after - 4000, after) > 0.02);
    CHECK(audio->frames == copy);
    d.core().engine().noteOff(1, 60);
    d.frames(30);
    // A new note finds nothing to play: far below what the sample played at. (A note that breaks
    // a silence on an empty Drift makes a transient of about -60 dBFS, deleted sample or not.)
    const int64_t quiet = d.heardFrames();
    d.core().engine().noteOn(1, 64, 1.f);
    d.frames(10);
    CHECK(peakAbs(d.audio(), quiet, d.heardFrames()) < 0.003);
    CHECK(rms(d.audio(), quiet + 400, d.heardFrames()) < 1e-4);
    CHECK(lib.goneBytes() >= copy.size() * sizeof(float));
}

TEST_CASE("the card: files and kit folders copied there while the app runs come in when a list opens") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    SampleLibrary& lib = sampleLibrary();
    const size_t kits = lib.kits().size();
    // Copied in by hand after the start.
    const std::string tin = fs::join(samplesDir(dir), "tin hut");
    REQUIRE(fs::makeDirs(tin));
    writeTone(fs::join(tin, "01-clank.wav"), 2400, 0.5f);
    writeTone(fs::join(tin, "02-clonk.wav"), 2400, 0.4f);
    writeTone(fs::join(samplesDir(dir), "late one.wav"), 4800, 0.4f);
    CHECK(lib.find("late one") < 0);

    // The sample browser looks.
    SampleBrowser& browser = openBrowser(d);
    CHECK(lib.find("late one") >= 0);
    CHECK(lib.find("tin hut/01-clank") >= 0);
    REQUIRE(lib.kits().size() == kits + 1);
    CHECK(lib.kits().back().name == "tin hut");
    CHECK(flash(d) == "3 samples from the card");
    CHECK(browser.select(d.studio(), "late one"));
    CHECK(browser.select(d.studio(), "tin hut/02-clonk"));
    d.tap(Btn::B);   // back to the sheet
    d.tap(Btn::Menu);

    // So does coming to Flotsam's kit page.
    const std::string net = fs::join(samplesDir(dir), "net shed");
    REQUIRE(fs::makeDirs(net));
    writeTone(fs::join(net, "01-tick.wav"), 1200, 0.5f);
    d.chord(Btn::Select, Btn::Up);
    for (int i = 0; i < 12 && instOf(d, 0).id != "nami.flotsam"; ++i) d.chord(Btn::Select, Btn::Up);
    REQUIRE(instOf(d, 0).id == "nami.flotsam");
    d.tap(Btn::R1);
    d.tap(Btn::R1);   // the kit page
    d.frames(2);
    REQUIRE(lib.kits().size() == kits + 2);
    bool netShed = false;
    for (const KitFolder& k : lib.kits()) netShed = netShed || k.name == "net shed";
    CHECK(netShed);

    // A file changed on the card is read again; one taken away goes.
    writeTone(fs::join(samplesDir(dir), "late one.wav"), 9600, 0.4f);
    REQUIRE(fs::removeFile(fs::join(tin, "02-clonk.wav")));
    d.core().rescanSamples();
    const int late = lib.find("late one");
    REQUIRE(late >= 0);
    CHECK(lib.raw(late)->frameCount() == 9600);
    CHECK(lib.find("tin hut/02-clonk") < 0);
}

TEST_CASE("hearing a sample: through the engine, the track's sound left as it is") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    SampleLibrary& lib = sampleLibrary();
    const int tine = lib.find("01-tine");
    REQUIRE(tine >= 0);
    // Track 2, which has no effects, so nothing echoes on.
    d.doc().setFocusTrack(1);
    d.frames(10);
    const Sound before = d.doc().project().sounds[1];
    const uint64_t sounds = d.doc().soundRevision();

    // Plain, from the browser: the sample alone on the focused track.
    int64_t from = d.heardFrames();
    REQUIRE(d.core().auditionSample(tine, false));
    CHECK(d.core().auditioning() == tine);
    d.frames(10);
    CHECK(rms(d.audio(), from, d.heardFrames()) > 0.01);
    CHECK(d.doc().soundRevision() == sounds);
    CHECK(equal(d.doc().project().sounds[1], before));
    // It ends by itself, and the track plays its own sound again.
    d.seconds(lib.raw(tine)->seconds() + 0.3);
    CHECK(d.core().auditioning() == -1);
    from = d.heardFrames();
    d.frames(20);
    CHECK(peakAbs(d.audio(), from, d.heardFrames()) < 1e-3);
    from = d.heardFrames();
    d.core().engine().noteOn(1, 60, 1.f);   // Tide, as before
    d.frames(10);
    d.core().engine().noteOff(1, 60);
    CHECK(rms(d.audio(), from, d.heardFrames()) > 0.01);
    d.frames(120);

    // Stopped early: quiet at once.
    REQUIRE(d.core().auditionSample(tine, false));
    d.frames(3);
    d.core().stopAudition();
    d.frames(6);
    from = d.heardFrames();
    d.frames(10);
    CHECK(peakAbs(d.audio(), from, d.heardFrames()) < 1e-3);

    // As the sound, on a Drift: the list's highlight is heard once it rests, through the track's
    // own sampler, and the sound changes only when A chooses it.
    d.chord(Btn::Select, Btn::Up);
    d.chord(Btn::Select, Btn::Up);
    REQUIRE(instOf(d, 1).id == "nami.drift");
    d.frames(90);
    const ModuleState drift = instOf(d, 1);
    PageModel& pages = *d.core().desk().roomAt(RoomId::Sound).model();
    from = d.heardFrames();
    REQUIRE(pages.step(d.studio(), 0, 0, 0, 2));
    d.frames(4);
    CHECK(d.core().auditioning() == -1);   // not yet: it has not rested
    d.frames(10);
    const int heard = d.core().auditioning();
    CHECK(heard >= 0);
    CHECK(heard != kitui::driftSample(drift));
    d.frames(10);
    CHECK(rms(d.audio(), from, d.heardFrames()) > 0.005);
    CHECK(instOf(d, 1).sample == drift.sample);   // still its own
    d.tap(Btn::A);                                 // chosen
    CHECK(kitui::driftSample(instOf(d, 1)) == heard);

    // Not while recording.
    d.core().toggleRecord(false);
    d.frames(2);
    CHECK_FALSE(d.core().auditioning() == tine);
    d.core().auditionSample(tine, false);
    CHECK(flash(d) == "not while recording");
    CHECK(d.core().auditioning() != tine);
    d.core().toggleRecord(false);
}

TEST_CASE("the sample browser: groups, hearing, renaming on the keyboard, and deleting with a hold") {
    TempDir dir;
    REQUIRE(fs::makeDirs(samplesDir(dir)));
    writeTone(fs::join(samplesDir(dir), "alpha.wav"), 4800, 0.5f);
    writeTone(fs::join(samplesDir(dir), "beta.wav"), 4800, 0.3f);
    Driver d(dir.path, true, NR_ASSET_DIR);
    SampleLibrary& lib = sampleLibrary();
    SampleBrowser& b = openBrowser(d);
    // Yours first (alpha, beta), then the shipped ones and the shipped kits.
    CHECK(b.selected() == lib.find("alpha"));
    CHECK(b.sampleCount() == 2 + 8 + 12 + 6 * 16);   // two of ours, the first eight, the textures, six kits
    d.tap(Btn::Down);
    CHECK(b.selected() == lib.find("beta"));
    d.tap(Btn::R1);   // the next group: shipped
    CHECK(lib.info(b.selected()).shipped);
    d.tap(Btn::L1);
    d.tap(Btn::L1);
    CHECK(b.selected() == lib.find("alpha"));

    // A hears it; A again stops.
    d.tap(Btn::A);
    CHECK(d.core().auditioning() == lib.find("alpha"));
    d.tap(Btn::A);
    CHECK(d.core().auditioning() == -1);

    // Select + X: the keyboard, on the sample's name.
    d.chord(Btn::Select, Btn::X);
    REQUIRE(b.typing());
    CHECK(b.keyboard().text() == "alpha");
    for (int i = 0; i < 5; ++i) d.tap(Btn::B);   // rub it out
    REQUIRE(b.keyboard().moveTo('k'));
    d.tap(Btn::A);
    REQUIRE(b.keyboard().moveTo('o'));
    d.tap(Btn::A);
    d.tap(Btn::R1);   // done
    CHECK_FALSE(b.typing());
    const int ko = lib.find("ko");
    REQUIRE(ko >= 0);
    CHECK(ko == lib.find("alpha"));
    CHECK(b.selected() == ko);   // the highlight stays on it

    // Select + B: a tap says to hold; held, it deletes.
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::B);
    CHECK(flash(d) == "hold to delete ko");
    CHECK_FALSE(lib.gone(ko));
    d.hold(Btn::B);
    d.up(Btn::Select);
    d.frame();
    CHECK(lib.gone(ko));
    CHECK(b.selected() != ko);

    // A shipped sample neither renames nor deletes.
    d.tap(Btn::R1);
    REQUIRE(lib.info(b.selected()).shipped);
    const int shipped = b.selected();
    d.chord(Btn::Select, Btn::X);
    CHECK_FALSE(b.typing());
    CHECK(flash(d) == "a shipped sample keeps its name");
    d.holdChord(Btn::Select, Btn::B);
    CHECK_FALSE(lib.gone(shipped));
    // B: back to the sheet.
    d.tap(Btn::B);
    CHECK_FALSE(b.isOpen());
    CHECK(d.core().desk().sheet().isOpen());
}

TEST_CASE("the sample browser: drawing it costs a handful of calls") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    openBrowser(d);
    StatCanvas stat;
    d.target = &stat;
    long calls = 0, allocs = 0;
    for (int i = 0; i < 10; ++i) {
        stat.reset();
        d.frame();
        calls += stat.total.leanCalls + stat.total.texts;
        allocs += d.drawAllocs;
    }
    d.target = &d.canvas;
    std::printf("[drawcost] %-30s draw calls %5.0f  allocs %4.1f\n", "sample browser", double(calls) / 10.0,
                double(allocs) / 10.0);
    CHECK(calls / 10 < 200);
    CHECK(allocs / 10 < 12);
}
