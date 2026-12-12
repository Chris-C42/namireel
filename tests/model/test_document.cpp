// SPDX-License-Identifier: GPL-3.0-or-later
// Document: history, sound steps, setters, revisions, ids, referenced takes.
#include <limits>
#include <set>
#include <string>
#include <vector>

#include "doctest.h"

#include "helpers.h"
#include "model/compare.h"
#include "model/document.h"
#include "model/edit.h"

using namespace nr;
using namespace nrtest;

namespace {

Sound patch(const char* name) {
    Sound s;
    s.name = name;
    s.instrument.id = "nami.tide";
    for (size_t i = 0; i < s.instrument.params.size(); ++i) s.instrument.params[i] = float(i) / 31.f;
    s.fx[0].id = "nami.echo";
    s.fx[0].params[2] = 0.25f;
    s.fx[1].on = false;
    s.mod.id = "nami.lfo";
    s.octave = 1;
    s.surface = PlaySurface::Chords;
    return s;
}

std::vector<int16_t> silence(int frames) { return std::vector<int16_t>(size_t(frames) * 2, 0); }

}  // namespace

TEST_CASE("document: starts with an empty, valid project") {
    Document doc;
    REQUIRE(doc.project().arrangement != nullptr);
    NR_CHECK_VALID(doc.project().arrangement);
    CHECK(&doc.arrangement() == doc.project().arrangement.get());
    CHECK(doc.project().name == "untitled");
    CHECK(doc.project().nextId == 1);
    CHECK_FALSE(doc.canUndo());
    CHECK_FALSE(doc.canRedo());
    CHECK(std::string(doc.undoLabel()) == "");
    CHECK(std::string(doc.redoLabel()) == "");
    CHECK_FALSE(doc.undo());
    CHECK_FALSE(doc.redo());
    CHECK(doc.takes().ids().empty());
    CHECK(doc.referencedTakes().empty());
    CHECK(Document::kMaxHistory == 200);
}

TEST_CASE("document: commit, undo, redo") {
    Document doc;
    const ArrangementPtr a0 = doc.project().arrangement;
    const uint64_t r0 = doc.arrangementRevision();
    const uint64_t s0 = doc.soundRevision();

    const ArrangementPtr a1 = insertClip(doc.arrangement(), 0, makeClip(doc.newId(), 0, 100), doc);
    CHECK(doc.commit("add clip", a1));
    CHECK(doc.project().arrangement == a1);
    const uint64_t r1 = doc.arrangementRevision();
    CHECK(r1 != r0);
    CHECK(doc.soundRevision() == s0);   // an arrangement step is not a sound change
    CHECK(doc.canUndo());
    CHECK_FALSE(doc.canRedo());
    CHECK(std::string(doc.undoLabel()) == "add clip");
    CHECK(doc.undoDepth() == 1);

    const ArrangementPtr a2 = setTempo(doc.arrangement(), 90.0);
    CHECK(doc.commit("tempo", a2));
    const uint64_t r2 = doc.arrangementRevision();
    CHECK(r2 != r1);
    CHECK(std::string(doc.undoLabel()) == "tempo");

    // Undo hands back the very arrangements that were there before: nothing is recomputed.
    CHECK(doc.undo());
    CHECK(doc.project().arrangement == a1);
    CHECK(doc.arrangementRevision() != r2);
    CHECK(std::string(doc.undoLabel()) == "add clip");
    CHECK(std::string(doc.redoLabel()) == "tempo");
    CHECK(doc.canRedo());
    CHECK(doc.redoDepth() == 1);

    CHECK(doc.undo());
    CHECK(doc.project().arrangement == a0);
    CHECK_FALSE(doc.canUndo());
    CHECK_FALSE(doc.undo());
    CHECK(std::string(doc.undoLabel()) == "");
    CHECK(std::string(doc.redoLabel()) == "add clip");

    CHECK(doc.redo());
    CHECK(doc.project().arrangement == a1);
    CHECK(doc.redo());
    CHECK(doc.project().arrangement == a2);
    CHECK_FALSE(doc.redo());
    CHECK_FALSE(doc.canRedo());

    // Every change moved the counter on, so no two states share a revision by accident.
    std::set<uint64_t> seen = {r0, r1, r2};
    CHECK(seen.count(doc.arrangementRevision()) == 0);
    CHECK(doc.soundRevision() == s0);
}

