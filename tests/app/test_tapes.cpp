// SPDX-License-Identifier: GPL-3.0-or-later
// Tapes: the names new ones get, the tape browser (open, new, copy, rename, delete), and the
// on-screen keyboard that renames.
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "doctest.h"

#include "app/storage.h"
#include "engines/tide.h"
#include "harness.h"
#include "model/compare.h"
#include "model/fs.h"
#include "model/names.h"
#include "model/project_io.h"
#include "ui/kit/keyboard.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const std::vector<std::string> kTapes = newTapeNames(4);

Clip twoBars() {
    Clip c;
    c.start = 0;
    c.length = 2 * kBar;
    for (int i = 0; i < 4; ++i) {
        Note n;
        n.start = i * 1920;
        n.length = 900;
        n.pitch = uint8_t(60 + i);
        c.notes.push_back(n);
    }
    return c;
}

TapeBrowser& openBrowser(Driver& d) {
    Desk& desk = d.core().desk();
    if (!desk.sheetOpen()) d.tap(Btn::Menu);
    REQUIRE(desk.sheetOpen());
    REQUIRE(d.app().selectSheetRow("tapes"));
    REQUIRE(desk.sheet().selected() == SystemSheet::kTapes);
    d.tap(Btn::A);
    REQUIRE(desk.sheet().browser().isOpen());
    return desk.sheet().browser();
}

const TapeInfo* tapeNamed(Driver& d, const std::string& name) {
    for (const TapeInfo& t : d.core().tapes())
        if (t.name == name) return &t;
    return nullptr;
}

std::string tapeDir(const TempDir& dir, const std::string& name) { return fs::join(dir.path, "tapes/" + name); }

// Types on the keyboard: each key is found, then A.
void typeText(Driver& d, kit::Keyboard& kb, const std::string& text) {
    for (char ch : text) {
        REQUIRE(kb.moveTo(ch));
        d.tap(Btn::A);
    }
}

void waitForWorker(Driver& d) {
    for (int i = 0; i < 10000 && (d.core().working() || d.core().changingTape()); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        d.frame();
    }
    REQUIRE_FALSE(d.core().working());
}

std::string hintFor(Driver& d, const char* key) {
    std::vector<kit::Hint> hints;
    d.core().desk().hints(hints);
    for (const kit::Hint& h : hints)
        if (h.keyCount > 0 && h.keys[0].kind == kit::HintKey::Cap && h.keys[0].name == key)
            return h.held.empty() ? h.caption : h.caption + " / hold: " + h.held;
    return "";
}

}  // namespace

// ---- names ----

TEST_CASE("tapes: a new tape has a name of two words at once, each new one another, and tape-001 still opens") {
    TempDir dir;
    {
        Driver d(dir.path);
        const std::string first = d.core().tapeName();
        CHECK(first == kTapes[0]);
        CHECK(first.find(' ') != std::string::npos);
        CHECK(first == tidyName(first));   // fit for a folder as it is
        CHECK(fs::isFile(fs::join(tapeDir(dir, first), "project.json")));
        CHECK(d.doc().project().name == first);

        std::vector<std::string> seen = {first};
        for (int i = 0; i < 12; ++i) {
            d.core().newTape();
            d.frame();
            const std::string name = d.core().tapeName();
            for (const std::string& old : seen) CHECK(name != old);
            CHECK(fs::isFile(fs::join(tapeDir(dir, name), "project.json")));
            seen.push_back(name);
        }
        CHECK(seen[1] == kTapes[1]);
        CHECK(d.core().shelf().list().size() == 13);

        // A tape from before names: a folder called tape-001 is a tape like any other.
        REQUIRE(fs::makeDirs(tapeDir(dir, "tape-001")));
        Project old;
        old.name = "tape-001";
        old.arrangement = setTempo(*emptyArrangement(), 87.0);
        REQUIRE(fs::writeFile(fs::join(tapeDir(dir, "tape-001"), "project.json"), projectToJson(old)));
        d.core().openTape("tape-001");
        d.frame();
        CHECK(d.core().tapeName() == "tape-001");
        CHECK(d.doc().arrangement().bpm == 87.0);
        CHECK(d.studio().flash == "opened tape-001");
    }
    // ... and it is the tape that comes back next time.
    Driver again(dir.path);
    CHECK(again.core().tapeName() == "tape-001");
    CHECK(again.doc().arrangement().bpm == 87.0);
}

