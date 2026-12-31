// SPDX-License-Identifier: GPL-3.0-or-later
// The SOUND room's lists and patches through the real app: the pick list on Select, Drift's
// sample names and sample list, the PATCH page (loading, saving, deleting, renaming), and the
// quick step.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "doctest.h"
#include "engines/inst/drift.h"
#include "engines/tide.h"
#include "harness.h"
#include "model/document.h"
#include "model/fs.h"
#include "ui/kit/chrome.h"
#include "ui/kit/keyboard.h"
#include "ui/rooms/desk.h"
#include "ui/sound/patch.h"

using namespace nr;
using namespace nrtest;

namespace {

// A canvas that remembers every string drawn in the last frame.
class TextCanvas : public NullCanvas {
public:
    void text(float x, float y, const char* s, Font f, float size, Color c, int align, float spacing) override {
        NullCanvas::text(x, y, s, f, size, c, align, spacing);
        seen.push_back(s ? s : "");
    }
    bool has(const std::string& s) const {
        for (const std::string& t : seen)
            if (t == s) return true;
        return false;
    }
    std::vector<std::string> seen;
};

// One frame; true when it drew `text` anywhere.
bool frameShows(Driver& d, TextCanvas& tc, const char* text) {
    tc.seen.clear();
    d.frame();
    return tc.has(text);
}

Room& room(Driver& d) { return d.core().desk().current(); }
std::string pageName(Driver& d) { return room(d).model()->pageName(d.studio(), room(d).page); }
std::string cellText(Driver& d, int hue) { return room(d).model()->text(d.studio(), room(d).page, 0, hue); }
int cellSteps(Driver& d, int hue) { return room(d).model()->cell(d.studio(), room(d).page, 0, hue).steps; }
const Sound& sound(Driver& d, int track = 0) { return d.doc().project().sounds[(size_t)track]; }

void goToPage(Driver& d, const char* name) {
    for (int i = 0; i < 12 && pageName(d) != name; ++i) d.tap(Btn::R1);
    REQUIRE(pageName(d) == name);
}

// The shipped patches, in the order the app lists them.
const PatchLibrary& shipped(Driver& d) {
    static PatchLibrary lib;
    lib.scan(fs::join(NR_ASSET_DIR, "patches"), "", &d.core().registry());
    REQUIRE(lib.count() > 8);
    return lib;
}

int findPatch(const PatchLibrary& lib, const char* name) {
    for (int i = 0; i < lib.count(); ++i)
        if (lib.at(i).patch.name == name) return i;
    FAIL("no shipped patch named " << name);
    return -1;
}

void highlight(Driver& d, int position) {
    for (int i = 0; i < 120; ++i) d.tap(Btn::Up);   // past the top of any list the shipped patches make
    for (int i = 0; i < position; ++i) d.tap(Btn::Down);
}

std::vector<std::string> jsonFiles(const std::string& dir) {
    std::vector<std::string> names, out;
    fs::listDir(dir, &names);
    for (const std::string& n : names)
        if (n.size() > 5 && n.compare(n.size() - 5, 5, ".json") == 0) out.push_back(n);
    return out;
}

// What the hint bar says for a key: its caption, then " / hold: " and what a hold does.
std::string hintFor(Driver& d, const char* key) {
    std::vector<kit::Hint> hints;
    d.core().desk().hints(hints);
    for (const kit::Hint& h : hints)
        if (h.keyCount > 0 && h.keys[0].kind == kit::HintKey::Cap && h.keys[0].name == key)
            return h.held.empty() ? h.caption : h.caption + " / hold: " + h.held;
    return "";
}

// The rename keyboard is up: R1 says "done".
bool typing(Driver& d) { return hintFor(d, "R1") == "done"; }

// Text as the keyboard and the small capitals draw it.
std::string shout(std::string s) {
    for (char& ch : s)
        if (ch >= 'a' && ch <= 'z') ch = char(ch - 'a' + 'A');
    return s;
}

// Where the keyboard's highlight is. It opens on 'q' (ui/kit/keyboard.h).
struct KeyAt {
    int row = 1, col = 0;
};

// Types as a player would: the D-pad to each key, then A; X for a space.
void typeOn(Driver& d, KeyAt& at, const std::string& text) {
    for (char ch : text) {
        if (ch == ' ') {
            d.tap(Btn::X);
            continue;
        }
        int row = -1, col = -1;
        for (int r = 0; r < kit::Keyboard::kRows && row < 0; ++r) {
            for (int c = 0; c < kit::Keyboard::kCols && row < 0; ++c) {
                if (kit::Keyboard::keyAt(r, c) != ch) continue;
                row = r;
                col = c;
            }
        }
        REQUIRE(row >= 0);
        for (; at.row < row; ++at.row) d.tap(Btn::Down);
        for (; at.row > row; --at.row) d.tap(Btn::Up);
        for (; at.col < col; ++at.col) d.tap(Btn::Right);
        for (; at.col > col; --at.col) d.tap(Btn::Left);
        d.tap(Btn::A);
    }
}

// B on the keyboard rubs out one letter a tap.
void clearName(Driver& d, size_t letters) {
    for (size_t i = 0; i < letters; ++i) d.tap(Btn::B);
}

}  // namespace

