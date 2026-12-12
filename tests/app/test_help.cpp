// SPDX-License-Identifier: GPL-3.0-or-later
// Help in the app (wave 9), through the real app: the system sheet's help rows, the controls card
// and its layers, the guide card, the welcome at the first start, first-day tips, and two of the
// three fixes of the wave (a Menu hold that showed the compass is no tap; Select + L1 / R1 in TAPE
// jump to markers, as the manual now says). The PATCH page's fix is in tests/sound.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "doctest.h"
#include "harness.h"

#include "app/app_core.h"
#include "model/fs.h"
#include "ui/help/guide_data.h"
#include "ui/help/links.h"
#include "ui/rooms/chord_surface.h"
#include "ui/rooms/key_surface.h"
#include "ui/rooms/system_sheet.h"
#include "update/updater.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int64_t kBarFrames = kBar * 30;   // at 100 BPM

AppConfig helpConfig(const std::string& dir, bool welcome, bool tips) {
    AppConfig cfg;
    cfg.dataDir = dir;
    cfg.welcome = welcome;
    cfg.tips = tips;
    return cfg;
}

void writeFile(const std::string& path, const std::string& bytes) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    REQUIRE(f);
    std::fwrite(bytes.data(), 1, bytes.size(), f);
    std::fclose(f);
}

std::string readAll(const std::string& path) {
    std::string s;
    fs::readFile(path, &s);
    return s;
}

SystemSheet& sheet(Driver& d) { return d.core().desk().sheet(); }
ControlsCard& card(Driver& d) { return sheet(d).controls(); }

void openControls(Driver& d) {
    if (!sheet(d).isOpen()) d.tap(Btn::Menu);
    REQUIRE(sheet(d).isOpen());
    REQUIRE(d.app().selectSheetRow("controls"));
    d.tap(Btn::A);
    REQUIRE(card(d).isOpen());
}

std::string layerOf(Driver& d) {
    const ControlsCard::View v = card(d).view(d.studio());
    return std::string(v.map ? v.map->id : "?") + "/" + (v.layer ? v.layer->id : "?");
}

// What the hint bar says for a key, or "".
std::string hintFor(Driver& d, const char* key) {
    std::vector<kit::Hint> hints;
    d.core().desk().hints(hints);
    for (const kit::Hint& h : hints)
        if (h.keyCount > 0 && h.keys[0].kind == kit::HintKey::Cap && h.keys[0].name == key) return h.caption;
    return "";
}

// An updater that offers a version, as in test_updates.cpp.
struct OfferClient : upd::UpdateClient {
    upd::UpdateStatus st;
    OfferClient() {
        st.phase = upd::Phase::Offer;
        st.running = "0.8.0";
        st.offered = "0.8.1";
        st.lane = "stable";
        st.notes = {"a new effect"};
        st.checks = 1;
        st.serial = 1;
    }
    upd::UpdateStatus status() const override { return st; }
    void check() override {}
    void install() override {}
    void cancel() override {}
    void goBack() override {}
    void cameUp() override {}
    std::string takeNote() override { return ""; }
    bool shown() const override { return true; }
};

}  // namespace

// ---- the system sheet's rows ----

