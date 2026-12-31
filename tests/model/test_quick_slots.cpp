// SPDX-License-Identifier: GPL-3.0-or-later
// A track's quick slots in the document and in the tape file (wave 11), and runs of sound
// changes that are one undo step.
#include <string>

#include "helpers.h"

#include "model/compare.h"
#include "model/document.h"
#include "model/project_io.h"

using namespace nr;
using namespace nrtest;

namespace {

Sound soundOf(const char* name, const char* id, float first) {
    Sound s;
    s.name = name;
    s.instrument.id = id;
    s.instrument.params[0] = first;
    s.fx[1].id = "nami.grotto";
    s.fx[1].params[3] = 0.25f;
    s.mod.id = "nami.buoy";
    s.instrument.depth[1] = 0.3f;
    s.octave = -1;
    return s;
}

std::string without(std::string text, const std::string& key) {
    // Drops every line of `"key": [ ... ]` as the writer lays it out (a member per line).
    for (size_t at; (at = text.find("\"" + key + "\": [")) != std::string::npos;) {
        int depth = 0;
        size_t end = text.find('[', at);
        do {
            if (text[end] == '[' || text[end] == '{') ++depth;
            if (text[end] == ']' || text[end] == '}') --depth;
            ++end;
        } while (depth > 0);
        const size_t comma = text.rfind(',', at);
        text.erase(comma, end - comma);
    }
    return text;
}

}  // namespace

TEST_CASE("quick slots: saved with the tape, format 1, and gone without trace for a build that does not know them") {
    Document doc;
    doc.setSound(2, soundOf("fog bank", "nami.tide", 0.4f), "fog bank");
    const std::string before = projectToJson(doc.project());
    CHECK(before.find("\"quick\"") == std::string::npos);   // a tape without them is written as ever

    Sound kept = soundOf("night ferry", "nami.halyard", 0.7f);
    kept.instrument.sample = "x";
    kept.surface = PlaySurface::Chords;
    kept.perform.slop = 40;
    doc.setQuickSlot(2, 0, &kept);
    doc.setQuickSlot(2, 7, &doc.project().sounds[2]);
    doc.setQuickSlot(5, 3, &kept);
    CHECK(projectFormatFor(doc.project()) == 1);
    const std::string text = projectToJson(doc.project());
    CHECK(text.find("\"format\": 1") != std::string::npos);

    Project back;
    std::string error;
    REQUIRE(projectFromJson(text, &back, &error));
    CHECK(equal(back, doc.project()));
    REQUIRE(back.quick[2][0]);
    CHECK(back.quick[2][0]->name == "night ferry");
    CHECK(back.quick[2][0]->instrument.depth[1] == 0.3f);
    CHECK(back.quick[2][0]->octave == -1);
    // How a track is played is the track's, not the slot's.
    CHECK(back.quick[2][0]->surface == PlaySurface::Keys);
    CHECK(samePerform(back.quick[2][0]->perform, PerformSettings()));
    CHECK_FALSE(back.quick[2][1]);
    REQUIRE(back.quick[2][7]);
    CHECK(equal(back.quick[2][7]->instrument, doc.project().sounds[2].instrument));
    CHECK(back.quick[5][3]);

    // Everything else in the file is what it was: an older build, which skips the key, reads the same tape.
    CHECK(without(text, "quick") == before);
}

TEST_CASE("quick slots: broken entries are empty slots, extra ones are ignored") {
    Document doc;
    const Sound s = soundOf("fog bank", "nami.tide", 0.4f);
    doc.setQuickSlot(0, 1, &s);
    std::string text = projectToJson(doc.project());
    const size_t at = text.find("\"quick\": [");
    REQUIRE(at != std::string::npos);
    text.insert(at + 10, "7, \"x\", {\"id\": 3}, {}, null, null, null,");
    Project back;
    REQUIRE(projectFromJson(text, &back, nullptr));
    for (const SoundPtr& q : back.quick[0]) CHECK_FALSE(q);   // the good one has moved past the eighth
}

TEST_CASE("quick slots: filling and emptying are saved but are not steps; a renamed sample is followed") {
    Document doc;
    Sound s = soundOf("choir", "nami.drift", 0.f);
    s.instrument.sample = "03-vowel";
    const uint64_t rev = doc.soundRevision();
    doc.setQuickSlot(1, 4, &s);
    CHECK(doc.soundRevision() != rev);   // so the tape is saved
    CHECK(doc.undoDepth() == 0);
    doc.setQuickSlot(1, 9, &s);          // no such slot
    doc.setQuickSlot(9, 0, &s);
    doc.renameSample("03-vowel", "ah");
    CHECK(doc.project().quick[1][4]->instrument.sample == "ah");
    doc.setQuickSlot(1, 4, nullptr);
    CHECK_FALSE(doc.project().quick[1][4]);
    doc.setQuickSlot(1, 4, &s);
    doc.newProject();
    CHECK_FALSE(doc.project().quick[1][4]);
}

TEST_CASE("document: a run of sound changes is one undo step") {
    Document doc;
    const Sound a = soundOf("a", "nami.tide", 0.1f), b = soundOf("b", "nami.tide", 0.2f), c = soundOf("c", "nami.tide", 0.3f);
    doc.setSound(0, a, "a");
    const uint32_t run = doc.newRun();
    const uint32_t swaps = doc.soundSwaps(0);
    doc.setSoundInRun(0, b, "slot 1", run);
    CHECK(doc.soundSwaps(0) != swaps);
    doc.setSoundInRun(0, c, "slot 2", run);
    CHECK(doc.undoDepth() == 2);
    CHECK(std::string(doc.undoLabel()) == "slot 2");
    REQUIRE(doc.undo());
    CHECK(equal(doc.project().sounds[0], a));
    REQUIRE(doc.redo());
    CHECK(equal(doc.project().sounds[0], c));

    // Another run, another track, another step in between, or something to redo: a step of its own.
    doc.setSoundInRun(0, b, "x", doc.newRun());
    CHECK(doc.undoDepth() == 3);
    doc.setSoundInRun(1, b, "x", run);
    doc.setSoundInRun(1, c, "x", run);
    CHECK(doc.undoDepth() == 4);
    doc.commit("tempo", setTempo(doc.arrangement(), 90.0));
    doc.setSoundInRun(1, b, "x", run);
    CHECK(doc.undoDepth() == 6);
    doc.undo();
    doc.setSoundInRun(1, a, "x", run);
    CHECK(doc.undoDepth() == 6);

    // Back to where the run began: no step is left.
    const Sound was = doc.project().sounds[3];
    const uint32_t round = doc.newRun();
    doc.setSoundInRun(3, a, "x", round);
    CHECK(doc.undoDepth() == 7);
    doc.setSoundInRun(3, was, "x", round);
    CHECK(doc.undoDepth() == 6);
    CHECK(equal(doc.project().sounds[3], was));
}