TEST_CASE("tapes: the shelf hands out free names, and copies count on") {
    TempDir dir;
    const TapeShelf shelf(dir.path);
    const std::string first = shelf.freeName();
    CHECK(first == kTapes[0]);
    CHECK(shelf.freeName() == first);   // nothing changed: the same name again
    CHECK_FALSE(shelf.taken(first));
    REQUIRE(fs::makeDirs(shelf.tapeDir(first)));
    CHECK(shelf.taken(first));
    CHECK(shelf.freeName() != first);

    CHECK(shelf.copyName(first) == first + " 2");
    REQUIRE(fs::makeDirs(shelf.tapeDir(first + " 2")));
    CHECK(shelf.copyName(first) == first + " 3");
    CHECK(shelf.copyName(first + " 2") == first + " 3");   // a copy of a copy counts on
    CHECK(shelf.copyName("tape-001") == "tape-001 2");
    CHECK(shelf.copyName("take 5") == "take 6");

    // Every pair taken: it still finds a name.
    for (uint32_t i = 0; i < 256; ++i) REQUIRE(fs::makeDirs(shelf.tapeDir(twoWordName(i))));
    const std::string more = shelf.freeName();
    CHECK_FALSE(shelf.taken(more));
    CHECK(shelf.list().empty());   // folders without a project are not tapes
}

// ---- the browser ----

TEST_CASE("tape browser: the system sheet's tapes row lists the shelf with lengths, and A opens a tape") {
    TempDir dir;
    Driver d(dir.path);
    Desk& desk = d.core().desk();
    Studio& s = d.studio();
    REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), 0, twoBars(), d.doc())));
    d.frame();
    d.core().newTape();
    d.frame();
    REQUIRE(d.core().tapeName() == kTapes[1]);
    d.doc().setParam(2, 0, Tide::kShape, 0.77f);   // unsaved: it must not be lost when another tape opens
    d.frame();

    TapeBrowser& browser = openBrowser(d);
    REQUIRE(d.core().tapes().size() == 2);
    const TapeInfo* a = tapeNamed(d, kTapes[0]);
    const TapeInfo* b = tapeNamed(d, kTapes[1]);
    REQUIRE(a);
    REQUIRE(b);
    CHECK_FALSE(a->open);
    CHECK(b->open);
    CHECK(a->seconds == doctest::Approx(4.8));   // two bars at 100 BPM
    CHECK(b->seconds == 0.0);
    CHECK(a->savedAt > 1600000000);
    CHECK(browser.selectedName(s) == kTapes[1]);   // it starts on the open tape
    CHECK(hintFor(d, "A") == "open");
    CHECK(hintFor(d, "X") == "new");
    CHECK(hintFor(d, "Y") == "copy");

    // Up and down go round the list.
    d.tap(Btn::Down);
    CHECK(browser.selectedName(s) == kTapes[0]);
    d.tap(Btn::Down);
    CHECK(browser.selectedName(s) == kTapes[1]);
    d.tap(Btn::Up);
    CHECK(browser.selectedName(s) == kTapes[0]);

    // B goes back to the sheet, which is still open; the browser comes up again from its row.
    d.tap(Btn::B);
    CHECK_FALSE(browser.isOpen());
    CHECK(desk.sheetOpen());
    d.tap(Btn::A);
    REQUIRE(browser.isOpen());
    REQUIRE(browser.select(s, kTapes[0]));
    d.tap(Btn::A);
    CHECK_FALSE(desk.sheetOpen());
    CHECK(d.core().tapeName() == kTapes[0]);
    CHECK(s.flash == "opened " + kTapes[0]);
    CHECK(d.doc().arrangement().tracks[0]->clips.size() == 1);
    CHECK(d.doc().undoDepth() == 0);

    // The tape that was put away kept what had not been saved.
    openBrowser(d);
    CHECK(tapeNamed(d, kTapes[0])->open);
    REQUIRE(desk.sheet().browser().select(s, kTapes[1]));
    d.tap(Btn::A);
    CHECK(d.core().tapeName() == kTapes[1]);
    CHECK(d.doc().project().sounds[2].instrument.params[Tide::kShape] == doctest::Approx(0.77f));
    // Opening the tape that is open only closes the sheet.
    openBrowser(d);
    d.tap(Btn::A);
    CHECK_FALSE(desk.sheetOpen());
    CHECK(s.flash == kTapes[1] + " is open");
    // A Menu tap closes the browser and the sheet together.
    openBrowser(d);
    d.tap(Btn::Menu);
    CHECK_FALSE(desk.sheetOpen());
    CHECK_FALSE(desk.sheet().browser().isOpen());
}