TEST_CASE("help rows: controls and guide head the sheet, which still opens on tempo; tips sits with the player's") {
    TempDir dir;
    Driver d(dir.path);
    CHECK(std::string(SystemSheet::rowLabel(SystemSheet::kControls)) == "controls");
    CHECK(std::string(SystemSheet::rowLabel(SystemSheet::kGuide)) == "guide");
    CHECK(std::string(SystemSheet::rowLabel(SystemSheet::kTips)) == "tips");
    CHECK(SystemSheet::kControls == 0);
    CHECK(SystemSheet::kGuide == 1);
    CHECK(SystemSheet::kTips == SystemSheet::kRecAs + 1);   // the last of the player's rows
    CHECK(SystemSheet::kTapes == SystemSheet::kTips + 1);

    d.tap(Btn::Menu);
    REQUIRE(sheet(d).isOpen());
    CHECK(sheet(d).selected() == SystemSheet::kTempo);   // as before: the guide's quick start says so
    CHECK(sheet(d).firstVisible() == 0);                 // and the help rows show above it
    d.tap(Btn::Up);
    CHECK(sheet(d).selected() == SystemSheet::kGuide);
    CHECK(hintFor(d, "A") == "guide");
    d.tap(Btn::Up);
    CHECK(sheet(d).selected() == SystemSheet::kControls);
    CHECK(hintFor(d, "A") == "controls");
    d.tap(Btn::Up);
    CHECK(sheet(d).selected() == SystemSheet::kQuit);   // round the ends
    // Every row can be reached by its label.
    for (int r = 0; r < SystemSheet::kRows; ++r) {
        if (!SystemSheet::rowShown(d.studio(), r)) continue;
        CAPTURE(SystemSheet::rowLabel(r));
        CHECK(d.app().selectSheetRow(SystemSheet::rowLabel(r)));
        CHECK(sheet(d).selected() == r);
    }
    // Opening a card from a row leaves no undo step, and changes nothing on the tape.
    const int depth = d.doc().undoDepth();
    REQUIRE(d.app().selectSheetRow("controls"));
    d.tap(Btn::A);
    CHECK(card(d).isOpen());
    CHECK_FALSE(d.app().selectSheetRow("tempo"));   // something is open over the list
    d.tap(Btn::B);
    CHECK(d.doc().undoDepth() == depth);
}

TEST_CASE("help rows: tips is on, off, and on again, kept in state.json") {
    TempDir dir;
    {
        Driver d(dir.path);
        CHECK(d.studio().sessions == 1);
        d.tap(Btn::Menu);
        REQUIRE(d.app().selectSheetRow("tips"));
        CHECK(hintFor(d, "A") == "");   // a value to change, not an action
        CHECK(d.studio().prefs.tips == TipsMode::Auto);
        CHECK(tipsActive(d.studio().prefs, d.studio().sessions));
        d.tap(Btn::Right);
        CHECK(d.studio().prefs.tips == TipsMode::Off);
        d.tap(Btn::Left);
        CHECK(d.studio().prefs.tips == TipsMode::On);
        d.tap(Btn::Right);
        CHECK(d.studio().prefs.tips == TipsMode::Off);
        d.tap(Btn::Menu);
        CHECK(d.doc().undoDepth() == 0);   // the player's, not the tape's
        d.seconds(1.5);
    }
    CHECK(readAll(fs::join(dir.path, "state.json")).find("\"tipsMode\": \"off\"") != std::string::npos);
    Driver again(dir.path);
    CHECK(again.studio().prefs.tips == TipsMode::Off);
    CHECK(again.studio().sessions == 2);
}

// ---- the controls card ----

TEST_CASE("controls card: for the room under the sheet; B goes straight back to the room") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::Right);
    REQUIRE(d.core().desk().room() == RoomId::Tape);
    openControls(d);
    const ControlsCard::View v = card(d).view(d.studio());
    CHECK(v.room == RoomId::Tape);
    CHECK(layerOf(d) == "tape/edit");
    CHECK(std::string(v.page) == "maps/tape.html");
    const QrMatrix* code = card(d).code(v);
    REQUIRE(code);
    CHECK(code->text == links::guide("maps/tape.html"));
    CHECK(sheet(d).coversRoom());
    CHECK(hintFor(d, "B") == "close");
    d.tap(Btn::B);
    CHECK_FALSE(card(d).isOpen());
    CHECK_FALSE(sheet(d).isOpen());
    CHECK(d.core().desk().room() == RoomId::Tape);
}

