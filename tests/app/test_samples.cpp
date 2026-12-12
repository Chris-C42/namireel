// SPDX-License-Identifier: GPL-3.0-or-later
// Sampling the tape (wave 6): Select + B in TAPE renders the selection's tracks as they are
// heard into a new sample, named on the keyboard, written to <data>/samples, and playable at
// once. The file is checked against a bounce of the same stretch, which is the offline render
// the sampling is built on.
#include <cmath>
#include <string>
#include <vector>

#include "doctest.h"

#include "audio/tape_render.h"
#include "audio/tape_sample.h"
#include "dr_wav.h"
#include "engines/inst/drift.h"
#include "engines/inst/sample_library.h"
#include "harness.h"
#include "model/fs.h"
#include "ui/rooms/tape_room.h"
#include "ui/sound/kit_ui.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int64_t kBarFrames = kBar * 30;   // at 100 BPM

// A take of steady, different left and right values with a slow ramp on top.
void addSteady(Driver& d, int track, int64_t startFrame, int64_t frames, int16_t left, int16_t right) {
    std::vector<int16_t> pcm(size_t(frames) * 2);
    for (int64_t i = 0; i < frames; ++i) {
        const int16_t wave = int16_t((i % 4800) / 4);
        pcm[size_t(i) * 2] = int16_t(left + wave);
        pcm[size_t(i) * 2 + 1] = int16_t(right - wave);
    }
    const TakeId take = d.doc().takes().add(std::move(pcm));
    Region r;
    r.take = take;
    r.start = startFrame;
    r.length = frames;
    REQUIRE(d.doc().commit("region", insertRegion(d.doc().arrangement(), track, r, d.doc())));
}

std::vector<int16_t> readPcm(const std::string& path, unsigned* channels) {
    unsigned ch = 0, rate = 0;
    drwav_uint64 frames = 0;
    int16_t* data = drwav_open_file_and_read_pcm_frames_s16(path.c_str(), &ch, &rate, &frames, nullptr);
    std::vector<int16_t> out;
    if (data) {
        out.assign(data, data + frames * ch);
        drwav_free(data, nullptr);
    }
    if (channels) *channels = ch;
    return out;
}

// The tape: audio on tracks 2 and 3 (indices 1 and 2) over four bars, track 3 with a clip of
// notes too, the clean machine, and TAPE showing.
void setUp(Driver& d) {
    REQUIRE(d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean")));
    addSteady(d, 1, 0, 4 * kBarFrames, 3000, -2000);
    addSteady(d, 2, 0, 4 * kBarFrames, 1500, 2500);
    Clip c;
    c.start = 0;
    c.length = 4 * kBar;
    for (int i = 0; i < 8; ++i) {
        Note n;
        n.start = int32_t(i * kPPQ);
        n.length = kPPQ / 2;
        n.pitch = uint8_t(60 + (i % 4) * 3);
        n.velocity = 100;
        c.notes.push_back(n);
    }
    REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), 2, c, d.doc())));
    d.chord(Btn::Menu, Btn::Right);
    REQUIRE(d.core().desk().room() == RoomId::Tape);
    d.frames(2);
}

std::string samplePath(const std::string& dir, const std::string& name) {
    return fs::join(fs::join(dir, "samples"), name + ".wav");
}

}  // namespace

TEST_CASE("samples: a sampled selection is the bounce of the same stretch, bit for bit, and plays at once") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    const int64_t from = kBarFrames / 2 + 37, to = 3 * kBarFrames + 11;

    const std::string offered = d.core().sampleTape(1, 2, from, to);
    REQUIRE_FALSE(offered.empty());
    CHECK(d.core().makingSample());
    REQUIRE(d.core().keepSample("tide sample"));
    d.frame();
    CHECK_FALSE(d.core().makingSample());
    CHECK(d.studio().flash == "sample: tide sample");

    unsigned channels = 0;
    const std::vector<int16_t> wav = readPcm(samplePath(dir.path, "tide sample"), &channels);
    REQUIRE(channels == 2);   // the two takes differ left and right
    REQUIRE(wav.size() == size_t(to - from) * 2);

    // The offline render it must match: a bounce of the same stretch onto a free track, with
    // every other track muted.
    Project p = d.doc().project();
    for (int t = 0; t < kTracks; ++t) {
        p.strips[size_t(t)].solo = false;
        p.strips[size_t(t)].mute = t != 1 && t != 2;
    }
    TakeStore out;
    const TakeId bounced = bounceRange(p, d.doc().takes(), d.core().registry(), 7, from, to, out);
    REQUIRE(bounced != 0);
    const std::vector<int16_t>& want = out.get(bounced)->pcm;
    REQUIRE(want.size() == wav.size());
    size_t differ = 0;
    for (size_t i = 0; i < want.size(); ++i) differ += want[i] != wav[i];
    CHECK(differ == 0);

    // In the library, and so in both samplers' lists, at once.
    const SampleLibrary& lib = sampleLibrary();
    const int at = lib.find("tide sample");
    REQUIRE(at >= 0);
    CHECK(lib.at(at)->frameCount() == int(to - from));
    CHECK(lib.at(at)->channels == 2);

    // A Drift on track 5 pinned to it plays it. (Everything else on the tape is quiet: muted.)
    for (int t = 0; t < kTracks; ++t) {
        Strip st = d.doc().project().strips[size_t(t)];
        st.mute = t != 4;
        d.doc().setStrip(t, st);
    }
    d.frames(30);
    CHECK(rms(d.audio(), d.heardFrames() - 800, d.heardFrames()) < 1e-4);
    Sound snd = d.doc().project().sounds[4];
    snd.instrument = ModuleState();
    snd.instrument.id = "nami.drift";
    defaultParams(Drift::moduleInfo(), snd.instrument.params.data());
    kitui::pinDrift(snd.instrument, at);
    d.doc().setSound(4, snd, "drift");
    d.frames(2);
    const int64_t before = d.heardFrames();
    d.core().engine().noteOn(4, 60, 1.f);
    d.frames(12);
    d.core().engine().noteOff(4, 60);
    CHECK(rms(d.audio(), before + 800, d.heardFrames()) > 0.005);
}

