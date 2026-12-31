// SPDX-License-Identifier: GPL-3.0-or-later
// The Desk: the four rooms, the input model, and the screen around them.
//
// Input model (DESIGN.md section 3, docs/controls.md):
//   - The slider gives EDIT or PLAY. In EDIT, holding L2 borrows PLAY; in PLAY, holding R2
//     borrows EDIT. "PLAY" and "EDIT" below mean the mode in effect.
//   - Always: Start play / stop, F1 record, F2 undo, Select + F2 redo.
//   - Menu held: the compass. D-pad up SOUND, right TAPE, down MIX, left NOTES, or a flick of
//     either stick the same way; L1 / R1 focus the previous / next track. The compass is drawn
//     once Menu has been held for kTapSeconds; a release before that, with none of those, is a
//     tap and toggles the system sheet. A hold long enough to show the compass is not a tap: let
//     go without a direction, it changes nothing (wave 9).
//   - PLAY: the KeySurface, or the ChordSurface on a track whose surface is chords. Select +
//     L1 / R1 switches between the two; Select held shows the perform page (strum, arpeggio)
//     in the parameter band for the sticks to set, and Select + L2 turns the arpeggio on / off. EDIT: the sticks and colour buttons move
//     the room's page (ParamController); the rest of the buttons go to the room.
//     With Select held (on chords, Select + R2) the eight buttons are the track's patch quick
//     slots (ui/sound/quick_slots.h).
//   - The second row of parameters: R2 held, or in a room that says so (SOUND) R2 toggles it,
//     and it goes back to the main row when the page or the room changes.
//   - The D-pad in EDIT: with a colour button held, fine adjust for that colour. Otherwise the
//     room's own, or in a room that says so (SOUND) fine adjust for the last-touched cell,
//     which is blue until something on the page has been touched.
//   - The clock face (ui/rooms/chord_clock.h), while it is open, has every button and both sticks but
//     Menu, Start, F1, and F2.
// Button edges are taken in the order they happened (InputFrame::events).
#pragma once

#include <memory>
#include <vector>

#include "gfx/canvas.h"
#include "ui/kit/chrome.h"
#include "ui/rooms/chord_clock.h"
#include "ui/rooms/chord_surface.h"
#include "ui/rooms/key_surface.h"
#include "ui/rooms/params.h"
#include "ui/rooms/perform_page.h"
#include "ui/rooms/room.h"
#include "ui/rooms/system_sheet.h"
#include "ui/sound/quick_slots.h"

namespace nr {

std::unique_ptr<Room> makeSoundRoom();
std::unique_ptr<Room> makeTapeRoom();
std::unique_ptr<Room> makeMixRoom();
std::unique_ptr<Room> makeNotesRoom();

class Desk {
public:
    static constexpr double kTapSeconds = 0.3;
    static constexpr float kFlickOn = 0.6f;    // a stick past this picks a room while Menu is held
    static constexpr float kFlickOff = 0.3f;   // ... and must come back under this before the next pick

    explicit Desk(Studio& s);
    ~Desk();

    // Every button edge in order, then the sticks. Call once per frame after Studio::time and
    // Studio::dt are set.
    void input(const InputFrame& frame);
    // Once per frame after input.
    void update();
    // After the engine has been given a snapshot.
    void afterSnapshot();
    void draw(Canvas& c);
    // A different tape is open: forget per-tape state.
    void projectChanged();

    RoomId room() const { return room_; }
    void setRoom(RoomId room);
    Room& current() { return *rooms_[(int)room_]; }
    Room& roomAt(RoomId room) { return *rooms_[(int)room]; }
    // Menu is held: its buttons pick rooms and tracks.
    bool compassOpen() const { return compass_; }
    // ... and the compass is drawn: Menu has been held past a tap.
    bool compassShowing() const;
    bool sheetOpen() const { return sheet_.isOpen(); }
    SystemSheet& sheet() { return sheet_; }
    KeySurface& keys() { return keys_; }
    ChordSurface& chords() { return chords_; }
    ChordClock& clock() { return clock_; }
    const PerformPage& performPage() const { return performPage_; }
    ParamController& params() { return params_; }
    // Select is held in PLAY on a synth track: the parameter band is the perform page.
    bool performShowing() const;
    int row() const { return s_.altRow ? 1 : 0; }
    // The cell the D-pad nudges where it nudges: the last one touched, or the first one the
    // page has when that one is empty.
    int nudgeHue() const;

    // Hints for the current state (also used by tests).
    void hints(std::vector<kit::Hint>& out) const;
    // What the status strip shows now (also used by tests): the transport, the record light and
    // its overdub mark, the counter, and the rest.
    kit::StatusInfo statusInfo() const;

private:
    void edge(const BtnEvent& e);
    void playEdge(const BtnEvent& e);
    bool slotsShowing() const;  // the quick slots have the eight buttons
    void editEdge(const BtnEvent& e);
    void updateMode();
    void watch();               // releases notes and gestures when mode, room, or focus changed
    void flick(const InputFrame& f);
    void pick(RoomId room);     // a room chosen on the compass
    void turnPage(int dir);
    void pageChanged();         // the row and the nudge mark go back to where they start
    bool pageHasSecondRow() const;
    void cycleFocus(int dir);
    void drawCompass(Canvas& c);
    void drawStatus(Canvas& c);

    Studio& s_;
    std::unique_ptr<Room> rooms_[4];
    RoomId room_ = RoomId::Sound;
    KeySurface keys_;
    ChordSurface chords_;
    ChordClock clock_;                // the clock-face chord editor, over any room
    PerformPage performPage_;
    QuickSlots quick_;                // the track's patch slots, on the eight buttons
    ParamController performParams_;   // the sticks on the perform page
    bool performWas_ = false;         // it was showing last frame
    // R2 with Select held: a press let go within kTapSeconds, with nothing touched meanwhile, turns
    // the perform page.
    bool r2Tap_ = false;
    double r2At_ = 0.0;
    uint32_t playSwallowed_ = 0;      // PLAY buttons whose press the Desk kept: their releases too
    ParamController params_;
    SystemSheet sheet_;

    bool compass_ = false;
    bool menuUsed_ = false;
    double menuAt_ = 0.0;       // when Menu went down
    bool flickArmed_[2] = {true, true};   // left stick, right stick

    struct Colour {
        bool down = false;
        double at = 0.0;
        bool used = false;      // a D-pad press or a reset happened while it was down
        bool select = false;    // Select was held when it went down
    };
    Colour colour_[4];

    bool rowToggled_ = false;   // the second row, where R2 toggles it
    int lastHue_ = 0;           // the last-touched cell of the page
    RoomId pageRoom_ = RoomId::Sound;   // the room and page the two above belong to
    int pageSeen_ = 0;

    bool lastPlay_ = false;
    RoomId lastRoom_ = RoomId::Sound;
    int lastFocus_ = 0;
    bool lastOverlay_ = false;

    std::vector<kit::Hint> hintScratch_;   // kept between frames
};

}  // namespace nr