TEST_CASE("controls card: Select, R2, and Menu held show their layers for as long as they are held") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::Right);
    openControls(d);
    CHECK(layerOf(d) == "tape/edit");
    d.down(Btn::Select);
    d.frame();
    CHECK(layerOf(d) == "tape/select");
    d.up(Btn::Select);
    d.frame();
    CHECK(layerOf(d) == "tape/edit");
    d.down(Btn::R2);
    d.frame();
    CHECK(layerOf(d) == "tape/r2");
    d.up(Btn::R2);
    d.frame();
    // Menu held: the rooms and tracks, and the compass stays away; let go, nothing else happens.
    d.down(Btn::Menu);
    d.frames(30);
    CHECK(layerOf(d) == "always/menu");
    CHECK_FALSE(d.core().desk().compassOpen());
    d.up(Btn::Menu);
    d.frame();
    CHECK(layerOf(d) == "tape/edit");
    CHECK(card(d).isOpen());
    CHECK(sheet(d).isOpen());
    // A tap of Menu leaves it open too: only B closes it.
    d.tap(Btn::Menu);
    CHECK(card(d).isOpen());

    // The slider: the card follows it.
    d.slider(true);
    d.frame();
    CHECK(layerOf(d) == "play/keys");
    CHECK(std::string(card(d).view(d.studio()).page) == "maps/play.html");
    d.down(Btn::Select);
    d.frame();
    CHECK(layerOf(d) == "always/select");   // the keys have no Select layer of their own in the maps
    d.up(Btn::Select);
    d.down(Btn::R2);
    d.frame();
    CHECK(layerOf(d) == "tape/edit");   // R2 in PLAY borrows EDIT
    CHECK_FALSE(card(d).view(d.studio()).fallback);
    d.up(Btn::R2);
    d.slider(false);
    d.frame();
    CHECK(layerOf(d) == "tape/edit");
}

TEST_CASE("controls card: SOUND, NOTES, pads, chords, and the PATCH page") {
    TempDir dir;
    Driver d(dir.path);
    openControls(d);
    CHECK(layerOf(d) == "sound/edit");
    d.down(Btn::R2);
    d.frame();
    // SOUND has no R2 layer (R2 toggles the second row): the base, with R2 drawn held.
    CHECK(layerOf(d) == "sound/edit");
    CHECK(card(d).view(d.studio()).fallback);
    {
        const std::vector<ControlsCard::Label> ls = ControlsCard::labels(card(d).view(d.studio()));
        bool r2 = false;
        for (const ControlsCard::Label& l : ls) r2 = r2 || (l.control == "r2" && l.text == "row 2");
        CHECK(r2);
    }
    d.up(Btn::R2);
    d.tap(Btn::B);

    // NOTES at PLAY is step entry.
    d.chord(Btn::Menu, Btn::Left);
    d.slider(true);
    d.frame();
    openControls(d);
    CHECK(layerOf(d) == "notes/play");
    d.tap(Btn::B);
    d.slider(false);
    d.frame();

    // A drum track plays pads; a synth track on the chord surface, chords.
    d.chord(Btn::Menu, Btn::Up);
    d.chord(Btn::Menu, Btn::R1);   // track 2
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Down);              // the last instrument: a drum module
    d.up(Btn::Select);
    d.frames(2);
    REQUIRE(KeySurface::pads(d.studio()));
    d.slider(true);
    d.frame();
    openControls(d);
    CHECK(layerOf(d) == "play/pads");
    d.tap(Btn::B);
    d.chord(Btn::Menu, Btn::R1);   // track 3: Tide
    d.frame();
    d.chord(Btn::Select, Btn::R1);   // chords
    REQUIRE(ChordSurface::on(d.studio()));
    openControls(d);
    CHECK(layerOf(d) == "play/chords");
    d.down(Btn::Select);
    d.frame();
    CHECK(layerOf(d) == "play/chords-select");
    d.up(Btn::Select);
    d.tap(Btn::B);
    d.slider(false);
    d.frame();

    // On the PATCH page, its own layer.
    for (int i = 0; i < 10; ++i) d.tap(Btn::R1);
    REQUIRE(d.core().desk().current().model()->pageName(d.studio(), d.core().desk().current().page) == "patch");
    openControls(d);
    CHECK(layerOf(d) == "sound/patch");
}