TEST_CASE("tape browser: X makes a new tape, and Y copies one with its takes") {
    TempDir dir;
    Driver d(dir.path);
    Desk& desk = d.core().desk();
    Studio& s = d.studio();
    // A tape with a take on it: a printed clip.
    REQUIRE(d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean")));
    REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), 0, twoBars(), d.doc())));
    d.chord(Btn::Menu, Btn::Right);
    d.frames(2);
    d.hold(Btn::X);
    REQUIRE(d.doc().arrangement().tracks[0]->regions.size() == 1);
    const Project original = d.doc().project();

    // Y on the open tape: it is written first, so the copy has what was never saved.
    TapeBrowser& browser = openBrowser(d);
    REQUIRE(browser.selectedName(s) == kTapes[0]);
    d.tap(Btn::Y);
    const std::string copy = kTapes[0] + " 2";
    CHECK(s.flash == "copied as " + copy);
    REQUIRE(tapeNamed(d, copy));
    CHECK(d.core().tapes().size() == 2);
    CHECK(d.core().tapeName() == kTapes[0]);     // still on the original
    CHECK(browser.selectedName(s) == kTapes[0]);
    CHECK(desk.sheetOpen());
    CHECK(fs::isFile(fs::join(tapeDir(dir, copy), "takes/000001.wav")));
    CHECK(tapeNamed(d, copy)->seconds == doctest::Approx(4.8));
    // A copy of the copy counts on; so does another copy of the original.
    REQUIRE(browser.select(s, copy));
    d.tap(Btn::Y);
    CHECK(tapeNamed(d, kTapes[0] + " 3"));
    REQUIRE(browser.select(s, kTapes[0]));
    d.tap(Btn::Y);
    CHECK(tapeNamed(d, kTapes[0] + " 4"));
    CHECK(d.core().tapes().size() == 4);

    // The copy opens as the same tape under its own name.
    REQUIRE(browser.select(s, copy));
    d.tap(Btn::A);
    CHECK(d.core().tapeName() == copy);
    CHECK(equal(*d.doc().project().arrangement, *original.arrangement));
    const TrackLane& lane = *d.doc().arrangement().tracks[0];
    REQUIRE(lane.regions.size() == 1);
    CHECK(d.doc().takes().contains(lane.regions[0].take));

    // X: a new tape with its own name, and the sheet closes.
    openBrowser(d);
    d.tap(Btn::X);
    CHECK_FALSE(desk.sheetOpen());
    CHECK(d.core().tapes().size() == 5);
    CHECK(d.core().tapeName() != copy);
    CHECK(d.core().tapeName().find(' ') != std::string::npos);
    CHECK(d.doc().arrangement().tracks[0]->regions.empty());
}