TEST_CASE("samples: Select + B names the selection's sample on the keyboard; R1 keeps it, L1 lets it go") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    TapeRoom& room = static_cast<TapeRoom&>(d.core().desk().roomAt(RoomId::Tape));

    // Without a selection there is nothing to sample.
    d.chord(Btn::Select, Btn::B);
    CHECK(s.flash == "select what to sample");
    CHECK_FALSE(room.sampleKeyboard().isOpen());

    // Select over two tracks and two bars: Select held, down a track, right two steps of the grid.
    d.tap(Btn::Down);   // track 2
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Down);
    for (int i = 0; i < 2; ++i) d.tap(Btn::Right);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(s.tapeSel.on);
    REQUIRE(s.tapeSel.trackFrom == 1);
    REQUIRE(s.tapeSel.trackTo == 2);
    const int depth = d.doc().undoDepth();
    const int count = sampleLibrary().count();

    d.chord(Btn::Select, Btn::B);
    REQUIRE(room.sampleKeyboard().isOpen());
    const std::string offered = room.sampleKeyboard().text();
    CHECK_FALSE(offered.empty());
    // While it is up the D-pad types; the playhead and the focus stay.
    const int focus = s.focus();
    d.tap(Btn::Down);
    CHECK(s.focus() == focus);
    d.tap(Btn::R1);   // done
    CHECK_FALSE(room.sampleKeyboard().isOpen());
    CHECK(fs::isFile(samplePath(dir.path, offered)));
    CHECK(sampleLibrary().count() == count + 1);
    CHECK(d.doc().undoDepth() == depth);   // the tape did not change
    CHECK(s.tapeSel.on);

    // Again, and let it go: nothing is written.
    d.chord(Btn::Select, Btn::B);
    REQUIRE(room.sampleKeyboard().isOpen());
    const std::string second = room.sampleKeyboard().text();
    CHECK(second != offered);
    d.tap(Btn::L1);   // cancel
    CHECK_FALSE(room.sampleKeyboard().isOpen());
    CHECK_FALSE(fs::isFile(samplePath(dir.path, second)));
    CHECK(sampleLibrary().count() == count + 1);

    // A name another sample has is refused, and the keyboard stays.
    d.chord(Btn::Select, Btn::B);
    REQUIRE(room.sampleKeyboard().isOpen());
    CHECK_FALSE(d.core().keepSample(offered));
    CHECK(s.flash == "there is a sample called " + offered);
    d.tap(Btn::R1);   // the name it was offered with is free
    CHECK_FALSE(room.sampleKeyboard().isOpen());
    CHECK(sampleLibrary().count() == count + 2);
}

TEST_CASE("samples: a silent stretch makes no sample, and a long one is cut to 30 seconds") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    CHECK(d.core().sampleTape(4, 6, 0, kBarFrames).empty());
    CHECK(d.studio().flash == "nothing to sample: it was silent");
    CHECK_FALSE(d.core().makingSample());

    // Audio over 40 seconds on track 1: sampled, it is the first 30.
    addSteady(d, 0, 0, 40 * kSampleRate, 2000, 2000);
    REQUIRE_FALSE(d.core().sampleTape(0, 0, 0, 40 * kSampleRate).empty());
    CHECK(d.studio().flash == "a sample is 30 s at most: the first 30 s");
    REQUIRE(d.core().keepSample("long one"));
    d.frame();
    const int at = sampleLibrary().find("long one");
    REQUIRE(at >= 0);
    CHECK(sampleLibrary().at(at)->frameCount() == 30 * kSampleRate);
}

TEST_CASE("samples: leaving the room while naming keeps the sample under the name offered") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    TapeRoom& room = static_cast<TapeRoom&>(d.core().desk().roomAt(RoomId::Tape));
    d.studio().tapeSel.on = true;
    d.studio().tapeSel.range = rangeFromTicks(d.doc().arrangement(), 0, kBar);
    d.studio().tapeSel.trackFrom = d.studio().tapeSel.trackTo = 1;
    d.chord(Btn::Select, Btn::B);
    REQUIRE(room.sampleKeyboard().isOpen());
    const std::string offered = room.sampleKeyboard().text();
    d.chord(Btn::Menu, Btn::Up);   // to SOUND
    CHECK_FALSE(room.sampleKeyboard().isOpen());
    CHECK(sampleLibrary().find(offered) >= 0);
    CHECK(fs::isFile(samplePath(dir.path, offered)));
}