TEST_CASE("document: a new commit drops the redo steps") {
    Document doc;
    CHECK(doc.commit("one", setLoop(doc.arrangement(), false, 0, 1)));
    CHECK(doc.commit("two", setLoop(doc.arrangement(), false, 0, 2)));
    CHECK(doc.commit("three", setLoop(doc.arrangement(), false, 0, 3)));
    CHECK(doc.undo());
    CHECK(doc.undo());
    CHECK(doc.redoDepth() == 2);
    CHECK(doc.arrangement().loopOut == 1);

    CHECK(doc.commit("other", setLoop(doc.arrangement(), false, 0, 9)));
    CHECK_FALSE(doc.canRedo());
    CHECK_FALSE(doc.redo());
    CHECK(doc.arrangement().loopOut == 9);
    CHECK(doc.undoDepth() == 2);
    CHECK(std::string(doc.undoLabel()) == "other");
    CHECK(doc.undo());
    CHECK(doc.arrangement().loopOut == 1);
    CHECK(std::string(doc.undoLabel()) == "one");
    CHECK(std::string(doc.redoLabel()) == "other");
}

TEST_CASE("document: commits that change nothing add no step") {
    Document doc;
    CHECK(doc.commit("clip", insertClip(doc.arrangement(), 0, makeClip(doc.newId(), 0, 100), doc)));
    const uint64_t revision = doc.arrangementRevision();
    const ArrangementPtr current = doc.project().arrangement;

    CHECK_FALSE(doc.commit("null", nullptr));
    CHECK_FALSE(doc.commit("same pointer", current));
    CHECK_FALSE(doc.commit("unknown clip", removeClip(doc.arrangement(), 999)));
    CHECK_FALSE(doc.commit("same tempo", setTempo(doc.arrangement(), 120.0)));
    CHECK_FALSE(doc.commit("off the tape", insertClip(doc.arrangement(), 0, makeClip(0, -50, 10), doc)));
    CHECK(doc.undoDepth() == 1);
    CHECK(doc.arrangementRevision() == revision);
    CHECK(doc.project().arrangement == current);

    // A null label is taken as an empty one.
    CHECK(doc.commit(nullptr, setSwing(doc.arrangement(), 0.5f)));
    CHECK(std::string(doc.undoLabel()) == "");
}

TEST_CASE("document: an arrangement with null tracks is mended on the way in") {
    Document doc;
    CHECK(doc.commit("clip", insertClip(doc.arrangement(), 0, makeClip(doc.newId(), 0, 100), doc)));
    auto raw = std::make_shared<Arrangement>();   // every track null
    raw->bpm = 100.0;
    CHECK(doc.commit("raw", raw));
    NR_CHECK_VALID(doc.project().arrangement);
    CHECK(doc.arrangement().bpm == 100.0);
    CHECK(doc.undo());
    CHECK(doc.arrangement().tracks[0]->clips.size() == 1);
}

TEST_CASE("document: history keeps at most 200 steps") {
    Document doc;
    for (int i = 1; i <= 250; ++i) {
        REQUIRE(doc.commit("step", setLoop(doc.arrangement(), false, 0, i)));
    }
    CHECK(doc.undoDepth() == 200);
    CHECK(doc.arrangement().loopOut == 250);

    int undone = 0;
    while (doc.undo()) ++undone;
    CHECK(undone == 200);
    // The oldest 50 steps are gone: this is as far back as it goes.
    CHECK(doc.arrangement().loopOut == 50);
    CHECK_FALSE(doc.canUndo());
    CHECK(doc.redoDepth() == 200);

    int redone = 0;
    while (doc.redo()) ++redone;
    CHECK(redone == 200);
    CHECK(doc.arrangement().loopOut == 250);

    // Sound steps count towards the same limit.
    Document mixed;
    for (int i = 1; i <= 150; ++i) {
        REQUIRE(mixed.commit("step", setLoop(mixed.arrangement(), false, 0, i)));
        Sound s;
        s.name = "s" + std::to_string(i);
        mixed.setSound(i % kTracks, s, "sound");
    }
    CHECK(mixed.undoDepth() == 200);
}

