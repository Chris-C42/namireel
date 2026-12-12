// SPDX-License-Identifier: GPL-3.0-or-later
// Modulation in the model: depths in ModuleState, Document::setDepth, and the project file,
// which writes them only when there are any so tapes without modulation are saved as before.
#include <limits>
#include <string>

#include "doctest.h"
#include "model/compare.h"
#include "model/document.h"
#include "model/project_io.h"

using namespace nr;

namespace {

Project withSounds() {
    Project p;
    p.arrangement = emptyArrangement();
    p.sounds[0].instrument.id = "nami.tide";
    p.sounds[0].instrument.params[1] = 0.6f;
    p.sounds[0].fx[0].id = "nami.cove";
    p.sounds[3].mod.id = "nami.buoy";
    p.sounds[3].mod.params[0] = 0.25f;
    return p;
}

}  // namespace

TEST_CASE("mod io: no depths, no \"depth\" key; with depths, they come back exactly") {
    Project p = withSounds();
    const std::string plain = projectToJson(p);
    CHECK(plain.find("\"depth\"") == std::string::npos);

    p.sounds[0].instrument.depth[1] = 0.35f;
    p.sounds[0].instrument.depth[31] = -1.f;
    p.sounds[0].fx[0].depth[2] = 0.125f;
    const std::string text = projectToJson(p);
    CHECK(text.find("\"depth\"") != std::string::npos);
    Project back;
    std::string error;
    REQUIRE(projectFromJson(text, &back, &error));
    CHECK(back.sounds[0].instrument.depth == p.sounds[0].instrument.depth);
    CHECK(back.sounds[0].fx[0].depth == p.sounds[0].fx[0].depth);
    CHECK(back.sounds[3].mod.id == "nami.buoy");
    CHECK(back.sounds[3].mod.params[0] == 0.25f);
    for (int t = 0; t < kTracks; ++t) CHECK(equal(back.sounds[(size_t)t], p.sounds[(size_t)t]));
    // Written again, the same text.
    CHECK(projectToJson(back) == text);
}

TEST_CASE("mod io: a file from before modulation loads with no depths; odd depths are mended") {
    Project p = withSounds();
    p.sounds[3].mod = ModuleState();
    const std::string old = projectToJson(p);   // what an older build wrote: no depths, no source
    Project back;
    REQUIRE(projectFromJson(old, &back));
    for (const Sound& s : back.sounds) {
        CHECK(s.mod.id.empty());
        for (float d : s.instrument.depth) CHECK(d == 0.f);
        for (float d : s.fx[0].depth) CHECK(d == 0.f);
        for (float d : s.fx[1].depth) CHECK(d == 0.f);
    }
    CHECK(projectToJson(back) == old);

    // A hand-edited file: too few depths, out of range, and not numbers.
    std::string edited = old;
    const size_t tide = edited.find("\"nami.tide\"");
    REQUIRE(tide != std::string::npos);
    const size_t at = edited.find("\"params\": [", tide);
    REQUIRE(at != std::string::npos);
    edited.insert(at, "\"depth\": [0.5, 7, -9, \"x\", null], ");
    Project mended;
    REQUIRE(projectFromJson(edited, &mended));
    const auto& d = mended.sounds[0].instrument.depth;
    CHECK(d[0] == 0.5f);
    CHECK(d[1] == 1.f);
    CHECK(d[2] == -1.f);
    CHECK(d[3] == 0.f);
    CHECK(d[4] == 0.f);
    CHECK(d[5] == 0.f);
}

TEST_CASE("mod io: Document::setDepth is limited, needs an instrument or effect slot, and adds no step") {
    Document doc;
    const uint64_t rev = doc.soundRevision();
    doc.setDepth(2, kSlotFx2, 7, 0.4f);
    CHECK(doc.project().sounds[2].fx[1].depth[7] == 0.4f);
    CHECK(doc.soundRevision() != rev);
    CHECK_FALSE(doc.canUndo());
    doc.setDepth(2, kSlotInstrument, 0, 3.f);
    CHECK(doc.project().sounds[2].instrument.depth[0] == 1.f);
    doc.setDepth(2, kSlotInstrument, 0, -3.f);
    CHECK(doc.project().sounds[2].instrument.depth[0] == -1.f);
    const uint64_t rev2 = doc.soundRevision();
    doc.setDepth(2, kSlotMod, 0, 0.5f);       // a source has no depths of its own
    doc.setDepth(9, kSlotInstrument, 0, 0.5f);
    doc.setDepth(2, kSlotInstrument, 32, 0.5f);
    doc.setDepth(2, kSlotInstrument, 1, std::numeric_limits<float>::quiet_NaN());
    doc.setDepth(2, kSlotInstrument, 0, -1.f);   // no change
    CHECK(doc.soundRevision() == rev2);
    CHECK(doc.project().sounds[2].mod.depth[0] == 0.f);
    CHECK(doc.project().sounds[2].instrument.depth[1] == 0.f);
    // A depth makes the sound different, for undo and revert alike.
    Sound s = doc.project().sounds[2];
    CHECK(equal(s, doc.project().sounds[2]));
    s.instrument.depth[5] = 0.1f;
    CHECK_FALSE(equal(s, doc.project().sounds[2]));
}