// ---- the pick list ----

TEST_CASE("pick list: Select held alone brings up the slot's modules after a moment; the band and hints stay") {
    TempDir dir;
    Driver d(dir.path);
    TextCanvas tc;
    d.target = &tc;
    d.frames(2);
    CHECK_FALSE(frameShows(d, tc, "Halyard"));
    d.down(Btn::Select);
    // Not at once: Select is also half of redo and of reset.
    bool early = false;
    for (int i = 0; i < 18; ++i) early = frameShows(d, tc, "Halyard") || early;   // 0.3 s
    CHECK_FALSE(early);
    d.frames(10);
    CHECK(frameShows(d, tc, "Halyard"));
    CHECK(tc.has("Tide"));
    CHECK(tc.has("Drift"));
    CHECK(tc.has("Shingle"));
    CHECK(tc.has("SHAPE"));   // the parameter band is still there
    CHECK(tc.has("REDO"));    // and the hint bar, showing the Select layer
    CHECK(tc.has("none"));    // no patch on the track yet
    CHECK(sound(d).instrument.id == "nami.tide");   // looking changes nothing
    d.up(Btn::Select);
    CHECK_FALSE(frameShows(d, tc, "Halyard"));
}

TEST_CASE("pick list: redo, reset, and the other Select chords never flash it") {
    TempDir dir;
    Driver d(dir.path);
    TextCanvas tc;
    d.target = &tc;
    d.frames(2);

    // Select, a moment to reach F2, redo, then Select held on well past the delay.
    d.down(Btn::Select);
    d.frames(12);
    d.down(Btn::F2);
    d.frame();
    d.up(Btn::F2);
    bool shown = false;
    for (int i = 0; i < 40; ++i) shown = frameShows(d, tc, "Halyard") || shown;
    CHECK_FALSE(shown);
    d.up(Btn::Select);
    d.frames(2);

    // Select + Y: reset blue.
    d.doc().setParam(0, kSlotInstrument, Tide::kShape, 0.9f);
    d.down(Btn::Select);
    d.frames(12);
    d.down(Btn::Y);
    d.frame();
    d.up(Btn::Y);
    for (int i = 0; i < 40; ++i) shown = frameShows(d, tc, "Halyard") || shown;
    CHECK_FALSE(shown);
    CHECK(sound(d).instrument.params[Tide::kShape] == doctest::Approx(Tide::moduleInfo().pages[0].main[0].def));
    d.up(Btn::Select);
    d.frames(2);

    // Both in the same frame.
    d.down(Btn::Select);
    d.down(Btn::F2);
    d.frame();
    d.up(Btn::F2);
    for (int i = 0; i < 40; ++i) shown = frameShows(d, tc, "Halyard") || shown;
    CHECK_FALSE(shown);
    d.up(Btn::Select);
    d.frames(2);

    // And Start (Select + Start belongs to front ends).
    d.down(Btn::Select);
    d.frames(6);
    d.down(Btn::Start);
    for (int i = 0; i < 40; ++i) shown = frameShows(d, tc, "Halyard") || shown;
    d.up(Btn::Start);
    d.up(Btn::Select);
    d.frame();
    CHECK_FALSE(shown);
}

TEST_CASE("pick list: Select + D-pad brings it up at once and swaps, one undo step each") {
    TempDir dir;
    Driver d(dir.path);
    TextCanvas tc;
    d.target = &tc;
    d.frames(2);
    d.down(Btn::Select);
    d.frame();
    const int depth = d.doc().undoDepth();
    d.down(Btn::Up);
    CHECK(frameShows(d, tc, "Halyard"));   // in the very frame of the press
    d.up(Btn::Up);
    d.frame();
    CHECK(sound(d).instrument.id == "nami.halyard");
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK(std::string(d.doc().undoLabel()) == "instrument");
    d.tap(Btn::Down);
    CHECK(sound(d).instrument.id == "nami.tide");
    CHECK(d.doc().undoDepth() == depth + 2);
    d.up(Btn::Select);
    d.frame();

    // FX 1: nothing, then every effect.
    goToPage(d, "fx 1");
    d.down(Btn::Select);
    d.frames(30);
    CHECK(frameShows(d, tc, "Cove"));
    CHECK(tc.has("empty"));
    CHECK(tc.has("Grotto"));
    CHECK(tc.has("Barnacle"));
    CHECK_FALSE(tc.has("Halyard"));
    d.tap(Btn::Down);
    CHECK(sound(d).fx[0].id.empty());
    CHECK(frameShows(d, tc, "empty"));
    d.up(Btn::Select);
    d.frame();
}

// ---- Drift's samples ----

