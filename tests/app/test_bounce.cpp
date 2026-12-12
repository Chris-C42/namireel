// SPDX-License-Identifier: GPL-3.0-or-later
// Bounce through the buttons: Select + X held mixes what is heard in the selection (or under
// the loop) on the other tracks into audio on the focused one, mutes what it mixed, and is one
// undo step. On the worker thread the tape is locked while it runs.
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#include "doctest.h"

#include "harness.h"
#include "ui/rooms/tape_room.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int64_t kBarFrames = kBar * 30;   // at 100 BPM

// A take of steady, different left and right values, so sums are easy to check.
TakeId addSteady(Driver& d, int track, int64_t startFrame, int64_t frames, int16_t left, int16_t right) {
    std::vector<int16_t> pcm(size_t(frames) * 2);
    for (int64_t i = 0; i < frames; ++i) {
        // A slow ramp on top, so that a shifted or reversed copy would not pass for the right one.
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
    return take;
}

// The clean machine, audio over the first four bars of tracks 2 and 3 (track 1 has an echo in
// its first effect slot on a new tape, which would be in the bounce too), track 4 focused, TAPE.
void setUp(Driver& d) {
    REQUIRE(d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean")));
    addSteady(d, 1, 0, 4 * kBarFrames, 3000, -2000);
    addSteady(d, 2, 0, 4 * kBarFrames, 1500, 2500);
    d.chord(Btn::Menu, Btn::Right);
    REQUIRE(d.core().desk().room() == RoomId::Tape);
    for (int i = 0; i < 3; ++i) d.tap(Btn::Down);
    REQUIRE(d.doc().project().focusTrack == 3);
    d.frames(2);
}

const std::vector<Region>& regions(Driver& d, int track) { return d.doc().arrangement().tracks[size_t(track)]->regions; }

void waitForWorker(Driver& d) {
    for (int i = 0; i < 10000 && d.core().working(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        d.frame();
    }
    REQUIRE_FALSE(d.core().working());
}

// The largest difference between the bounced take and the sum of the two sources, in steps,
// over a stretch that keeps clear of the fades at the regions' and the take's edges.
int worstStep(Driver& d, const Region& bounced, int64_t tapeFrom, int64_t tapeTo) {
    const TakePtr got = d.doc().takes().get(bounced.take);
    const TakePtr a = d.doc().takes().get(regions(d, 1)[0].take), b = d.doc().takes().get(regions(d, 2)[0].take);
    REQUIRE(bool(got));
    int worst = 0;
    for (int64_t f = tapeFrom; f < tapeTo; ++f) {
        for (int ch = 0; ch < 2; ++ch) {
            const int want = int(a->pcm[size_t(f) * 2 + size_t(ch)]) + int(b->pcm[size_t(f) * 2 + size_t(ch)]);
            const int have = int(got->pcm[size_t(f - bounced.start + bounced.offset) * 2 + size_t(ch)]);
            worst = std::max(worst, std::abs(want - have));
        }
    }
    return worst;
}

}  // namespace

TEST_CASE("bounce: the loop's other tracks become audio on the focused one, to the sample, and are muted; one undo") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    TapeRoom& room = static_cast<TapeRoom&>(d.core().desk().roomAt(RoomId::Tape));
    REQUIRE(doc.commit("loop", setLoop(doc.arrangement(), true, 0, 2 * kBar)));
    d.frame();
    const int depth = doc.undoDepth();

    // The tap joins (here: nothing to join); the hold bounces, with the ring.
    d.chord(Btn::Select, Btn::X);
    CHECK(regions(d, 3).empty());
    d.down(Btn::Select);
    d.frame();
    d.down(Btn::X);
    d.frames(16);
    CHECK(room.holding() == TapeRoom::kBounce);
    CHECK(regions(d, 3).empty());
    d.frames(16);
    d.up(Btn::X);
    d.up(Btn::Select);
    d.frame();

    REQUIRE(regions(d, 3).size() == 1);
    const Region r = regions(d, 3)[0];
    CHECK(r.start == 0);
    CHECK(r.length == 2 * kBarFrames);
    CHECK(r.offset == 0);
    CHECK(doc.undoDepth() == depth + 1);
    CHECK(std::string(doc.undoLabel()) == "bounce");
    CHECK(s.flash == "bounce: 2 tracks muted");
    CHECK(doc.project().strips[1].mute);
    CHECK(doc.project().strips[2].mute);
    CHECK_FALSE(doc.project().strips[0].mute);   // nothing on it: not a source
    CHECK_FALSE(doc.project().strips[3].mute);
    // The sources are still on the tape.
    CHECK(regions(d, 1).size() == 1);
    CHECK(regions(d, 2).size() == 1);
    // The take is the two takes added together: unity strips, centre pans, the clean machine.
    CHECK(worstStep(d, r, 200, 2 * kBarFrames - 400) <= 2);

    // What is heard now is the bounce, at the level the two tracks had together.
    d.tap(Btn::Start);
    d.frames(30);
    const int64_t end = d.heardFrames();
    CHECK(peakAbs(d.audio(), end - 8000, end) == doctest::Approx((3000.0 + 1500.0 + 2.0 * 1199.0) / 32768.0).epsilon(0.01));
    d.tap(Btn::Start);

    // One undo: the take is gone and the tracks are heard again. Redo: as after the bounce.
    d.tap(Btn::F2);
    CHECK(regions(d, 3).empty());
    CHECK_FALSE(doc.project().strips[1].mute);
    CHECK_FALSE(doc.project().strips[2].mute);
    CHECK(doc.undoDepth() == depth);
    d.chord(Btn::Select, Btn::F2);
    CHECK(regions(d, 3).size() == 1);
    CHECK(doc.project().strips[1].mute);
    CHECK(doc.project().strips[2].mute);
}

TEST_CASE("bounce: with a selection it is the selection's stretch, and the selection is let go") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    // Bars 2 and 3, selected on the focused track alone: the other tracks are mixed all the same.
    s.locate(kBarFrames);
    d.frames(3);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(s.tapeSel.on);
    d.holdChord(Btn::Select, Btn::X);
    REQUIRE(regions(d, 3).size() == 1);
    const Region r = regions(d, 3)[0];
    CHECK(r.start == kBarFrames);
    CHECK(r.length == 2 * kBarFrames);
    CHECK(worstStep(d, r, kBarFrames + 200, 3 * kBarFrames - 400) <= 2);
    CHECK_FALSE(s.tapeSel.on);
    CHECK(d.doc().project().strips[1].mute);

    // A muted track is not heard, so it is not in the next bounce, nor muted by it.
    d.tap(Btn::F2);
    Strip quiet = d.doc().project().strips[1];
    quiet.mute = true;
    d.doc().setStrip(1, quiet);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Left);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(s.tapeSel.on);
    d.holdChord(Btn::Select, Btn::X);
    CHECK(s.flash == "bounce: 1 track muted");
    REQUIRE(regions(d, 3).size() == 1);
    const TakePtr got = d.doc().takes().get(regions(d, 3)[0].take);
    const TakePtr only = d.doc().takes().get(regions(d, 2)[0].take);
    const int64_t at = regions(d, 3)[0].start + 2000;
    CHECK(std::abs(int(got->pcm[4000]) - int(only->pcm[size_t(at) * 2])) <= 2);
    d.tap(Btn::F2);
    CHECK(d.doc().project().strips[1].mute);        // it was muted before the bounce
    CHECK_FALSE(d.doc().project().strips[2].mute);
}