TEST_CASE("tape browser: Select + X renames a tape on the keyboard, the open one too") {
    TempDir dir;
    {
        Driver d(dir.path);
        Desk& desk = d.core().desk();
        Studio& s = d.studio();
        REQUIRE(d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean")));
        REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), 0, twoBars(), d.doc())));
        d.chord(Btn::Menu, Btn::Right);
        d.frames(2);
        d.hold(Btn::X);   // a take, to see that a rename does not write it again
        d.core().newTape();
        d.frame();
        REQUIRE(d.core().tapeName() == kTapes[1]);
        REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), 3, twoBars(), d.doc())));
        d.frame();
        const int depth = d.doc().undoDepth();

        // A tape that is not open: its folder is renamed.
        TapeBrowser& browser = openBrowser(d);
        REQUIRE(browser.select(s, kTapes[0]));
        d.down(Btn::Select);
        d.frame();
        CHECK(hintFor(d, "X") == "rename");
        CHECK(hintFor(d, "B") == " / hold: delete");
        d.tap(Btn::X);
        d.up(Btn::Select);
        d.frame();
        REQUIRE(browser.typing());
        kit::Keyboard& kb = browser.keyboard();
        CHECK(kb.text() == kTapes[0]);
        CHECK(hintFor(d, "R1") == "done");
        for (size_t i = 0; i < kTapes[0].size(); ++i) d.tap(Btn::B);
        CHECK(kb.text().empty());
        typeText(d, kb, "verse");
        d.tap(Btn::X);   // space
        typeText(d, kb, "idea-2");
        CHECK(kb.text() == "verse idea-2");
        d.tap(Btn::R1);
        CHECK_FALSE(browser.typing());
        CHECK(s.flash == "renamed to verse idea-2");
        CHECK(fs::isFile(fs::join(tapeDir(dir, "verse idea-2"), "project.json")));
        CHECK_FALSE(fs::exists(tapeDir(dir, kTapes[0])));
        CHECK(tapeNamed(d, "verse idea-2"));
        CHECK_FALSE(tapeNamed(d, kTapes[0]));
        CHECK(browser.selectedName(s) == "verse idea-2");   // the highlight went with it
        CHECK(tapeNamed(d, "verse idea-2")->seconds == doctest::Approx(4.8));

        // A name that is taken, and no name at all: the keyboard stays up and the strip says why.
        REQUIRE(browser.select(s, kTapes[1]));
        d.chord(Btn::Select, Btn::X);
        REQUIRE(browser.typing());
        for (size_t i = 0; i < kTapes[1].size(); ++i) d.tap(Btn::B);
        d.tap(Btn::R1);
        CHECK(browser.typing());
        CHECK(s.flash == "a name needs a letter or a number");
        typeText(d, kb, "verse idea-2");
        d.tap(Btn::R1);
        CHECK(browser.typing());
        CHECK(s.flash == "there is a tape called verse idea-2");
        CHECK(d.core().tapeName() == kTapes[1]);
        // L1 gives up, and nothing was renamed.
        d.tap(Btn::L1);
        CHECK_FALSE(browser.typing());
        CHECK(browser.isOpen());
        CHECK(tapeNamed(d, kTapes[1]));

        // The open tape: saved, then renamed where it stands. The history is still there.
        d.chord(Btn::Select, Btn::X);
        REQUIRE(browser.typing());
        for (size_t i = 0; i < kTapes[1].size(); ++i) d.tap(Btn::B);
        typeText(d, kb, "chorus");
        d.tap(Btn::R1);
        CHECK_FALSE(browser.typing());
        CHECK(d.core().tapeName() == "chorus");
        CHECK(d.doc().project().name == "chorus");
        CHECK(s.flash == "renamed to chorus");
        CHECK(d.doc().undoDepth() == depth);
        CHECK(fs::isFile(fs::join(tapeDir(dir, "chorus"), "project.json")));
        CHECK_FALSE(fs::exists(tapeDir(dir, kTapes[1])));
        CHECK(tapeNamed(d, "chorus")->open);
        std::string text;
        REQUIRE(fs::readFile(fs::join(tapeDir(dir, "chorus"), "project.json"), &text));
        CHECK(text.find("\"name\": \"chorus\"") != std::string::npos);
        CHECK(d.core().tapeDir() == tapeDir(dir, "chorus"));
        // The same name again is no change and no complaint.
        d.chord(Btn::Select, Btn::X);
        d.tap(Btn::R1);
        CHECK_FALSE(browser.typing());
        d.tap(Btn::Menu);
        CHECK_FALSE(desk.sheetOpen());
        d.tap(Btn::F2);   // the rename did not cost the undo
        CHECK(d.doc().arrangement().tracks[3]->clips.empty());
        d.chord(Btn::Select, Btn::F2);
    }
    // The renamed tape is the one that comes back, with what it held.
    Driver again(dir.path);
    CHECK(again.core().tapeName() == "chorus");
    CHECK(again.doc().arrangement().tracks[3]->clips.size() == 1);
    again.core().openTape("verse idea-2");
    again.frame();
    CHECK(again.core().tapeName() == "verse idea-2");
    const TrackLane& lane = *again.doc().arrangement().tracks[0];
    REQUIRE(lane.regions.size() == 1);
    CHECK(again.doc().takes().contains(lane.regions[0].take));
}