TEST_CASE("sample names: Drift's SAMPLE cell names the sample, and an empty slot says so") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    d.chord(Btn::Select, Btn::Up);
    d.chord(Btn::Select, Btn::Up);
    REQUIRE(sound(d).instrument.id == "nami.drift");
    REQUIRE(pageName(d) == "engine");
    CHECK(cellText(d, 0) == "tine");   // "01-tine" without its ordering number
    d.doc().setParam(0, kSlotInstrument, Drift::kSample, 3.f / 31.f);
    CHECK(cellText(d, 0) == "glass");
    d.doc().setParam(0, kSlotInstrument, Drift::kSample, 20.f / 31.f);
    CHECK(cellText(d, 0) == "empty");
    CHECK(cellText(d, 1) == "0 %");   // the other cells are as they were
}

TEST_CASE("sample list: up while SAMPLE moves and for a moment after, with the sample's outline") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    TextCanvas tc;
    d.target = &tc;
    d.chord(Btn::Select, Btn::Up);
    d.chord(Btn::Select, Btn::Up);
    REQUIRE(sound(d).instrument.id == "nami.drift");
    d.frames(90);   // the pick list and the swap's message are gone
    CHECK_FALSE(frameShows(d, tc, "SAMPLES"));

    // The blue stick: the list comes up as soon as it is pushed, and its highlight moves; the
    // sound keeps its own sample until A chooses (wave 7).
    d.stick(false, 1.f, 0.f);
    CHECK(frameShows(d, tc, "SAMPLES"));
    CHECK(tc.has("chiff"));
    d.frames(6);
    d.stick(false, 0.f, 0.f);
    CHECK(stepOf(sound(d).instrument.params[Drift::kSample], 32) == 0);
    const std::string chosen = cellText(d, 0);
    CHECK(chosen != "tine");
    d.frames(120);   // while a sample is being chosen, the list stays up
    CHECK(frameShows(d, tc, "SAMPLES"));
    d.tap(Btn::A);   // use it
    CHECK(stepOf(sound(d).instrument.params[Drift::kSample], 32) >= 1);
    CHECK(cellText(d, 0) == chosen);
    d.frames(30);   // half a second after: still up
    CHECK(frameShows(d, tc, "SAMPLES"));
    d.frames(60);
    CHECK_FALSE(frameShows(d, tc, "SAMPLES"));

    // The D-pad's nudge of the last-touched cell (blue) brings it up as well; B goes back to
    // the sound's own sample, and the list goes after its moment.
    d.tap(Btn::Right);
    CHECK(frameShows(d, tc, "SAMPLES"));
    CHECK(cellText(d, 0) != chosen);
    d.tap(Btn::B);
    CHECK(cellText(d, 0) == chosen);
    d.frames(90);
    CHECK_FALSE(frameShows(d, tc, "SAMPLES"));

    // Not on the AMP page.
    d.tap(Btn::R1);
    REQUIRE(pageName(d) == "amp");
    d.stick(false, 1.f, 0.f);
    bool shown = false;
    for (int i = 0; i < 10; ++i) shown = frameShows(d, tc, "SAMPLES") || shown;
    d.stick(false, 0.f, 0.f);
    CHECK_FALSE(shown);
}

// ---- the PATCH page ----

TEST_CASE("patch page: the last page, after FX 2 and the two MOD pages; every other page keeps its place") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    d.frames(2);
    PageModel* m = room(d).model();
    REQUIRE(m->pageCount(d.studio()) == 7);
    const char* names[7] = {"engine", "amp", "fx 1", "fx 2", "mod a", "mod b", "patch"};
    for (int i = 0; i < 7; ++i) CHECK(m->pageName(d.studio(), i) == names[i]);
    // The cells: blue picks the patch, green the filter, white the quick slot; no second row.
    CHECK(std::string(m->cell(d.studio(), 6, 0, 0).name) == "patch");
    CHECK(std::string(m->cell(d.studio(), 6, 0, 1).name) == "filter");
    CHECK(std::string(m->cell(d.studio(), 6, 0, 2).name) == "slot");
    CHECK(m->cell(d.studio(), 6, 0, 3).name == nullptr);
    CHECK(m->cell(d.studio(), 6, 1, 0).name == nullptr);
}

