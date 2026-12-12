// SPDX-License-Identifier: GPL-3.0-or-later
// Document::setMasterModule: choosing a bus's effect as an undo step.
#include "doctest.h"

#include "model/compare.h"
#include "model/document.h"
#include "helpers.h"

using namespace nr;

namespace {

ModuleState effect(const char* id, float first) {
    ModuleState m;
    m.id = id;
    m.params[0] = first;
    return m;
}

}  // namespace

TEST_CASE("master steps: a bus's effect changes as one undo step, and only that bus") {
    Document doc;
    Master m;
    m.sendFx[0] = effect("nami.grotto", 0.3f);
    m.sendFx[1] = effect("nami.cove", 0.4f);
    doc.setMaster(m);
    CHECK_FALSE(doc.canUndo());   // setting the master by hand is no step
    const uint64_t rev = doc.soundRevision();

    doc.setMasterModule(1, effect("nami.sluice", 0.5f), "send a");
    CHECK(doc.soundRevision() != rev);
    CHECK(doc.project().master.sendFx[0].id == "nami.sluice");
    CHECK(doc.project().master.sendFx[1].id == "nami.cove");
    REQUIRE(doc.canUndo());
    CHECK(std::string(doc.undoLabel()) == "send a");

    // A knob turned after the swap, on the new effect and elsewhere in the master.
    Master later = doc.project().master;
    later.sendFx[0].params[0] = 0.9f;
    later.eq[1] = 0.8f;
    later.sendReturn[1] = 0.2f;
    doc.setMaster(later);

    CHECK(doc.undo());
    CHECK(equal(doc.project().master.sendFx[0], effect("nami.grotto", 0.3f)));
    CHECK(doc.project().master.eq[1] == 0.8f);         // the rest stays as it is now
    CHECK(doc.project().master.sendReturn[1] == 0.2f);
    CHECK(doc.redo());
    CHECK(doc.project().master.sendFx[0].id == "nami.sluice");
    CHECK(doc.project().master.sendFx[0].params[0] == 0.9f);   // as it was when undo was pressed

    // Each slot is its own: 0 the master effect, 2 send B.
    doc.setMasterModule(0, effect("nami.swell", 0.1f), "master fx");
    doc.setMasterModule(2, ModuleState(), "send b");
    CHECK(doc.project().master.fx.id == "nami.swell");
    CHECK(doc.project().master.sendFx[1].id.empty());
    CHECK(doc.undo());
    CHECK(doc.project().master.sendFx[1].id == "nami.cove");
    CHECK(doc.project().master.fx.id == "nami.swell");
    CHECK(doc.undo());
    CHECK(doc.project().master.fx.id.empty());

    // The same module again, or a slot that is not there, is no step.
    const int depth = doc.undoDepth();
    doc.setMasterModule(1, doc.project().master.sendFx[0], "send a");
    doc.setMasterModule(3, effect("nami.cove", 0.f), "nowhere");
    doc.setMasterModule(-1, effect("nami.cove", 0.f), "nowhere");
    CHECK(doc.undoDepth() == depth);

    // It mixes with the other kinds of step; and a new project forgets it.
    REQUIRE(doc.commit("loop", setLoop(doc.arrangement(), true, 0, 3840)));
    CHECK(doc.undo());
    CHECK(doc.undo());
    CHECK(doc.project().master.sendFx[0].id == "nami.grotto");
    doc.newProject();
    CHECK_FALSE(doc.canUndo());
    CHECK(doc.project().master.sendFx[0].id.empty());
}