TEST_CASE("tape browser: a renamed open tape does not write its takes again") {
    TempDir dir;
    Driver d(dir.path);
    Studio& s = d.studio();
    REQUIRE(d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean")));
    REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), 0, twoBars(), d.doc())));
    d.chord(Btn::Menu, Btn::Right);
    d.frames(2);
    d.hold(Btn::X);
    d.app().saveNow();
    const std::string take = "takes/000001.wav";
    REQUIRE(fs::isFile(fs::join(tapeDir(dir, kTapes[0]), take)));
    REQUIRE(d.core().renameTape(kTapes[0], "Night  Drive!"));   // tidied on the way
    d.frame();
    CHECK(d.core().tapeName() == "night drive");
    CHECK(s.flash == "renamed to night drive");
    // A marker in the take's place: a save that believed the file missing would write over it.
    REQUIRE(fs::writeFile(fs::join(tapeDir(dir, "night drive"), take), "marker"));
    d.doc().setParam(0, 0, Tide::kShape, 0.31f);
    d.frame();
    d.app().saveNow();
    std::string text;
    REQUIRE(fs::readFile(fs::join(tapeDir(dir, "night drive"), take), &text));
    CHECK(text == "marker");
}

TEST_CASE("tape browser: Select + B held deletes a tape to the trash; a tap does not; the open tape stays") {
    TempDir dir;
    Driver d(dir.path);
    Desk& desk = d.core().desk();
    Studio& s = d.studio();
    REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), 0, twoBars(), d.doc())));
    d.frame();
    d.core().newTape();
    d.frame();
    TapeBrowser& browser = openBrowser(d);
    REQUIRE(d.core().tapes().size() == 2);

    // A tap of Select + B: nothing but a word about holding.
    REQUIRE(browser.select(s, kTapes[0]));
    d.chord(Btn::Select, Btn::B);
    CHECK(d.core().tapes().size() == 2);
    CHECK(s.flash == "hold to delete " + kTapes[0]);
    CHECK(desk.sheetOpen());
    CHECK(browser.isOpen());   // and B with Select is not "back"

    // Held most of the way and let go: still there.
    d.down(Btn::Select);
    d.frame();
    d.down(Btn::B);
    d.frames(20);
    CHECK(browser.deleting());
    CHECK(hintFor(d, "B") == "keep holding / hold: delete");
    d.up(Btn::B);
    d.frame();
    CHECK_FALSE(browser.deleting());
    CHECK(d.core().tapes().size() == 2);
    // Moving the highlight calls it off as well.
    d.down(Btn::B);
    d.frames(10);
    d.tap(Btn::Down);
    d.frames(40);
    d.up(Btn::B);
    d.frame();
    CHECK(d.core().tapes().size() == 2);
    d.up(Btn::Select);
    d.frame();

    // The open tape is never deleted.
    REQUIRE(browser.select(s, kTapes[1]));
    d.holdChord(Btn::Select, Btn::B);
    CHECK(s.flash == "this tape is open: open another first");
    CHECK_FALSE(browser.deleting());
    CHECK(d.core().tapes().size() == 2);
    CHECK_FALSE(d.core().deleteTape(kTapes[1]));

    // Held through: the tape leaves the shelf and lies in the trash, whole.
    REQUIRE(browser.select(s, kTapes[0]));
    d.holdChord(Btn::Select, Btn::B);
    CHECK(d.core().tapes().size() == 1);
    CHECK_FALSE(tapeNamed(d, kTapes[0]));
    CHECK(s.flash == "deleted " + kTapes[0] + ": it is in trash");
    CHECK_FALSE(fs::exists(tapeDir(dir, kTapes[0])));
    CHECK(fs::isFile(fs::join(dir.path, "trash/" + kTapes[0] + "/project.json")));
    CHECK(browser.selectedName(s) == kTapes[1]);
    CHECK(d.core().tapeName() == kTapes[1]);
    // A second tape of the same name does not land on the first in the trash.
    REQUIRE(fs::makeDirs(tapeDir(dir, kTapes[0])));
    REQUIRE(fs::writeFile(fs::join(tapeDir(dir, kTapes[0]), "project.json"), projectToJson(Project())));
    CHECK(d.core().deleteTape(kTapes[0]));
    CHECK(fs::isFile(fs::join(dir.path, "trash/" + kTapes[0] + " 2/project.json")));
    CHECK(fs::isFile(fs::join(dir.path, "trash/" + kTapes[0] + "/project.json")));
}