TEST_CASE("patch page: the D-pad moves the highlight, A loads it as one undo step named after it") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    const PatchLibrary& lib = shipped(d);
    goToPage(d, "patch");
    CHECK(cellSteps(d, 0) == lib.count());
    CHECK(cellText(d, 0) == lib.at(0).patch.name);
    d.tap(Btn::Down);
    CHECK(cellText(d, 0) == lib.at(1).patch.name);
    d.tap(Btn::Up);
    d.tap(Btn::Up);   // the top stays the top
    CHECK(cellText(d, 0) == lib.at(0).patch.name);
    d.tap(Btn::Down);
    d.tap(Btn::Down);
    const Patch& p = lib.at(2).patch;
    REQUIRE(cellText(d, 0) == p.name);

    const int depth = d.doc().undoDepth();
    d.tap(Btn::A);
    CHECK(d.doc().undoDepth() == depth + 1);
    CHECK(d.doc().undoLabel() == p.name);
    Sound want = sound(d);
    REQUIRE(applyPatch(p, d.core().registry(), &want));
    CHECK(sameSound(sound(d), want));
    CHECK(sound(d).name == p.name);
    CHECK(pageName(d) == "patch");   // the room stays on the list
    // Loading it again changes nothing and adds no step.
    d.tap(Btn::A);
    CHECK(d.doc().undoDepth() == depth + 1);

    d.tap(Btn::F2);
    CHECK(sound(d).instrument.id == "nami.tide");
    CHECK(sound(d).name.empty());
    CHECK(pageName(d) == "patch");

    // A patch with another instrument (one page fewer): the room stays on PATCH, through undo
    // too.
    const int kit = findPatch(lib, "dust jar");
    highlight(d, kit);
    REQUIRE(cellText(d, 0) == "dust jar");
    d.tap(Btn::A);
    CHECK(sound(d).instrument.id == "nami.shingle");
    CHECK(pageName(d) == "patch");
    CHECK(room(d).page == room(d).model()->pageCount(d.studio()) - 1);
    d.tap(Btn::F2);
    CHECK(sound(d).instrument.id == "nami.tide");
    CHECK(pageName(d) == "patch");
}

TEST_CASE("patch page: loading is heard at once, trying it with L2 held") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    const PatchLibrary& lib = shipped(d);
    goToPage(d, "patch");
    highlight(d, findPatch(lib, "dust jar"));
    d.tap(Btn::A);
    REQUIRE(sound(d).name == "dust jar");
    d.frames(10);
    const int64_t t0 = d.heardFrames();
    CHECK(peakAbs(d.audio(), t0 - 8000, t0) < 1e-4);   // quiet before
    d.down(Btn::L2);
    d.frame();
    d.down(Btn::Down);   // pad 1: the kick
    d.frames(12);
    d.up(Btn::Down);
    d.up(Btn::L2);
    d.frame();
    CHECK(peakAbs(d.audio(), t0, d.heardFrames()) > 0.05);
    CHECK(pageName(d) == "patch");
}

TEST_CASE("patch page: left / right and the green cell filter the list") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    const PatchLibrary& lib = shipped(d);
    goToPage(d, "patch");
    CHECK(cellText(d, 1) == "all");
    d.tap(Btn::Right);
    CHECK(cellText(d, 1) == "tide");   // this instrument, by name
    int tides = 0;
    for (int i = 0; i < lib.count(); ++i) tides += lib.at(i).patch.instrument.id == "nami.tide" ? 1 : 0;
    CHECK(cellSteps(d, 0) == tides);
    d.tap(Btn::Right);
    CHECK(cellText(d, 1) == "mine");
    CHECK(cellText(d, 0) == "none");
    d.tap(Btn::Right);
    CHECK(cellText(d, 1) == "lo-fi");
    int lofi = 0;
    for (int i = 0; i < lib.count(); ++i) lofi += patchHasStyle(lib.at(i).patch, 0) ? 1 : 0;
    CHECK(lofi >= 7);
    CHECK(cellSteps(d, 0) == lofi);
    CHECK(patchHasStyle(lib.at(findPatch(lib, cellText(d, 0).c_str())).patch, 0));
    for (int i = 0; i < 3; ++i) d.tap(Btn::Left);
    CHECK(cellText(d, 1) == "all");
    d.tap(Btn::Left);   // wraps round
    CHECK(cellText(d, 1) == "hip-hop");

    // The green stick does the same, one filter a push.
    d.stick(false, 0.f, 1.f);
    d.frames(3);
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(cellText(d, 1) == "all");
    d.stick(false, 0.f, -1.f);
    d.frames(3);
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(cellText(d, 1) == "hip-hop");
    // Select + X renames on this page (a shipped patch: refused), so green is not reset by it.
    d.chord(Btn::Select, Btn::X);
    CHECK(cellText(d, 1) == "hip-hop");
    // Select + Y still puts blue, the highlight, back at the top.
    d.tap(Btn::Down);
    REQUIRE(room(d).model()->norm(d.studio(), room(d).page, 0, 0) > 0.f);
    d.chord(Btn::Select, Btn::Y);
    CHECK(room(d).model()->norm(d.studio(), room(d).page, 0, 0) == 0.f);
}

