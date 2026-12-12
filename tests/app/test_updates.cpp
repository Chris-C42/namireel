// SPDX-License-Identifier: GPL-3.0-or-later
// Updates in the app (wave 8): the system sheet's row, the start-up offer and note, the card's
// buttons, coming up, and the restart. The updater itself is played by the test; the real one
// is tested in tests/update.
#include <memory>

#include "doctest.h"
#include "harness.h"

#include "app/app_core.h"
#include "ui/rooms/system_sheet.h"
#include "update/scripted.h"
#include "update/updater.h"

using namespace nrtest;

namespace {

// An updater the test steers: its status is set by hand, and calls are counted.
struct FakeClient : upd::UpdateClient {
    upd::UpdateStatus st;
    int checks = 0, installs = 0, cancels = 0, backs = 0, ups = 0;
    std::string note;
    FakeClient() {
        st.phase = upd::Phase::Idle;
        st.running = "0.8.0";
        st.lane = "stable";
    }
    upd::UpdateStatus status() const override { return st; }
    void check() override {
        ++checks;
        st.phase = upd::Phase::Checking;
        ++st.serial;
    }
    void install() override {
        ++installs;
        st.phase = upd::Phase::Downloading;
        st.got = 0;
        ++st.serial;
    }
    void cancel() override {
        ++cancels;
        st.phase = upd::Phase::Offer;
        st.detail = "stopped";
    }
    void goBack() override {
        ++backs;
        st.phase = upd::Phase::Ready;
        st.goingBack = true;
        st.offered = st.previous;
    }
    void cameUp() override { ++ups; }
    std::string takeNote() override {
        std::string n = note;
        note.clear();
        return n;
    }
    bool shown() const override { return true; }
    void offer(const std::string& version) {
        st.phase = upd::Phase::Offer;
        st.offered = version;
        st.notes = {"a new engine", "a new effect", "fixes"};
        st.total = 9 << 20;
        ++st.checks;
        ++st.serial;
    }
};

FakeClient* useFake(Driver& d, bool live) {
    FakeClient* f = new FakeClient();
    d.core().setUpdateClientForTests(std::unique_ptr<upd::UpdateClient>(f), live);
    return f;
}

// Opens the system sheet and goes to the row above "quit".
void toUpdatesRow(Driver& d) {
    d.tap(Btn::Menu);
    REQUIRE(d.app().selectSheetRow("updates"));
}

}  // namespace

TEST_CASE("updates: no row where the run has none") {
    TempDir dir;
    Driver d(dir.path);
    CHECK(d.core().updateStatus() == nullptr);
    d.tap(Btn::Menu);
    REQUIRE(d.app().selectSheetRow("quit"));
    d.tap(Btn::Up);
    CHECK(d.core().desk().sheet().selected() == SystemSheet::kExportTracks);
    CHECK_FALSE(SystemSheet::rowShown(d.studio(), SystemSheet::kUpdates));
}

TEST_CASE("updates: the row sits just above quit, and opens the card") {
    TempDir dir;
    Driver d(dir.path);
    FakeClient* f = useFake(d, false);
    CHECK(SystemSheet::rowShown(d.studio(), SystemSheet::kUpdates));
    CHECK(std::string(SystemSheet::rowLabel(SystemSheet::kUpdates)) == "updates");
    toUpdatesRow(d);
    SystemSheet& sheet = d.core().desk().sheet();
    REQUIRE(sheet.selected() == SystemSheet::kUpdates);
    d.tap(Btn::Down);
    CHECK(sheet.selected() == SystemSheet::kQuit);
    d.tap(Btn::Up);
    d.tap(Btn::A);
    REQUIRE(sheet.updates().isOpen());
    CHECK(sheet.updates().mode() == UpdatesCard::Mode::Sheet);
    // Check now.
    d.tap(Btn::A);
    CHECK(f->checks == 1);
    // B: back to the sheet, which is still open.
    d.tap(Btn::B);
    CHECK_FALSE(sheet.updates().isOpen());
    CHECK(sheet.isOpen());
    // Quit is still the last row, and still quits.
    d.tap(Btn::Down);
    CHECK(sheet.selected() == SystemSheet::kQuit);
}

TEST_CASE("updates: install from the sheet, and the rows that come and go") {
    TempDir dir;
    Driver d(dir.path);
    FakeClient* f = useFake(d, false);
    toUpdatesRow(d);
    d.tap(Btn::A);
    UpdatesCard& card = d.core().desk().sheet().updates();
    CHECK(card.rows(d.studio()).size() == 1);   // check now
    f->offer("0.8.1");
    f->st.previous = "0.7.0";
    d.frame();
    REQUIRE(card.rows(d.studio()).size() == 3);
    d.tap(Btn::Down);
    CHECK(card.selected() == UpdatesCard::kInstall);
    d.tap(Btn::A);
    CHECK(f->installs == 1);
    // Installing: B stops the download and the card stays.
    d.tap(Btn::B);
    CHECK(f->cancels == 1);
    CHECK(card.isOpen());
    CHECK(f->st.phase == upd::Phase::Offer);
}

TEST_CASE("updates: going back takes a hold of A") {
    TempDir dir;
    Driver d(dir.path);
    FakeClient* f = useFake(d, false);
    f->st.previous = "0.7.0";
    toUpdatesRow(d);
    d.tap(Btn::A);
    UpdatesCard& card = d.core().desk().sheet().updates();
    d.tap(Btn::Down);
    REQUIRE(card.selected() == UpdatesCard::kBack);
    d.tap(Btn::A);   // a tap: nothing but a word
    CHECK(f->backs == 0);
    CHECK(d.studio().flash.find("hold A") != std::string::npos);
    d.hold(Btn::A);
    CHECK(f->backs == 1);
}

