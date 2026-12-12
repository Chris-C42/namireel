// SPDX-License-Identifier: GPL-3.0-or-later
// The system sheet (Menu tap), in four groups:
//   help          controls (the controls card for the room under the sheet, ui/help/controls_card.h)
//                 and guide (the guide card: a QR code to the web guide, and the welcome again,
//                 ui/help/guide_card.h). At the top, where a newcomer looks first (wave 9); the
//                 sheet still opens on tempo
//   the tape      tempo, key, scale, machine, and the machine's character (0 to 200 %; the
//                 clean machine has none, and the row is shown inactive there)
//   the player    note layout, count-in and its style, record quantize with its swing and
//                 strength, click while recording, the record mode (replace or overdub: what a
//                 take does to what it lands on; app/recorder.h), and what F1 records ("record
//                 as": notes, the track's sound, or the microphone; app/take_recorder.h), and the
//                 first-day tips (on, off; ui/help/tips.h)
//   actions       tapes (the tape browser, ui/rooms/tape_browser.h), samples (the sample
//                 browser, ui/rooms/sample_browser.h), new tape, save now, export mix,
//                 export mix + tracks, updates (the updates card, ui/rooms/updates_card.h; only
//                 where the run has updates: the Brick Pro and scripted runs), quit
//
// D-pad up / down selects a row, left / right changes its value, A runs an action, B (or
// another Menu tap) closes. L1 / R1 change the tempo by ten; on the swing and strength rows
// they change that row by ten instead, and on the character row by 50 % (left / right: 5 %).
// There are more rows than fit, so the list scrolls to keep the selected row in sight, and a
// bar at its right edge shows where it is.
//
// Every tape value changed while the sheet is open becomes one undo step, "settings", when it
// closes. The player's preferences (ui/rooms/prefs.h) are not part of the tape: they change at
// once, are never undo steps, and are kept for the next session.
#pragma once

#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "ui/help/controls_card.h"
#include "ui/help/guide_card.h"
#include "ui/help/welcome.h"
#include "ui/kit/chrome.h"
#include "ui/rooms/sample_browser.h"
#include "ui/rooms/studio.h"
#include "ui/rooms/tape_browser.h"
#include "ui/rooms/updates_card.h"

namespace nr {

class SystemSheet {
public:
    // The rows in the order they are listed. Scripts and tests reach a row by its label (`row
    // LABEL`, selectRow), never by counting, so rows can be added anywhere.
    enum Row : int {
        kControls = 0, kGuide,
        kTempo, kKey, kScale, kMachine, kCharacter,
        kLayout, kCountIn, kCountStyle, kRecQuantize, kSwing, kStrength, kRecClick, kRecMode, kRecAs, kTips,
        kTapes, kSamples, kNewTape, kSave, kExport, kExportTracks, kUpdates, kQuit, kRows
    };
    static constexpr int kVisibleRows = 11;   // what the scene's height holds at a readable size

    bool isOpen() const { return open_; }
    int selected() const { return sel_; }
    int firstVisible() const { return top_; }
    // `roomPage` names the page showing in the room under the sheet ("patch"), for the controls card.
    void open(Studio& s, const std::string& roomPage = "");
    void close(Studio& s);
    // A button edge while the sheet is open (Menu is the Desk's).
    void button(Studio& s, Btn b, bool down);
    // Once a frame while the sheet is open: the tape browser's hold and keyboard.
    void update(Studio& s);
    // The project was replaced under the sheet (new tape): forget pending changes.
    void forget() { changes_ = 0; }
    // The tape browser, shown in the sheet's place while it is open.
    TapeBrowser& browser() { return browser_; }
    // The sample browser (wave 7), the same way.
    SampleBrowser& samples() { return samples_; }
    // The updates card (wave 8), the same way.
    UpdatesCard& updates() { return updates_; }
    // The help cards (wave 9), the same way: the controls card, the guide card, and the welcome
    // shown again from the guide card.
    ControlsCard& controls() { return controls_; }
    GuideCard& guide() { return guide_; }
    WelcomeCard& welcome() { return welcome_; }
    // Something is open over the whole screen, the parameter band too (the controls card, the
    // welcome): the room need not be drawn under it.
    bool coversRoom() const { return open_ && (controls_.isOpen() || welcome_.isOpen()); }
    // Menu belongs to what is open (the controls card shows the rooms layer while it is held).
    bool ownsMenu() const { return open_ && (controls_.isOpen() || welcome_.isOpen()); }
    // A card or a browser is open over the list.
    bool cardOpen() const;
    // Whether a row is in the list now: "updates" only where the run has updates.
    static bool rowShown(const Studio& s, int row);
    // The label a row is drawn with.
    static const char* rowLabel(int row);
    // Scripted runs (wave 8): select the row with this label ("export mix"), as the D-pad would,
    // so a script does not count rows. False when the sheet is closed, something is open over
    // it, or no row with that label is in the list now.
    bool selectRow(const Studio& s, const std::string& label);

    void draw(Canvas& c, const Studio& s) const;
    void hints(const Studio& s, std::vector<kit::Hint>& out) const;

private:
    void change(Studio& s, int row, int dir);
    void commit(Studio& s, ArrangementPtr next);
    // The rows in the list now, in order.
    std::vector<int> shownRows(const Studio& s) const;
    void select(const Studio& s, int row);
    static bool isAction(int row);
    void step(const Studio& s, int dir);   // the next row shown, up or down, round the ends

    bool open_ = false;
    int sel_ = kTempo;   // the sheet opens on tempo, the row most used
    int top_ = 0;       // the first row showing, as a place in shownRows()
    int changes_ = 0;   // "settings" steps committed since the sheet opened
    TapeBrowser browser_;
    SampleBrowser samples_;
    UpdatesCard updates_;
    ControlsCard controls_;
    GuideCard guide_;
    WelcomeCard welcome_;
    std::string roomPage_;
};

}  // namespace nr