TEST_CASE("patch page: X keeps the track's sound as a new patch in the player's folder") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    goToPage(d, "patch");
    for (int i = 0; i < 3; ++i) d.tap(Btn::Right);
    REQUIRE(cellText(d, 1) == "lo-fi");
    d.doc().setParam(0, kSlotInstrument, Tide::kCutoff, 0.123f);
    d.frame();
    const int depth = d.doc().undoDepth();
    const std::string folder = fs::join(dir.path, "patches");
    CHECK_FALSE(fs::isDir(folder));

    d.tap(Btn::X);
    std::vector<std::string> files = jsonFiles(folder);
    REQUIRE(files.size() == 1);
    Patch saved;
    REQUIRE(readPatchFile(fs::join(folder, files[0]), &saved));
    Sound back = sound(d);
    REQUIRE(applyPatch(saved, d.core().registry(), &back));
    CHECK(sameSound(back, sound(d)));
    const std::string name = sound(d).name;
    CHECK(name == saved.name);
    CHECK(std::count(name.begin(), name.end(), ' ') == 1);   // two words
    CHECK(d.doc().undoDepth() == depth);   // not an undo step
    // A style filter would hide it: the list shows the player's own, with it highlighted.
    CHECK(cellText(d, 1) == "mine");
    CHECK(cellText(d, 0) == name);

    // The same sound again: the same words, numbered.
    d.tap(Btn::X);
    CHECK(jsonFiles(folder).size() == 2);
    CHECK(sound(d).name == name + " 2");
    CHECK(cellText(d, 0) == name + " 2");
    CHECK(cellSteps(d, 0) == 2);
}

TEST_CASE("patch page: B held for half a second deletes the player's own patch; a tap only says so") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    TextCanvas tc;
    d.target = &tc;
    const PatchLibrary& lib = shipped(d);
    goToPage(d, "patch");
    const std::string folder = fs::join(dir.path, "patches");
    d.tap(Btn::X);
    REQUIRE(jsonFiles(folder).size() == 1);
    const std::string name = cellText(d, 0);
    CHECK(hintFor(d, "B") == " / hold: delete");
    CHECK(hintFor(d, "L2").empty());   // "try" makes way for it, so F2's undo keeps its place
    CHECK(hintFor(d, "F2") == "undo");

    // A tap: nothing but a word about holding. Taps do not add up, as two presses once did.
    d.tap(Btn::B);
    CHECK(jsonFiles(folder).size() == 1);
    CHECK(d.studio().flash == "hold to delete " + name);
    d.tap(Btn::B);
    d.tap(Btn::B);
    CHECK(jsonFiles(folder).size() == 1);

    // Held most of the way and let go: still there. Meanwhile the ring fills and says so.
    d.down(Btn::B);
    d.frames(20);
    CHECK(hintFor(d, "B") == "keep holding / hold: delete");
    CHECK(frameShows(d, tc, "KEEP HOLDING B TO DELETE IT"));
    d.up(Btn::B);
    d.frame();
    CHECK(jsonFiles(folder).size() == 1);
    CHECK_FALSE(frameShows(d, tc, "KEEP HOLDING B TO DELETE IT"));
    CHECK(hintFor(d, "B") == " / hold: delete");

    // Moving the highlight calls it off, and so does leaving the page.
    d.down(Btn::B);
    d.frames(10);
    d.tap(Btn::Up);
    d.frames(40);
    d.up(Btn::B);
    d.frame();
    CHECK(jsonFiles(folder).size() == 1);
    d.tap(Btn::Down);
    REQUIRE(cellText(d, 0) == name);
    d.down(Btn::B);
    d.frames(10);
    d.tap(Btn::L1);
    d.frames(40);
    d.up(Btn::B);
    d.frame();
    CHECK(jsonFiles(folder).size() == 1);
    d.tap(Btn::R1);
    REQUIRE(pageName(d) == "patch");
    REQUIRE(cellText(d, 0) == name);

    // Held through: gone, file and all, and the highlight goes to a neighbour.
    d.hold(Btn::B);
    CHECK(jsonFiles(folder).empty());
    CHECK(d.studio().flash == "deleted " + name);
    CHECK(cellText(d, 0) != name);

    // Shipped patches stay, however long B is held, and the hint does not offer it.
    highlight(d, 0);
    REQUIRE(cellText(d, 0) == lib.at(0).patch.name);
    CHECK(hintFor(d, "B").empty());
    CHECK(hintFor(d, "L2") == "try");
    const size_t before = jsonFiles(fs::join(NR_ASSET_DIR, "patches")).size();
    d.hold(Btn::B, 60);
    CHECK(d.studio().flash == "shipped patches stay");
    CHECK(jsonFiles(fs::join(NR_ASSET_DIR, "patches")).size() == before);
    CHECK(cellText(d, 0) == lib.at(0).patch.name);
}