TEST_CASE("document: setSound is an undoable step that leaves the arrangement alone") {
    Document doc;
    CHECK(doc.commit("clip", insertClip(doc.arrangement(), 0, makeClip(doc.newId(), 0, 100), doc)));
    const ArrangementPtr arrangement = doc.project().arrangement;
    const uint64_t arrangementRevision = doc.arrangementRevision();
    const uint64_t soundRevision = doc.soundRevision();
    const Sound original = doc.project().sounds[2];
    const Sound glass = patch("glass");

    doc.setSound(2, glass, "load glass");
    CHECK(equal(doc.project().sounds[2], glass));
    CHECK(equal(doc.project().sounds[1], original));
    CHECK(doc.project().arrangement == arrangement);
    CHECK(doc.arrangementRevision() == arrangementRevision);
    CHECK(doc.soundRevision() != soundRevision);
    CHECK(doc.undoDepth() == 2);
    CHECK(std::string(doc.undoLabel()) == "load glass");

    const uint64_t afterLoad = doc.soundRevision();
    CHECK(doc.undo());
    CHECK(equal(doc.project().sounds[2], original));
    CHECK(doc.project().arrangement == arrangement);
    CHECK(doc.arrangementRevision() == arrangementRevision);
    CHECK(doc.soundRevision() != afterLoad);
    CHECK(std::string(doc.redoLabel()) == "load glass");
    CHECK(std::string(doc.undoLabel()) == "clip");

    CHECK(doc.redo());
    CHECK(equal(doc.project().sounds[2], glass));
    CHECK(doc.project().arrangement == arrangement);

    // Loading the sound that is already there is not a step.
    doc.setSound(2, glass, "again");
    CHECK(doc.undoDepth() == 2);
    // Tracks that do not exist are ignored.
    doc.setSound(-1, glass, "nowhere");
    doc.setSound(kTracks, glass, "nowhere");
    CHECK(doc.undoDepth() == 2);
}

TEST_CASE("document: knob changes around a sound step survive undo and redo") {
    Document doc;
    const Sound original = doc.project().sounds[0];
    const Sound glass = patch("glass");
    doc.setSound(0, glass, "load glass");

    // Turn a knob on the loaded sound, then undo and redo: the turned knob comes back.
    doc.setParam(0, kSlotInstrument, 5, 0.875f);
    Sound tweaked = glass;
    tweaked.instrument.params[5] = 0.875f;
    REQUIRE(equal(doc.project().sounds[0], tweaked));
    CHECK(doc.undo());
    CHECK(equal(doc.project().sounds[0], original));
    CHECK(doc.redo());
    CHECK(equal(doc.project().sounds[0], tweaked));

    // And the other way: a knob turned on the old sound after undo is there after redo, undo.
    CHECK(doc.undo());
    doc.setParam(0, kSlotFx1, 1, 0.5f);
    Sound tweakedOriginal = original;
    tweakedOriginal.fx[0].params[1] = 0.5f;
    CHECK(doc.redo());
    CHECK(equal(doc.project().sounds[0], tweaked));
    CHECK(doc.undo());
    CHECK(equal(doc.project().sounds[0], tweakedOriginal));
}