TEST_CASE("tape browser: on the worker the open tape is written and locked before another opens") {
    TempDir dir;
    Driver d(dir.path);
    Studio& s = d.studio();
    REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), 0, twoBars(), d.doc())));
    d.frame();
    d.core().newTape();
    d.frame();
    d.core().setJobMode(AppCore::JobMode::Worker);
    REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), 5, twoBars(), d.doc())));
    d.frame();
    REQUIRE(d.core().dirty());

    TapeBrowser& browser = openBrowser(d);
    waitForWorker(d);   // the lengths come in from the worker
    REQUIRE(tapeNamed(d, kTapes[0]));
    CHECK(tapeNamed(d, kTapes[0])->seconds == doctest::Approx(4.8));
    REQUIRE(browser.select(s, kTapes[0]));
    d.down(Btn::A);
    d.frame();
    CHECK(d.core().changingTape());
    CHECK(d.core().tapeName() == kTapes[1]);   // not yet
    CHECK(s.tapeLocked);
    CHECK(s.refusedWhileLocked());
    CHECK(s.flash == "saving: one moment");
    d.up(Btn::A);
    waitForWorker(d);
    d.frames(2);
    CHECK_FALSE(d.core().changingTape());
    CHECK_FALSE(s.tapeLocked);
    CHECK(d.core().tapeName() == kTapes[0]);
    CHECK(d.doc().arrangement().tracks[0]->clips.size() == 1);
    // What was put away is on storage.
    waitForWorker(d);
    d.core().setJobMode(AppCore::JobMode::InPlace);
    d.core().openTape(kTapes[1]);
    d.frame();
    CHECK(d.doc().arrangement().tracks[5]->clips.size() == 1);
}

// ---- the keyboard ----