TEST_CASE("updates: the start-up offer") {
    TempDir dir;
    Driver d(dir.path);
    FakeClient* f = useFake(d, true);
    CHECK(f->checks == 1);   // a live start checks at once
    d.frames(5);
    CHECK_FALSE(d.core().startCard().isOpen());
    f->offer("0.8.1");
    d.frame();
    UpdatesCard& card = d.core().startCard();
    REQUIRE(card.isOpen());
    CHECK(card.mode() == UpdatesCard::Mode::Offer);
    // The card has the buttons: Start does not start the tape.
    d.tap(Btn::Start);
    CHECK_FALSE(d.studio().transport);
    // A installs.
    d.tap(Btn::A);
    CHECK(f->installs == 1);
    CHECK(card.isOpen());
    // In place: the card says so, and the app quits for its launcher.
    f->st.phase = upd::Phase::Ready;
    d.frame();
    CHECK_FALSE(d.app().wantsQuit());
    d.seconds(1.6);
    CHECK(d.app().wantsQuit());
    CHECK(d.app().exitCode() == upd::kRestartExitCode);
}

TEST_CASE("updates: B leaves the offer for later, and nothing it pressed reaches the room") {
    TempDir dir;
    Driver d(dir.path);
    FakeClient* f = useFake(d, true);
    f->offer("0.8.1");
    d.frame();
    REQUIRE(d.core().startCard().isOpen());
    d.down(Btn::Menu);   // held over the card's closing: the Desk must not see its release
    d.frame();
    d.tap(Btn::B);
    CHECK_FALSE(d.core().startCard().isOpen());
    d.up(Btn::Menu);
    d.frame();
    CHECK_FALSE(d.core().desk().sheetOpen());
    CHECK(f->installs == 0);
    CHECK_FALSE(d.app().wantsQuit());
    // It does not come back this run.
    f->offer("0.8.1");
    d.frames(3);
    CHECK_FALSE(d.core().startCard().isOpen());
}

TEST_CASE("updates: once the player has pressed something, no card interrupts") {
    TempDir dir;
    Driver d(dir.path);
    FakeClient* f = useFake(d, true);
    d.tap(Btn::X);
    CHECK(d.core().sessionStarted());
    f->offer("0.8.1");
    d.frames(5);
    CHECK_FALSE(d.core().startCard().isOpen());
    // It is in the sheet's card for whoever looks.
    REQUIRE(d.core().updateStatus());
    CHECK(d.core().updateStatus()->offered == "0.8.1");
}

TEST_CASE("updates: an answer that is not an offer ends the chance of a card") {
    TempDir dir;
    Driver d(dir.path);
    FakeClient* f = useFake(d, true);
    f->st.phase = upd::Phase::NoAnswer;
    f->st.checks = 1;
    d.frame();
    f->offer("0.8.1");   // a later check by hand finds one
    d.frame();
    CHECK_FALSE(d.core().startCard().isOpen());
}

TEST_CASE("updates: coming up is told after two seconds, once") {
    TempDir dir;
    Driver d(dir.path);
    FakeClient* f = useFake(d, true);
    d.seconds(1.5);
    CHECK(f->ups == 0);
    d.seconds(1.0);
    CHECK(f->ups == 1);
    d.seconds(3.0);
    CHECK(f->ups == 1);
}

TEST_CASE("updates: the note after the launcher went back by itself") {
    TempDir dir;
    Driver d(dir.path);
    FakeClient* f = new FakeClient();
    f->note = "back 0.8.1 0.8.0 auto";
    d.core().setUpdateClientForTests(std::unique_ptr<upd::UpdateClient>(f), true);
    UpdatesCard& card = d.core().startCard();
    REQUIRE(card.isOpen());
    CHECK(card.mode() == UpdatesCard::Mode::Note);
    // No offer on top of it this start.
    f->offer("0.8.2");
    d.frame();
    CHECK(card.mode() == UpdatesCard::Mode::Note);
    d.tap(Btn::A);
    CHECK_FALSE(card.isOpen());
    d.frames(3);
    CHECK_FALSE(card.isOpen());
}

TEST_CASE("updates: going back by hand is a word, not a card") {
    TempDir dir;
    Driver d(dir.path);
    FakeClient* f = new FakeClient();
    f->note = "back 0.8.1 0.8.0 hand";
    d.core().setUpdateClientForTests(std::unique_ptr<upd::UpdateClient>(f), true);
    CHECK_FALSE(d.core().startCard().isOpen());
    CHECK(d.studio().flash == "now on 0.8.0");
}

TEST_CASE("updates: a scripted run's made-up updater, from the sheet") {
    TempDir dir;
    Driver d(dir.path);
    d.core().setUpdateClientForTests(std::unique_ptr<upd::UpdateClient>(new upd::ScriptedUpdates("0.8.0")), false);
    toUpdatesRow(d);
    d.tap(Btn::A);
    d.tap(Btn::A);   // check now
    d.seconds(1.0);
    REQUIRE(d.core().updateStatus());
    CHECK(d.core().updateStatus()->phase == upd::Phase::Offer);
    d.tap(Btn::Down);   // install 0.8.1
    d.tap(Btn::A);
    d.seconds(6.0);
    CHECK(d.core().updateStatus()->phase == upd::Phase::Ready);
    // Not live: a scripted run never quits for a restart.
    CHECK_FALSE(d.app().wantsQuit());
    CHECK(d.app().exitCode() == 0);
}