TEST_CASE("controls card: every view has labels, every label a control the Brick has; a base keeps the essentials") {
    TempDir dir;
    Driver d(dir.path);
    const Btn holds[4] = {Btn::Count, Btn::Select, Btn::R2, Btn::Menu};
    const RoomId rooms[4] = {RoomId::Sound, RoomId::Tape, RoomId::Mix, RoomId::Notes};
    const Btn dirs[4] = {Btn::Up, Btn::Right, Btn::Down, Btn::Left};
    int views = 0;
    for (int r = 0; r < 4; ++r) {
        d.chord(Btn::Menu, dirs[r]);
        REQUIRE(d.core().desk().room() == rooms[r]);
        for (int play = 0; play < 2; ++play) {
            d.slider(play != 0);
            d.frame();
            openControls(d);
            for (Btn h : holds) {
                if (h != Btn::Count) d.down(h);
                d.frames(2);
                const ControlsCard::View v = card(d).view(d.studio());
                CAPTURE(roomName(rooms[r]));
                CAPTURE(play);
                CAPTURE(int(h));
                REQUIRE(v.layer);
                const std::vector<ControlsCard::Label> ls = ControlsCard::labels(v);
                CHECK(ls.size() >= 3);
                for (const ControlsCard::Label& l : ls) {
                    CAPTURE(l.control);
                    CHECK((guide::findControl(l.control.c_str()) != nullptr || l.control == "ls-x" || l.control == "ls-y" ||
                           l.control == "rs-x" || l.control == "rs-y"));
                    CHECK(!l.text.empty());
                }
                if (h == Btn::Count) {
                    // The always-there essentials: Start, F1, F2, Menu, and the slider.
                    for (const char* c : {"start", "f1", "f2", "menu", "slider"}) {
                        bool has = false;
                        for (const ControlsCard::Label& l : ls) has = has || l.control == c;
                        CAPTURE(c);
                        CHECK(has);
                    }
                } else {
                    // The held button is drawn held, with its own label where it has one.
                    CHECK(std::string(v.held) == (h == Btn::Select ? "select" : (h == Btn::R2 ? "r2" : "menu")));
                }
                // It draws without trouble, and without the heap, once the view has been laid out.
                d.frame();
                CHECK(d.drawAllocs < 12);
                if (h != Btn::Count) d.up(h);
                d.frame();
                ++views;
            }
            d.tap(Btn::B);
        }
        d.slider(false);
        d.frame();
    }
    CHECK(views == 32);
}

TEST_CASE("controls card: nothing else happens while it is open, though Start still plays") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::Left);   // NOTES, where A would place a note
    openControls(d);
    const int depth = d.doc().undoDepth();
    const int page = d.core().desk().current().page;
    for (Btn b : {Btn::A, Btn::B == Btn::B ? Btn::X : Btn::X, Btn::Y, Btn::Up, Btn::Down, Btn::Left, Btn::Right, Btn::L1,
                  Btn::R1, Btn::L2, Btn::L3, Btn::R3, Btn::F1, Btn::F2}) {
        d.tap(b);
        CHECK(card(d).isOpen());
    }
    d.stick(false, 1.f, 1.f);
    d.stick(true, -1.f, -1.f);
    d.frames(30);
    d.stick(false, 0.f, 0.f);
    d.stick(true, 0.f, 0.f);
    d.frame();
    // In PLAY, the keys play nothing.
    d.slider(true);
    d.frame();
    const int64_t from = d.heardFrames();
    d.down(Btn::Down);
    d.down(Btn::A);
    d.frames(20);
    d.up(Btn::Down);
    d.up(Btn::A);
    d.frame();
    CHECK(peakAbs(d.audio(), from, d.heardFrames()) < 1e-6);
    d.slider(false);
    d.frame();
    CHECK(d.doc().undoDepth() == depth);
    CHECK(d.core().desk().current().page == page);
    CHECK(d.core().desk().room() == RoomId::Notes);
    CHECK_FALSE(d.core().recorder().on());
    // Start plays and stops the tape, as everywhere.
    d.tap(Btn::Start);
    CHECK(d.studio().transport);
    d.tap(Btn::Start);
    CHECK_FALSE(d.studio().transport);
    CHECK(card(d).isOpen());
}