TEST_CASE("patch page: Select + X renames the player's own patch on the keyboard; the file and the tracks follow") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    TextCanvas tc;
    d.target = &tc;
    goToPage(d, "patch");
    const std::string folder = fs::join(dir.path, "patches");
    d.tap(Btn::X);
    const std::string name = sound(d).name;
    REQUIRE(cellText(d, 0) == name);
    REQUIRE(jsonFiles(folder) == std::vector<std::string>({patchFileName(name)}));
    // Another track carries it as well; a third has a patch of its own.
    d.doc().setSoundName(1, name);
    d.doc().setSoundName(2, "dust jar");
    d.frame();
    const int depth = d.doc().undoDepth();

    // Select held offers it, and X opens the keyboard on the patch's name.
    d.down(Btn::Select);
    d.frame();
    CHECK(hintFor(d, "X") == "rename");
    CHECK(hintFor(d, "Y") == "top");
    d.tap(Btn::X);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(typing(d));
    CHECK(frameShows(d, tc, shout(name).c_str()));
    CHECK(tc.has("RENAME PATCH"));
    // The keyboard's hints in place of the page's.
    CHECK(hintFor(d, "A") == "type");
    CHECK(hintFor(d, "B") == "delete");
    CHECK(hintFor(d, "X") == "space");
    CHECK(hintFor(d, "L1") == "cancel");
    CHECK(hintFor(d, "L2").empty());

    KeyAt at;
    clearName(d, name.size());
    typeOn(d, at, "verse lead");
    CHECK(frameShows(d, tc, "VERSE LEAD"));
    d.tap(Btn::R1);
    CHECK_FALSE(typing(d));
    CHECK(d.studio().flash == "renamed to verse lead");
    CHECK(jsonFiles(folder) == std::vector<std::string>({"verse-lead.json"}));
    Patch p;
    REQUIRE(readPatchFile(fs::join(folder, "verse-lead.json"), &p));
    CHECK(p.name == "verse lead");
    CHECK(cellText(d, 0) == "verse lead");   // the highlight went with it
    CHECK(sound(d).name == "verse lead");    // the tracks that carried it follow
    CHECK(sound(d, 1).name == "verse lead");
    CHECK(sound(d, 2).name == "dust jar");
    CHECK(d.doc().undoDepth() == depth);      // not an undo step
    CHECK(pageName(d) == "patch");
    CHECK(hintFor(d, "A") == "load");
    // The list still knows it as the track's patch.
    CHECK(frameShows(d, tc, "YOURS, ON THIS TRACK"));

    // The next start finds it under its new name.
    PatchLibrary lib;
    lib.scan("", folder, &d.core().registry());
    REQUIRE(lib.count() == 1);
    CHECK(lib.at(0).patch.name == "verse lead");
}

TEST_CASE("patch page: a name that is taken, empty, or not allowed is refused and the keyboard stays up") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    goToPage(d, "patch");
    const std::string folder = fs::join(dir.path, "patches");
    d.tap(Btn::X);
    const std::string first = sound(d).name;
    d.tap(Btn::X);
    const std::string second = sound(d).name;
    REQUIRE(second == first + " 2");
    REQUIRE(cellText(d, 0) == second);
    const std::vector<std::string> files = jsonFiles(folder);
    REQUIRE(files.size() == 2);

    d.chord(Btn::Select, Btn::X);
    REQUIRE(typing(d));
    KeyAt at;
    clearName(d, second.size());
    d.tap(Btn::R1);   // nothing typed
    CHECK(typing(d));
    CHECK(d.studio().flash == "a name needs a letter or a number");
    typeOn(d, at, "--");   // hyphens alone say nothing either
    d.tap(Btn::R1);
    CHECK(typing(d));
    CHECK(d.studio().flash == "a name needs a letter or a number");
    clearName(d, 2);
    typeOn(d, at, first);   // the other patch has it
    d.tap(Btn::R1);
    CHECK(typing(d));
    CHECK(d.studio().flash == "there is a patch called " + first);
    clearName(d, first.size());
    typeOn(d, at, "dust jar");   // and so does a shipped one
    d.tap(Btn::R1);
    CHECK(typing(d));
    CHECK(d.studio().flash == "there is a patch called dust jar");

    // L1 gives up: nothing was renamed, and the page did not turn.
    d.tap(Btn::L1);
    CHECK_FALSE(typing(d));
    CHECK(pageName(d) == "patch");
    CHECK(jsonFiles(folder) == files);
    CHECK(cellText(d, 0) == second);
    CHECK(sound(d).name == second);

    // Its own name again: no change, and no complaint.
    d.studio().flash.clear();
    d.chord(Btn::Select, Btn::X);
    REQUIRE(typing(d));
    d.tap(Btn::R1);
    CHECK_FALSE(typing(d));
    CHECK(d.studio().flash.empty());
    CHECK(jsonFiles(folder) == files);
}

TEST_CASE("patch page: a shipped patch keeps its name") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    const PatchLibrary& lib = shipped(d);
    goToPage(d, "patch");
    REQUIRE(cellText(d, 0) == lib.at(0).patch.name);
    d.down(Btn::Select);
    d.frame();
    CHECK(hintFor(d, "X").empty());   // not offered
    d.tap(Btn::X);
    d.up(Btn::Select);
    d.frame();
    CHECK_FALSE(typing(d));
    CHECK(d.studio().flash == "shipped patches keep their names");
    CHECK(cellText(d, 0) == lib.at(0).patch.name);
    CHECK(fs::isFile(lib.at(0).path));
    // The X that was pressed does nothing else: no save, no filter reset.
    CHECK_FALSE(fs::isDir(fs::join(dir.path, "patches")));
    CHECK(cellText(d, 1) == "all");
}