TEST_CASE("bounce: on the worker thread the tape is locked until the take lands") {
    TempDir dir;
    Driver d(dir.path);
    d.core().setJobMode(AppCore::JobMode::Worker);
    setUp(d);
    Studio& s = d.studio();
    REQUIRE(d.doc().commit("loop", setLoop(d.doc().arrangement(), true, 0, 2 * kBar)));
    d.frame();
    const int depth = d.doc().undoDepth();
    d.down(Btn::Select);
    d.frame();
    d.down(Btn::X);
    d.frames(31);
    CHECK(d.core().bouncing());
    CHECK(s.tapeLocked);
    CHECK(s.busy == "bouncing");
    CHECK(regions(d, 3).empty());
    CHECK(d.doc().undoDepth() == depth);
    CHECK(s.refusedWhileLocked());
    CHECK(s.flash == "bouncing: one moment");
    d.up(Btn::X);
    d.up(Btn::Select);
    d.frame();
    waitForWorker(d);
    CHECK_FALSE(d.core().bouncing());
    CHECK_FALSE(s.tapeLocked);
    d.frame();
    CHECK(s.busy.empty());
    REQUIRE(regions(d, 3).size() == 1);
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK(worstStep(d, regions(d, 3)[0], 200, 2 * kBarFrames - 400) <= 2);
    // The lock is the print's again.
    s.tapeLocked = true;
    s.refusedWhileLocked();
    CHECK(s.flash == "printing: one moment");
    s.tapeLocked = false;
    d.core().setJobMode(AppCore::JobMode::InPlace);
}

TEST_CASE("bounce: it says why not, and never covers audio that is already on the track") {
    TempDir dir;
    Driver d(dir.path);
    setUp(d);
    Studio& s = d.studio();
    Document& doc = d.doc();
    AppCore& core = d.core();
    const int depth = doc.undoDepth();

    // Nothing selected and no loop: Select + X is only a join.
    d.holdChord(Btn::Select, Btn::X);
    CHECK(regions(d, 3).empty());
    CHECK(s.flash == "nothing to join here");

    // The focused track already has audio in the stretch.
    core.bounce(2, 0, kBarFrames);
    CHECK(s.flash == "track 3 has audio there: lift it first");
    CHECK(regions(d, 2).size() == 1);
    // Nothing on the other tracks there.
    core.bounce(3, 8 * kBarFrames, 9 * kBarFrames);
    CHECK(s.flash == "nothing to bounce on the other tracks");
    core.bounce(3, kBarFrames, kBarFrames);
    CHECK(s.flash == "nothing to bounce");
    // Everything muted.
    for (int t = 1; t < 3; ++t) {
        Strip st = doc.project().strips[size_t(t)];
        st.mute = true;
        doc.setStrip(t, st);
    }
    core.bounce(3, 0, kBarFrames);
    CHECK(s.flash == "nothing to bounce on the other tracks");
    for (int t = 1; t < 3; ++t) {
        Strip st = doc.project().strips[size_t(t)];
        st.mute = false;
        doc.setStrip(t, st);
    }
    // While recording, and while the tape is locked for something else.
    d.tap(Btn::F1);
    REQUIRE(core.recorder().on());
    core.bounce(3, 0, kBarFrames);
    CHECK(s.flash == "stop recording to bounce");
    d.tap(Btn::F1);
    d.tap(Btn::Start);
    s.tapeLocked = true;
    core.bounce(3, 0, kBarFrames);
    CHECK(s.flash == "printing: one moment");
    s.tapeLocked = false;

    CHECK(regions(d, 3).empty());
    CHECK(doc.undoDepth() == depth);
    CHECK(doc.takes().ids().size() == 2);   // no take was left behind by any of it
}