TEST_CASE("document: sound steps and arrangement steps interleave") {
    Document doc;
    const ArrangementPtr a0 = doc.project().arrangement;
    const Sound s0 = doc.project().sounds[4];
    CHECK(doc.commit("A", setLoop(doc.arrangement(), false, 0, 1)));
    const ArrangementPtr a1 = doc.project().arrangement;
    doc.setSound(4, patch("p"), "S");
    CHECK(doc.commit("B", setLoop(doc.arrangement(), false, 0, 2)));
    const ArrangementPtr a2 = doc.project().arrangement;
    CHECK(doc.undoDepth() == 3);

    CHECK(doc.undo());   // B
    CHECK(doc.project().arrangement == a1);
    CHECK(equal(doc.project().sounds[4], patch("p")));
    CHECK(doc.undo());   // S
    CHECK(doc.project().arrangement == a1);
    CHECK(equal(doc.project().sounds[4], s0));
    CHECK(doc.undo());   // A
    CHECK(doc.project().arrangement == a0);
    CHECK_FALSE(doc.undo());

    CHECK(std::string(doc.redoLabel()) == "A");
    CHECK(doc.redo());
    CHECK(std::string(doc.redoLabel()) == "S");
    CHECK(doc.redo());
    CHECK(equal(doc.project().sounds[4], patch("p")));
    CHECK(doc.project().arrangement == a1);
    CHECK(doc.redo());
    CHECK(doc.project().arrangement == a2);

    // A sound step also drops redo steps.
    CHECK(doc.undo());
    CHECK(doc.undo());
    doc.setSound(1, patch("q"), "T");
    CHECK_FALSE(doc.canRedo());
    CHECK(doc.undoDepth() == 2);
}

TEST_CASE("document: setters change things in place, without history") {
    Document doc;
    uint64_t revision = doc.soundRevision();
    const uint64_t arrangementRevision = doc.arrangementRevision();
    auto changed = [&]() {
        const bool moved = doc.soundRevision() != revision;
        revision = doc.soundRevision();
        return moved;
    };

    // One parameter, in each of the four slots.
    doc.setParam(3, kSlotInstrument, 0, 0.5f);
    CHECK(doc.project().sounds[3].instrument.params[0] == 0.5f);
    CHECK(changed());
    doc.setParam(3, kSlotFx1, 31, 0.25f);
    CHECK(doc.project().sounds[3].fx[0].params[31] == 0.25f);
    doc.setParam(3, kSlotFx2, 7, 0.75f);
    CHECK(doc.project().sounds[3].fx[1].params[7] == 0.75f);
    doc.setParam(3, kSlotMod, 9, 1.f);
    CHECK(doc.project().sounds[3].mod.params[9] == 1.f);
    CHECK(changed());
    // Limited to 0..1.
    doc.setParam(3, kSlotInstrument, 1, 7.f);
    CHECK(doc.project().sounds[3].instrument.params[1] == 1.f);
    doc.setParam(3, kSlotInstrument, 1, -7.f);
    CHECK(doc.project().sounds[3].instrument.params[1] == 0.f);
    CHECK(changed());
    // The same value again is not a change, and nonsense is ignored.
    doc.setParam(3, kSlotInstrument, 0, 0.5f);
    doc.setParam(3, kSlotInstrument, 0, std::numeric_limits<float>::quiet_NaN());
    doc.setParam(-1, kSlotInstrument, 0, 0.9f);
    doc.setParam(kTracks, kSlotInstrument, 0, 0.9f);
    doc.setParam(3, kSoundSlots, 0, 0.9f);
    doc.setParam(3, -1, 0, 0.9f);
    doc.setParam(3, kSlotInstrument, kParamsPerModule, 0.9f);
    doc.setParam(3, kSlotInstrument, -1, 0.9f);
    CHECK_FALSE(changed());
    CHECK(doc.project().sounds[3].instrument.params[0] == 0.5f);

    // A whole module.
    ModuleState echo;
    echo.id = "nami.echo";
    echo.params[4] = 0.3f;
    echo.on = false;
    doc.setModule(6, kSlotFx2, echo);
    CHECK(equal(doc.project().sounds[6].fx[1], echo));
    CHECK(changed());
    doc.setModule(6, kSlotFx2, echo);
    doc.setModule(6, 9, echo);
    doc.setModule(99, kSlotFx2, echo);
    CHECK_FALSE(changed());
    doc.setModule(6, kSlotInstrument, echo);
    doc.setModule(6, kSlotMod, echo);
    CHECK(equal(doc.project().sounds[6].instrument, echo));
    CHECK(equal(doc.project().sounds[6].mod, echo));
    CHECK(doc.project().sounds[6].fx[0].id.empty());
    CHECK(changed());

    doc.setSoundName(6, "hull");
    doc.setSoundOctave(6, -2);
    doc.setSoundSurface(6, PlaySurface::Pads);
    CHECK(doc.project().sounds[6].name == "hull");
    CHECK(doc.project().sounds[6].octave == -2);
    CHECK(doc.project().sounds[6].surface == PlaySurface::Pads);
    CHECK(changed());
    doc.setSoundOctave(6, 99);
    CHECK(doc.project().sounds[6].octave == 10);

    Strip strip;
    strip.level = 0.4f;
    strip.pan = 0.1f;
    strip.send[1] = 0.6f;
    strip.mute = true;
    doc.setStrip(1, strip);
    CHECK(equal(doc.project().strips[1], strip));
    CHECK(changed());
    doc.setStrip(1, strip);
    doc.setStrip(8, strip);
    CHECK_FALSE(changed());

    Master master;
    master.fx.id = "nami.room";
    master.eq[3] = 0.9f;
    master.level = 0.5f;
    doc.setMaster(master);
    CHECK(equal(doc.project().master, master));
    CHECK(changed());
    doc.setMaster(master);
    CHECK_FALSE(changed());

    doc.setFocusTrack(5);
    CHECK(doc.project().focusTrack == 5);
    CHECK(changed());
    doc.setFocusTrack(42);
    CHECK(doc.project().focusTrack == kTracks - 1);
    doc.setFocusTrack(-3);
    CHECK(doc.project().focusTrack == 0);

    doc.setTapeRate(-1.5f);
    CHECK(doc.project().tapeRate == -1.5f);
    CHECK(changed());
    doc.setTapeRate(9.f);
    CHECK(doc.project().tapeRate == kMaxTapeRate);
    doc.setTapeRate(-9.f);
    CHECK(doc.project().tapeRate == kMinTapeRate);
    doc.setTapeRate(std::numeric_limits<float>::quiet_NaN());
    CHECK(doc.project().tapeRate == kMinTapeRate);

    doc.setMetronome(0.6f);
    CHECK(doc.project().metronome == 0.6f);
    CHECK(changed());
    doc.setMetronome(3.f);
    CHECK(doc.project().metronome == 1.f);
    CHECK(changed());

    // The name is not something the audio thread plays from.
    doc.setName("Harbour");
    CHECK(doc.project().name == "Harbour");
    CHECK_FALSE(changed());

    // None of that made history or touched the arrangement.
    CHECK_FALSE(doc.canUndo());
    CHECK(doc.arrangementRevision() == arrangementRevision);
}

