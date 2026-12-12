// SPDX-License-Identifier: GPL-3.0-or-later
// The PATCH page's highlight (wave 9): on coming to the page, changing track, or changing the
// filter, it sits on the track's own patch when the list shows it, instead of keeping its row.
#include <string>

#include "doctest.h"
#include "harness.h"
#include "model/fs.h"
#include "ui/rooms/desk.h"
#include "ui/sound/patch.h"

using namespace nr;
using namespace nrtest;

namespace {

Room& room(Driver& d) { return d.core().desk().current(); }
std::string pageName(Driver& d) { return room(d).model()->pageName(d.studio(), room(d).page); }
std::string highlighted(Driver& d) { return room(d).model()->text(d.studio(), room(d).page, 0, 0); }
std::string filterText(Driver& d) { return room(d).model()->text(d.studio(), room(d).page, 0, 1); }

void goToPage(Driver& d, const char* name) {
    for (int i = 0; i < 12 && pageName(d) != name; ++i) d.tap(Btn::R1);
    REQUIRE(pageName(d) == name);
}

// Puts a shipped patch on a track as loading it would (its sound takes the patch's name).
void putPatch(Driver& d, int track, const Patch& p) {
    Sound snd = d.doc().project().sounds[size_t(track)];
    REQUIRE(applyPatch(p, d.core().registry(), &snd));
    d.doc().setSound(track, snd, p.name.c_str());
    d.frame();
}

// Two shipped Tide patches with a style (so a style filter shows them), the second not right
// after the first in the list.
void twoTidePatches(Driver& d, const PatchLibrary& lib, int* a, int* b) {
    *a = *b = -1;
    for (int i = 0; i < lib.count(); ++i) {
        const Patch& p = lib.at(i).patch;
        if (p.instrument.id != "nami.tide" || p.tags.empty()) continue;
        if (*a < 0) *a = i;
        else if (i > *a + 2) {
            *b = i;
            break;
        }
    }
    REQUIRE(*a >= 0);
    REQUIRE(*b >= 0);
}

}  // namespace

TEST_CASE("patch page: the highlight goes to the track's own patch on a filter change, a track change, and coming back") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    PatchLibrary lib;
    lib.scan(fs::join(NR_ASSET_DIR, "patches"), "", &d.core().registry());
    int a = -1, b = -1;
    twoTidePatches(d, lib, &a, &b);
    const Patch& pa = lib.at(a).patch;
    const Patch& pb = lib.at(b).patch;
    putPatch(d, 0, pa);
    putPatch(d, 1, pb);

    goToPage(d, "patch");
    CHECK(highlighted(d) == pa.name);   // coming to the page (as before)
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    REQUIRE(highlighted(d) != pa.name);

    // The filter: "tide" shows the track's patch, so the highlight goes to it.
    d.tap(Btn::Right);
    REQUIRE(filterText(d) == "tide");
    CHECK(highlighted(d) == pa.name);
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    d.tap(Btn::Left);   // back to all
    REQUIRE(filterText(d) == "all");
    CHECK(highlighted(d) == pa.name);
    // The green stick moves the filter the same way.
    d.tap(Btn::Down);
    d.stick(false, 0.f, 1.f);
    d.frames(3);
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(filterText(d) == "tide");
    CHECK(highlighted(d) == pa.name);

    // Another track: its own patch.
    d.chord(Btn::Menu, Btn::R1);
    REQUIRE(pageName(d) == "patch");
    CHECK(highlighted(d) == pb.name);
    d.tap(Btn::Up);
    d.chord(Btn::Menu, Btn::L1);
    CHECK(highlighted(d) == pa.name);

    // Away to another room and back, still on the PATCH page: on the track's patch again.
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    REQUIRE(highlighted(d) != pa.name);
    d.chord(Btn::Menu, Btn::Right);
    d.chord(Btn::Menu, Btn::Up);
    REQUIRE(pageName(d) == "patch");
    CHECK(highlighted(d) == pa.name);

    // A filter that does not show it ("mine": empty) leaves the list as it is, and back on "all"
    // it is found again.
    d.tap(Btn::Right);
    REQUIRE(filterText(d) == "mine");
    CHECK(highlighted(d) == "none");
    d.tap(Btn::Left);
    d.tap(Btn::Left);
    REQUIRE(filterText(d) == "all");
    CHECK(highlighted(d) == pa.name);
}