TEST_CASE("patch page: while the keyboard is up it keeps the D-pad, A, B, X, L1, R1, and the sticks") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    TextCanvas tc;
    d.target = &tc;
    goToPage(d, "patch");
    const std::string folder = fs::join(dir.path, "patches");
    d.tap(Btn::X);
    const std::string name = sound(d).name;
    const Sound before = sound(d);
    const int depth = d.doc().undoDepth();
    const std::string filter = cellText(d, 1);
    d.chord(Btn::Select, Btn::X);
    REQUIRE(typing(d));

    // The D-pad walks the keys (q, 1, q, p, q, w): no highlight, no filter, no nudge.
    d.tap(Btn::Up);
    d.tap(Btn::Down);
    d.tap(Btn::Left);
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    CHECK(cellText(d, 0) == name);
    CHECK(cellText(d, 1) == filter);
    // A types the key under the highlight instead of loading; X types a space instead of saving.
    d.tap(Btn::A);
    d.tap(Btn::X);
    CHECK(frameShows(d, tc, shout(name + "w ").c_str()));
    CHECK(sameSound(sound(d), before));
    CHECK(sound(d).name == name);
    CHECK(d.doc().undoDepth() == depth);
    CHECK(jsonFiles(folder).size() == 1);
    // B rubs out (held, again and again) and never starts the delete ring.
    d.down(Btn::B);
    d.frames(20);
    CHECK_FALSE(frameShows(d, tc, "KEEP HOLDING B TO DELETE IT"));
    d.frames(20);
    d.up(Btn::B);
    d.frame();
    CHECK(jsonFiles(folder).size() == 1);
    // Neither stick moves the highlight or the filter under it.
    d.stick(false, 1.f, 0.f);
    d.frames(20);
    d.stick(false, 0.f, 1.f);
    d.frames(20);
    d.stick(false, 0.f, 0.f);
    d.frame();
    CHECK(cellText(d, 0) == name);
    CHECK(cellText(d, 1) == filter);
    CHECK(typing(d));

    // L1 cancels and does not turn the page; R1 is done and does not either.
    d.tap(Btn::L1);
    CHECK_FALSE(typing(d));
    CHECK(pageName(d) == "patch");
    CHECK(sound(d).name == name);
    d.chord(Btn::Select, Btn::X);
    REQUIRE(typing(d));
    CHECK(frameShows(d, tc, shout(name).c_str()));   // it starts again from the patch's name
    d.tap(Btn::R1);
    CHECK_FALSE(typing(d));
    CHECK(pageName(d) == "patch");
    // With it down, L1 turns the page again.
    d.tap(Btn::L1);
    CHECK(pageName(d) == "mod b");

    // Leaving EDIT (L2 borrows PLAY) gives the rename up as L1 would.
    d.tap(Btn::R1);
    REQUIRE(pageName(d) == "patch");
    d.chord(Btn::Select, Btn::X);
    REQUIRE(typing(d));
    d.down(Btn::L2);
    d.frame();
    d.up(Btn::L2);
    d.frame();
    CHECK_FALSE(typing(d));
    CHECK(sound(d).name == name);
}

TEST_CASE("quick step: Select + D-pad right / left loads the next / previous patch from any SOUND page") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    TextCanvas tc;
    d.target = &tc;
    const PatchLibrary& lib = shipped(d);
    d.frames(2);
    REQUIRE(pageName(d) == "engine");
    const int depth = d.doc().undoDepth();
    // The track has no patch yet: "next" loads the highlighted one, the list's first.
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    CHECK(sound(d).name == lib.at(0).patch.name);
    CHECK(frameShows(d, tc, lib.at(0).patch.name.c_str()));   // the pick list names it
    d.tap(Btn::Right);
    CHECK(sound(d).name == lib.at(1).patch.name);
    d.tap(Btn::Left);
    CHECK(sound(d).name == lib.at(0).patch.name);
    d.tap(Btn::Left);   // round to the end
    CHECK(sound(d).name == lib.at(lib.count() - 1).patch.name);
    d.up(Btn::Select);
    d.frame();
    CHECK(d.doc().undoDepth() == depth + 4);
    CHECK(d.doc().undoLabel() == lib.at(lib.count() - 1).patch.name);

    // From FX 1, to a patch whose instrument has one page fewer: still on FX 1.
    d.tap(Btn::F2);
    d.tap(Btn::F2);
    d.tap(Btn::F2);
    d.tap(Btn::F2);
    REQUIRE(sound(d).instrument.id == "nami.tide");
    goToPage(d, "patch");
    while (cellText(d, 1) != "house") d.tap(Btn::Right);
    for (int i = 0; i < 10 && lib.at(findPatch(lib, cellText(d, 0).c_str())).patch.instrument.id != "nami.shingle"; ++i)
        d.tap(Btn::Down);
    const std::string kit = cellText(d, 0);
    REQUIRE(lib.at(findPatch(lib, kit.c_str())).patch.instrument.id == "nami.shingle");
    d.tap(Btn::L1);
    d.tap(Btn::L1);
    d.tap(Btn::L1);
    d.tap(Btn::L1);
    REQUIRE(pageName(d) == "fx 1");
    d.chord(Btn::Select, Btn::Right);   // the track's patch is not in the list: the highlighted one
    CHECK(sound(d).name == kit);
    CHECK(sound(d).instrument.id == "nami.shingle");
    CHECK(pageName(d) == "fx 1");
}