// ---- the guide card ----

TEST_CASE("guide card: a large code to the guide; A shows the welcome again, B goes back to the sheet") {
    TempDir dir;
    writeFile(fs::join(dir.path, "welcome.txt"), "Sandy\nA note.\n");
    Driver d(dir.path);
    d.tap(Btn::Menu);
    REQUIRE(d.app().selectSheetRow("guide"));
    d.tap(Btn::A);
    GuideCard& g = sheet(d).guide();
    REQUIRE(g.isOpen());
    REQUIRE(g.code().ok());
    CHECK(g.code().text == links::guide(""));
    CHECK(g.code().version <= 3);   // large modules: a version 3 code at 8 pixels a module
    d.tap(Btn::A);
    WelcomeCard& w = sheet(d).welcome();
    REQUIRE(w.isOpen());
    CHECK(w.text().name == "Sandy");   // what welcome.txt says, read at start
    CHECK(sheet(d).ownsMenu());
    d.tap(Btn::B);
    CHECK(w.isOpen());   // only A
    d.tap(Btn::A);
    CHECK_FALSE(w.isOpen());
    CHECK(g.isOpen());
    d.tap(Btn::B);
    CHECK_FALSE(g.isOpen());
    CHECK(sheet(d).isOpen());
}

// ---- the welcome ----

TEST_CASE("welcome: at the first start, once; A begins, and state.json remembers") {
    TempDir dir;
    {
        Driver d(helpConfig(dir.path, true, false));
        WelcomeCard& w = d.core().welcome();
        REQUIRE(w.isOpen());
        CHECK_FALSE(w.text().fromFile);   // no welcome.txt: no name
        // Its buttons stay its own: nothing reaches the room.
        d.chord(Btn::Menu, Btn::Right);
        d.tap(Btn::B);
        d.tap(Btn::Start);
        CHECK(w.isOpen());
        CHECK(d.core().desk().room() == RoomId::Sound);
        CHECK_FALSE(d.studio().transport);
        CHECK_FALSE(d.core().desk().sheetOpen());
        d.tap(Btn::A);
        CHECK_FALSE(w.isOpen());
        CHECK(d.doc().undoDepth() == 0);
        d.seconds(1.5);
    }
    CHECK(readAll(fs::join(dir.path, "state.json")).find("\"welcomeCard\": \"done\"") != std::string::npos);
    Driver again(helpConfig(dir.path, true, false));
    CHECK_FALSE(again.core().welcome().isOpen());
}

TEST_CASE("welcome: a start cut short shows it again; an older player's state.json never shows it") {
    TempDir dir;
    {
        Driver d(helpConfig(dir.path, true, false));
        REQUIRE(d.core().welcome().isOpen());
        d.frames(5);
    }   // switched off before A
    {
        Driver d(helpConfig(dir.path, true, false));
        CHECK(d.core().welcome().isOpen());
    }
    TempDir old;
    writeFile(fs::join(old.path, "state.json"), "{\n  \"noteLayout\": \"clockwise\"\n}\n");
    Driver d(helpConfig(old.path, true, false));
    CHECK_FALSE(d.core().welcome().isOpen());
}

TEST_CASE("welcome: greets by name from welcome.txt, which is read and never changed") {
    TempDir dir;
    const std::string path = fs::join(dir.path, "welcome.txt");
    const std::string body = "\xEF\xBB\xBFSandy\r\nHappy Christmas!\r\n\r\nLove, all of us.\r\n";
    writeFile(path, body);
    {
        Driver d(helpConfig(dir.path, true, false));
        WelcomeCard& w = d.core().welcome();
        REQUIRE(w.isOpen());
        CHECK(w.text().name == "Sandy");
        REQUIRE(w.text().note.size() == 3);
        CHECK(w.text().note[0] == "Happy Christmas!");
        d.frames(3);
        d.tap(Btn::A);
        d.seconds(1.5);
    }
    CHECK(readAll(path) == body);
    CHECK(fs::isFile(path));
}