TEST_CASE("keyboard: the D-pad goes round the keys, A types, B deletes, X is space, and held keys repeat") {
    kit::Keyboard kb;
    CHECK_FALSE(kb.isOpen());
    CHECK(kb.button(Btn::A, true, 0.0) == kit::Keyboard::Result::None);   // closed: nothing
    kb.open("rename tape", "ab", 6);
    REQUIRE(kb.isOpen());
    CHECK(kb.text() == "ab");
    CHECK(kb.key() == 'q');   // the first letter
    double t = 1.0;
    auto tap = [&](Btn b) {
        const kit::Keyboard::Result r = kb.button(b, true, t);
        kb.button(b, false, t + 0.05);
        t += 0.1;
        return r;
    };

    // Round the rows and the columns.
    tap(Btn::Right);
    CHECK(kb.key() == 'w');
    tap(Btn::Left);
    tap(Btn::Left);
    CHECK(kb.key() == 'p');
    tap(Btn::Up);
    CHECK(kb.key() == '0');
    tap(Btn::Up);
    CHECK(kb.key() == kit::Keyboard::kDone);   // the last key of the last row
    tap(Btn::Down);
    tap(Btn::Down);
    tap(Btn::Down);
    CHECK(kb.key() == '-');
    tap(Btn::Right);
    CHECK(kb.key() == 'a');
    // Every key the layout has can be found.
    for (char ch : std::string("abcdefghijklmnopqrstuvwxyz0123456789- ")) CHECK(kb.moveTo(ch));
    CHECK_FALSE(kb.moveTo('!'));
    CHECK_FALSE(kb.moveTo('A'));

    // Typing, up to the limit.
    REQUIRE(kb.moveTo('c'));
    tap(Btn::A);
    CHECK(kb.text() == "abc");
    tap(Btn::X);
    CHECK(kb.text() == "abc ");
    tap(Btn::X);
    CHECK(kb.text() == "abc ");   // no two spaces together
    REQUIRE(kb.moveTo('7'));
    tap(Btn::A);
    tap(Btn::A);
    tap(Btn::A);
    CHECK(kb.text() == "abc 77");   // six is the limit it was opened with
    tap(Btn::B);
    CHECK(kb.text() == "abc 7");
    REQUIRE(kb.moveTo(kit::Keyboard::kDelete));
    tap(Btn::A);
    CHECK(kb.text() == "abc ");
    REQUIRE(kb.moveTo(kit::Keyboard::kSpace));
    tap(Btn::A);
    CHECK(kb.text() == "abc ");
    // Done: by its key or by R1. Cancel: L1. Neither closes it; its owner does.
    REQUIRE(kb.moveTo(kit::Keyboard::kDone));
    CHECK(tap(Btn::A) == kit::Keyboard::Result::Done);
    CHECK(tap(Btn::R1) == kit::Keyboard::Result::Done);
    CHECK(tap(Btn::L1) == kit::Keyboard::Result::Cancelled);
    CHECK(kb.isOpen());

    // A held B deletes on and on; a held D-pad walks.
    kb.open("x", "abcdef", 24);
    kb.button(Btn::B, true, 10.0);
    CHECK(kb.text() == "abcde");
    kb.update(10.3);
    CHECK(kb.text() == "abcde");   // not yet
    kb.update(10.41);
    CHECK(kb.text() == "abcd");
    kb.update(10.62);
    CHECK(kb.text() == "ab");
    kb.button(Btn::B, false, 10.63);
    kb.update(11.5);
    CHECK(kb.text() == "ab");
    CHECK(kb.key() == 'q');
    kb.button(Btn::Right, true, 20.0);
    kb.update(20.45);
    CHECK(kb.key() == 'e');   // one press and one repeat
    kb.button(Btn::Right, false, 20.46);
    // A space is not typed at the start.
    kb.open("x", "", 24);
    kb.button(Btn::X, true, 30.0);
    CHECK(kb.text().empty());
    kb.close();
    CHECK_FALSE(kb.isOpen());

    // It draws without complaint, and offers its hints.
    kb.open("rename tape", "reef wave");
    NullCanvas canvas;
    kb.draw(canvas, layout::kScene);
    CHECK(canvas.texts > 40);
    CHECK(canvas.depth == 0);
    std::vector<kit::Hint> hints;
    kb.hints(hints);
    CHECK(hints.size() == 6);
}