TEST_CASE("quick step: after a module swap it steps on from the track's patch") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    const PatchLibrary& lib = shipped(d);
    d.frames(2);
    d.chord(Btn::Select, Btn::Right);
    REQUIRE(sound(d).name == lib.at(0).patch.name);
    d.chord(Btn::Select, Btn::Up);   // another instrument; the sound keeps the patch's name
    REQUIRE(sound(d).instrument.id != lib.at(0).patch.instrument.id);
    CHECK(sound(d).name == lib.at(0).patch.name);
    d.chord(Btn::Select, Btn::Right);
    CHECK(sound(d).name == lib.at(1).patch.name);
}

TEST_CASE("patch page: X will not keep a sound with a module this build lacks") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    ModuleState ghost;
    ghost.id = "nami.future";
    ghost.params[0] = 0.25f;
    d.doc().setModule(0, kSlotFx1, ghost);
    d.frame();
    goToPage(d, "patch");
    d.tap(Btn::X);
    CHECK(jsonFiles(fs::join(dir.path, "patches")).empty());
    CHECK(sound(d).name.empty());
}

TEST_CASE("starter patches: every one loads through the PATCH page and is heard") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    const PatchLibrary& lib = shipped(d);
    goToPage(d, "patch");
    for (int i = 0; i < lib.count(); ++i) {
        const Patch& p = lib.at(i).patch;
        CAPTURE(p.name);
        if (i > 0) d.tap(Btn::Down);
        REQUIRE(cellText(d, 0) == p.name);
        d.tap(Btn::A);
        CHECK(sound(d).name == p.name);
        const int64_t t0 = d.heardFrames();
        d.down(Btn::L2);
        d.frame();
        d.down(Btn::Down);
        d.frames(30);
        d.up(Btn::Down);
        d.up(Btn::L2);
        d.frames(10);
        const int64_t t1 = d.heardFrames();
        bool finite = true;
        for (int64_t k = t0 * 2; k < t1 * 2; ++k) finite = finite && std::isfinite(d.audio()[(size_t)k]);
        CHECK(finite);
        CHECK(peakAbs(d.audio(), t0, t1) > 0.01);
        CHECK(peakAbs(d.audio(), t0, t1) < 1.0);   // after the mixer and the master limiter
        d.frames(40);   // let it ring out before the next
    }
}

// ---- cost ----

TEST_CASE("lists: drawing them costs a handful of calls and no heap to speak of") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    StatCanvas stat;
    auto measure = [&d, &stat](const char* what) {
        d.target = &stat;
        long calls = 0, allocs = 0;
        for (int i = 0; i < 10; ++i) {
            stat.reset();
            d.frame();
            calls += stat.total.leanCalls + stat.total.texts;
            allocs += d.drawAllocs;
        }
        d.target = &d.canvas;
        std::printf("[drawcost] %-28s draw calls %5.0f  allocs %4.1f\n", what, double(calls) / 10.0,
                    double(allocs) / 10.0);
        CHECK(calls / 10 < 400);
        CHECK(allocs / 10 < 12);
    };
    d.frames(2);
    measure("sound engine, no list");
    d.down(Btn::Select);
    d.frames(30);
    measure("sound engine, pick list");
    d.up(Btn::Select);
    d.frame();
    goToPage(d, "fx 1");
    d.down(Btn::Select);
    d.frames(30);
    measure("sound fx 1, pick list");
    d.up(Btn::Select);
    d.frame();
    goToPage(d, "patch");
    measure("sound patch page");
    d.tap(Btn::X);   // a patch of the player's own, to rename
    d.chord(Btn::Select, Btn::X);
    REQUIRE(typing(d));
    measure("sound patch page, keyboard");
    d.tap(Btn::L1);
    REQUIRE_FALSE(typing(d));
    d.down(Btn::B);
    d.frames(10);
    measure("sound patch page, delete ring");
    d.up(Btn::B);
    d.frame();
    d.tap(Btn::L1);
    d.tap(Btn::L1);
    d.tap(Btn::L1);
    d.tap(Btn::L1);
    d.tap(Btn::L1);
    d.chord(Btn::Select, Btn::Up);
    d.chord(Btn::Select, Btn::Up);
    REQUIRE(sound(d).instrument.id == "nami.drift");
    d.stick(false, 1.f, 0.f);   // one step: the list stays up for a moment after
    d.frames(2);
    d.stick(false, 0.f, 0.f);
    d.frame();
    measure("sound drift, sample list");
}