TEST_CASE("welcome: whatever welcome.txt holds, the app starts and draws") {
    std::srand(11);
    for (int round = 0; round < 6; ++round) {
        TempDir dir;
        std::string bytes;
        if (round == 0) bytes = std::string(5 << 20, 'a');                   // a huge file, one line
        else if (round == 1) bytes = std::string(3000, '\n');               // only line ends
        else if (round == 2) bytes = std::string("\0\0\0\xFF\xFE", 5) + "x"; // a UTF-16 mark and NULs
        else {
            bytes.resize(size_t(std::rand() % 9000));
            for (char& ch : bytes) ch = char(std::rand() % 256);
        }
        writeFile(fs::join(dir.path, "welcome.txt"), bytes);
        Driver d(helpConfig(dir.path, true, false));
        StatCanvas stat;
        d.target = &stat;
        d.frames(3);
        CHECK(d.core().welcome().isOpen());
        CHECK(stat.total.texts > 0);
        d.target = &d.canvas;
        d.tap(Btn::A);
        CHECK_FALSE(d.core().welcome().isOpen());
    }
}

TEST_CASE("welcome: it comes before the update offer, which follows once it is closed") {
    TempDir dir;
    Driver d(helpConfig(dir.path, true, false));
    REQUIRE(d.core().welcome().isOpen());
    d.core().setUpdateClientForTests(std::unique_ptr<upd::UpdateClient>(new OfferClient()), true);
    d.frames(10);
    CHECK_FALSE(d.core().startCard().isOpen());   // the offer waits
    d.tap(Btn::A);
    d.frames(2);
    CHECK_FALSE(d.core().welcome().isOpen());
    REQUIRE(d.core().startCard().isOpen());   // the A that began did not count as playing
    CHECK(d.core().startCard().mode() == UpdatesCard::Mode::Offer);
}

// ---- tips ----

TEST_CASE("tips: one at a quiet moment, in the status strip, gone at a press") {
    TempDir dir;
    Driver d(helpConfig(dir.path, false, true));
    d.chord(Btn::Menu, Btn::Right);   // TAPE
    d.seconds(4.0);
    CHECK(d.studio().tip.empty());   // not yet: five seconds without a press
    d.seconds(1.5);
    REQUIRE_FALSE(d.studio().tip.empty());
    CHECK(d.core().desk().statusInfo().tip == d.studio().tip);
    CHECK(kit::tipShows(d.core().desk().statusInfo()));
    // Drawing it costs little.
    d.frame();
    CHECK(d.drawAllocs < 12);
    d.tap(Btn::Right);
    CHECK(d.studio().tip.empty());
    // Never over a message: one that comes takes the strip. (The next tip comes 45 seconds
    // after the last went, and stays ten at most.)
    d.seconds(50.0);
    REQUIRE_FALSE(d.studio().tip.empty());
    d.studio().say("saved");
    d.frame();
    CHECK(d.studio().tip.empty());
    // Not while the sheet is open, nor while recording.
    d.tap(Btn::Menu);
    d.seconds(60.0);
    CHECK(d.studio().tip.empty());
    CHECK_FALSE(kit::tipShows(d.core().desk().statusInfo()));
    d.tap(Btn::Menu);
}

TEST_CASE("tips: counted sessions; after five they stop by themselves, and the switch brings them back") {
    TempDir dir;
    for (int session = 1; session <= kTipSessions + 1; ++session) {
        Driver d(helpConfig(dir.path, false, true));
        CHECK(d.studio().sessions == session);
        d.seconds(6.0);
        CHECK(d.studio().tip.empty() == (session > kTipSessions));
        if (session <= kTipSessions) continue;
        // Turned back on in the sheet, they come again, and stay on.
        d.tap(Btn::Menu);
        REQUIRE(d.app().selectSheetRow("tips"));
        d.tap(Btn::Right);
        CHECK(d.studio().prefs.tips == TipsMode::On);
        d.tap(Btn::Menu);
        d.seconds(6.0);
        CHECK_FALSE(d.studio().tip.empty());
    }
    // What was seen is kept: a later session starts with tips not seen yet.
    const std::string state = readAll(fs::join(dir.path, "state.json"));
    CHECK(state.find("\"tipsSeen\": \"rooms") != std::string::npos);
}