TEST_CASE("document: moduleSlot names the five slots") {
    Sound s;
    s.instrument.id = "i";
    s.fx[0].id = "a";
    s.fx[1].id = "b";
    s.mod.id = "m";
    s.modB.id = "n";
    CHECK(moduleSlot(s, kSlotInstrument).id == "i");
    CHECK(moduleSlot(s, kSlotFx1).id == "a");
    CHECK(moduleSlot(s, kSlotFx2).id == "b");
    CHECK(moduleSlot(s, kSlotMod).id == "m");
    CHECK(moduleSlot(s, kSlotModB).id == "n");
    CHECK(kSoundSlots == 5);
    CHECK(moduleSlot(s, kSoundSlots).id == "i");   // out of range: the instrument
    const Sound& fixed = s;
    CHECK(&moduleSlot(fixed, kSlotFx2) == &s.fx[1]);
    moduleSlot(s, kSlotMod).on = false;
    CHECK_FALSE(s.mod.on);
}

TEST_CASE("document: the revert point of a sound") {
    Document doc;
    CHECK_FALSE(doc.canRevertSound(0));
    CHECK_FALSE(doc.revertSound(0));

    doc.setSound(0, patch("glass"), "load");
    CHECK_FALSE(doc.canRevertSound(0));   // loading a patch sets the revert point
    doc.setParam(0, kSlotInstrument, 3, 0.99f);
    doc.setSoundName(0, "glass (edited)");
    CHECK(doc.canRevertSound(0));
    const uint64_t revision = doc.soundRevision();
    const int depth = doc.undoDepth();
    CHECK(doc.revertSound(0));
    CHECK(equal(doc.project().sounds[0], patch("glass")));
    CHECK(doc.soundRevision() != revision);
    CHECK(doc.undoDepth() == depth);   // reverting is not a history step
    CHECK_FALSE(doc.revertSound(0));

    // Marking moves the point to where the sound is now.
    doc.setParam(0, kSlotInstrument, 3, 0.5f);
    doc.markRevertPoint(0);
    CHECK_FALSE(doc.canRevertSound(0));
    doc.setParam(0, kSlotInstrument, 3, 0.1f);
    CHECK(doc.revertSound(0));
    CHECK(doc.project().sounds[0].instrument.params[3] == 0.5f);

    // Each track has its own.
    doc.setParam(1, kSlotInstrument, 0, 0.7f);
    CHECK(doc.canRevertSound(1));
    CHECK_FALSE(doc.canRevertSound(0));
    CHECK_FALSE(doc.canRevertSound(-1));
    CHECK_FALSE(doc.revertSound(kTracks));
    doc.markRevertPoint(99);   // ignored

    // Undoing a sound step moves the revert point with it.
    doc.setSound(1, patch("brass"), "load brass");
    CHECK(doc.undo());
    CHECK_FALSE(doc.canRevertSound(1));
}