// ---- the second source ----

TEST_CASE("mod io: source B, its depths, and B's depths on A go round the file; one-source files are untouched") {
    Project p = withSounds();
    p.sounds[0].instrument.depth[1] = 0.35f;
    const std::string one = projectToJson(p);   // one source: what wave 4 wrote
    CHECK(one.find("\"modB\"") == std::string::npos);
    CHECK(one.find("\"depthB\"") == std::string::npos);
    Project oneBack;
    REQUIRE(projectFromJson(one, &oneBack));
    for (const Sound& s : oneBack.sounds) {
        CHECK(s.modB.id.empty());
        CHECK(s.modB.on);
        for (const ModuleState* m : {&s.instrument, &s.fx[0], &s.fx[1], &s.mod, &s.modB})
            for (float d : m->depthB) CHECK(d == 0.f);
    }
    CHECK(oneBack.sounds[3].mod.id == "nami.buoy");   // the one source is A, as it was
    CHECK(projectToJson(oneBack) == one);

    p.sounds[3].modB.id = "nami.gull";
    p.sounds[3].modB.params[2] = 0.75f;
    p.sounds[3].modB.on = false;
    p.sounds[0].instrument.depthB[1] = -0.5f;
    p.sounds[0].fx[0].depthB[31] = 1.f;
    p.sounds[3].mod.depthB[0] = 0.25f;   // B moves A's rate
    const std::string two = projectToJson(p);
    CHECK(two.find("\"modB\"") != std::string::npos);
    CHECK(two.find("\"depthB\"") != std::string::npos);
    Project back;
    REQUIRE(projectFromJson(two, &back));
    for (int t = 0; t < kTracks; ++t) CHECK(equal(back.sounds[(size_t)t], p.sounds[(size_t)t]));
    CHECK(back.sounds[3].modB.id == "nami.gull");
    CHECK_FALSE(back.sounds[3].modB.on);
    CHECK(back.sounds[3].mod.depthB[0] == 0.25f);
    CHECK(projectToJson(back) == two);

    // Mended like the first source's: too few, out of range, not numbers.
    std::string edited = one;
    const size_t at = edited.find("\"params\": [", edited.find("\"nami.tide\""));
    REQUIRE(at != std::string::npos);
    edited.insert(at, "\"depthB\": [-0.5, 4, \"x\"], ");
    Project mended;
    REQUIRE(projectFromJson(edited, &mended));
    CHECK(mended.sounds[0].instrument.depthB[0] == -0.5f);
    CHECK(mended.sounds[0].instrument.depthB[1] == 1.f);
    CHECK(mended.sounds[0].instrument.depthB[2] == 0.f);
    CHECK(mended.sounds[0].instrument.depthB[3] == 0.f);
}

TEST_CASE("mod io: Document::setDepth for B reaches the instrument, the effects, and A; nothing reaches B") {
    Document doc;
    doc.setDepth(1, kSlotFx1, 3, 0.4f, kModB);
    CHECK(doc.project().sounds[1].fx[0].depthB[3] == 0.4f);
    CHECK(doc.project().sounds[1].fx[0].depth[3] == 0.f);   // A's own stays
    doc.setDepth(1, kSlotMod, 0, -0.6f, kModB);              // B moves A's rate
    CHECK(doc.project().sounds[1].mod.depthB[0] == -0.6f);
    const uint64_t rev = doc.soundRevision();
    doc.setDepth(1, kSlotModB, 0, 0.5f, kModB);   // B cannot move itself
    doc.setDepth(1, kSlotModB, 0, 0.5f, kModA);   // and A cannot move B
    doc.setDepth(1, kSlotMod, 0, 0.5f, kModA);    // nor itself
    doc.setDepth(1, kSlotFx1, 3, 0.5f, 2);        // there is no third source
    CHECK(doc.soundRevision() == rev);
    CHECK(doc.project().sounds[1].modB.depth[0] == 0.f);
    CHECK(doc.project().sounds[1].modB.depthB[0] == 0.f);
    CHECK(doc.project().sounds[1].mod.depth[0] == 0.f);
    CHECK_FALSE(doc.canUndo());
    // B's depths make a sound different too.
    Sound s = doc.project().sounds[1];
    s.instrument.depthB[2] = 0.1f;
    CHECK_FALSE(equal(s, doc.project().sounds[1]));
    s = doc.project().sounds[1];
    s.modB.id = "nami.wake";
    CHECK_FALSE(equal(s, doc.project().sounds[1]));
}