TEST_CASE("tips: off in the sheet, none come") {
    TempDir dir;
    Driver d(helpConfig(dir.path, false, true));
    d.tap(Btn::Menu);
    REQUIRE(d.app().selectSheetRow("tips"));
    d.tap(Btn::Right);
    CHECK(d.studio().prefs.tips == TipsMode::Off);
    d.tap(Btn::Menu);
    d.seconds(120.0);
    CHECK(d.studio().tip.empty());
}

// ---- the fixes ----

TEST_CASE("Menu: a tap opens the sheet; a hold long enough to show the compass is no tap") {
    TempDir dir;
    Driver d(dir.path);
    Desk& desk = d.core().desk();
    // Held a moment: the compass is not drawn yet, and letting go is a tap.
    d.down(Btn::Menu);
    d.frames(8);
    CHECK(desk.compassOpen());
    CHECK_FALSE(desk.compassShowing());
    d.up(Btn::Menu);
    d.frame();
    CHECK(desk.sheetOpen());
    d.tap(Btn::Menu);
    CHECK_FALSE(desk.sheetOpen());
    // Held until the compass shows, then let go without a direction: nothing at all.
    d.down(Btn::Menu);
    d.frames(25);
    CHECK(desk.compassShowing());
    std::vector<kit::Hint> hints;
    desk.hints(hints);
    CHECK(hintFor(d, "MENU") == "let go: stay");
    d.up(Btn::Menu);
    d.frame();
    CHECK_FALSE(desk.compassOpen());
    CHECK_FALSE(desk.sheetOpen());
    CHECK(desk.room() == RoomId::Sound);
    // The same with the sheet open: a long hold leaves it open.
    d.tap(Btn::Menu);
    REQUIRE(desk.sheetOpen());
    d.down(Btn::Menu);
    d.frames(25);
    d.up(Btn::Menu);
    d.frame();
    CHECK(desk.sheetOpen());
    // A direction still picks a room at once, without waiting for the compass.
    d.tap(Btn::Menu);
    d.down(Btn::Menu);
    d.frame();
    d.tap(Btn::Right);
    d.up(Btn::Menu);
    d.frame();
    CHECK(desk.room() == RoomId::Tape);
    CHECK_FALSE(desk.sheetOpen());
}

TEST_CASE("TAPE: with Select held the D-pad stretches a selection and L1 / R1 jump to markers, as the manual says") {
    TempDir dir;
    Driver d(dir.path);
    d.chord(Btn::Menu, Btn::Right);
    Studio& s = d.studio();
    s.locate(4 * kBarFrames);
    d.frames(3);
    d.chord(Btn::Select, Btn::A);   // a marker at bar 5
    REQUIRE(d.doc().arrangement().markers == std::vector<int64_t>{4 * kBar});
    s.locate(kBarFrames);
    d.frames(3);
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Right);
    REQUIRE(s.tapeSel.on);
    CHECK(s.tapeSel.range.tickStart == kBar);
    CHECK(s.tapeSel.range.tickEnd == 2 * kBar);
    // R1 with Select held: not a bar further, but to the marker, and the selection starts there.
    d.tap(Btn::R1);
    d.frames(2);
    CHECK(std::llabs(s.live.tapeFrame - 4 * kBarFrames) <= 15);
    d.tap(Btn::Right);
    REQUIRE(s.tapeSel.on);
    CHECK(s.tapeSel.range.tickStart == 4 * kBar);
    CHECK(s.tapeSel.range.tickEnd == 5 * kBar);
    d.up(Btn::Select);
    d.frame();
}