TEST_CASE("document: newId never repeats, and stays ahead of ids set by hand") {
    Document doc;
    std::set<uint32_t> seen;
    for (int i = 0; i < 1000; ++i) {
        const uint32_t id = doc.newId();
        CHECK(id != 0);
        CHECK(seen.insert(id).second);
    }
    CHECK(doc.project().nextId == 1001);

    CHECK(doc.commit("by hand", insertClip(doc.arrangement(), 0, makeClip(5000, 0, 10), doc)));
    CHECK(doc.newId() > 5000);
    CHECK(doc.commit("region by hand", insertRegion(doc.arrangement(), 0, makeRegion(9000, 1, 0, 10), doc)));
    CHECK(doc.newId() > 9000);
}

TEST_CASE("document: is the id source for edits that cut things in two") {
    Document doc;
    const uint32_t wide = doc.newId();
    CHECK(doc.commit("wide", insertClip(doc.arrangement(), 0, makeClip(wide, 0, 1000), doc)));
    const uint32_t narrow = doc.newId();
    CHECK(doc.commit("narrow", insertClip(doc.arrangement(), 0, makeClip(narrow, 400, 200), doc)));
    NR_CHECK_VALID(doc.project().arrangement);
    const auto& clips = doc.arrangement().tracks[0]->clips;
    REQUIRE(clips.size() == 3);
    CHECK(clips[0]->id == wide);
    CHECK(clips[1]->id == narrow);
    CHECK(clips[2]->id != wide);
    CHECK(clips[2]->id != narrow);
    CHECK(doc.newId() > clips[2]->id);
}

TEST_CASE("document: referencedTakes covers the current arrangement and the whole history") {
    Document doc;
    const TakeId t1 = doc.takes().add(silence(100));
    const TakeId t2 = doc.takes().add(silence(100));
    const TakeId t3 = doc.takes().add(silence(100));
    REQUIRE(t1 == 1);
    REQUIRE(t3 == 3);
    CHECK(doc.referencedTakes().empty());   // takes nothing refers to are not listed

    const uint32_t r1 = doc.newId();
    CHECK(doc.commit("one", insertRegion(doc.arrangement(), 0, makeRegion(r1, t1, 0, 100), doc)));
    CHECK(doc.referencedTakes() == std::vector<TakeId>{t1});
    const uint32_t r2 = doc.newId();
    CHECK(doc.commit("two", insertRegion(doc.arrangement(), 3, makeRegion(r2, t2, 0, 100), doc)));
    CHECK(doc.referencedTakes() == std::vector<TakeId>{t1, t2});

    // Removing a region keeps its take alive: undo could bring it back.
    CHECK(doc.commit("remove one", removeRegion(doc.arrangement(), r1)));
    CHECK(usedTakes(doc.arrangement()) == std::vector<TakeId>{t2});
    CHECK(doc.referencedTakes() == std::vector<TakeId>{t1, t2});

    // Undone steps still hold their takes: redo could bring them back.
    CHECK(doc.undo());
    CHECK(doc.undo());
    CHECK(usedTakes(doc.arrangement()) == std::vector<TakeId>{t1});
    CHECK(doc.referencedTakes() == std::vector<TakeId>{t1, t2});

    // A new commit drops the redo steps, and with them the last mention of take 2.
    CHECK(doc.commit("three", insertRegion(doc.arrangement(), 5, makeRegion(doc.newId(), t3, 0, 100), doc)));
    CHECK(doc.referencedTakes() == std::vector<TakeId>{t1, t3});

    // Once the step that removed take 1's region is older than the history is long, take 1
    // is no longer referred to.
    CHECK(doc.commit("remove one again", removeRegion(doc.arrangement(), r1)));
    CHECK(doc.referencedTakes() == std::vector<TakeId>{t1, t3});
    for (int i = 1; i <= Document::kMaxHistory; ++i) {
        REQUIRE(doc.commit("filler", setLoop(doc.arrangement(), false, 0, i)));
    }
    CHECK(doc.referencedTakes() == std::vector<TakeId>{t3});

    doc.clearHistory();
    CHECK_FALSE(doc.canUndo());
    CHECK(doc.referencedTakes() == std::vector<TakeId>{t3});
    // The store itself is untouched by all this.
    CHECK(doc.takes().ids().size() == 3);
}

TEST_CASE("document: newProject and replaceProject") {
    Document doc;
    doc.takes().add(silence(10));
    doc.setName("old");
    doc.setSound(0, patch("glass"), "load");
    doc.setFocusTrack(3);
    CHECK(doc.commit("clip", insertClip(doc.arrangement(), 0, makeClip(doc.newId(), 0, 100), doc)));
    const uint64_t arrangementRevision = doc.arrangementRevision();
    const uint64_t soundRevision = doc.soundRevision();

    doc.newProject();
    CHECK(doc.project().name == "untitled");
    NR_CHECK_VALID(doc.project().arrangement);
    CHECK(doc.arrangement().tracks[0]->clips.empty());
    CHECK(equal(doc.project().sounds[0], Sound()));
    CHECK(doc.project().focusTrack == 0);
    CHECK(doc.project().nextId == 1);
    CHECK_FALSE(doc.canUndo());
    CHECK_FALSE(doc.canRedo());
    CHECK(doc.takes().ids().empty());
    CHECK(doc.arrangementRevision() != arrangementRevision);
    CHECK(doc.soundRevision() != soundRevision);
    CHECK_FALSE(doc.canRevertSound(0));

    // replaceProject takes what a loader built, and mends what it must.
    SeqIds ids;
    Project p;
    p.name = "loaded";
    p.arrangement = insertClip(*emptyArrangement(), 2, makeClip(40, 0, 100), ids);
    p.arrangement = insertRegion(*p.arrangement, 2, makeRegion(77, 1, 0, 100), ids);
    p.nextId = 5;                 // too low for the ids in use
    p.focusTrack = 99;
    p.tapeRate = 9.f;
    p.metronome = -1.f;
    p.sounds[4] = patch("brass");
    doc.commit("to be forgotten", setSwing(doc.arrangement(), 0.3f));
    const uint64_t before = doc.arrangementRevision();
    doc.replaceProject(p);
    CHECK(doc.project().name == "loaded");
    CHECK(doc.project().arrangement == p.arrangement);
    CHECK(doc.project().nextId == 78);
    CHECK(doc.project().focusTrack == kTracks - 1);
    CHECK(doc.project().tapeRate == kMaxTapeRate);
    CHECK(doc.project().metronome == 0.f);
    CHECK_FALSE(doc.canUndo());
    CHECK(doc.arrangementRevision() != before);
    CHECK_FALSE(doc.canRevertSound(4));
    doc.setParam(4, kSlotInstrument, 0, 0.123f);
    CHECK(doc.revertSound(4));
    CHECK(equal(doc.project().sounds[4], patch("brass")));

    Project hollow;               // no arrangement at all
    doc.replaceProject(hollow);
    REQUIRE(doc.project().arrangement != nullptr);
    NR_CHECK_VALID(doc.project().arrangement);

    Project holes;                // an arrangement with null tracks
    holes.arrangement = std::make_shared<Arrangement>();
    doc.replaceProject(holes);
    NR_CHECK_VALID(doc.project().arrangement);
}
