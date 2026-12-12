// SPDX-License-Identifier: GPL-3.0-or-later
// A room: one of the four top-level screens. It draws the scene area, offers parameter pages,
// and handles the EDIT-mode buttons the shared controls leave to it. PLAY, the sticks, fine
// adjust, the second row, and the always-available buttons are handled by the Desk; a room
// says here how it wants R2 and the D-pad treated.
#pragma once

#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "ui/kit/chrome.h"
#include "ui/rooms/page_model.h"
#include "ui/rooms/studio.h"

namespace nr {

class Room {
public:
    virtual ~Room() {}
    virtual RoomId id() const = 0;

    // The room's parameter pages; nullptr when it has none.
    virtual PageModel* model() { return nullptr; }
    int page = 0;

    virtual void enter(Studio& s) {}
    // EDIT: a D-pad press while no colour button is held. True when it did something.
    virtual bool dpad(Studio& s, Btn b) { return false; }
    // EDIT: Select + a D-pad press. False passes it on as a plain D-pad press.
    virtual bool selectDpad(Studio& s, Btn b) { return false; }
    // True when the D-pad, with nothing held, nudges the last-touched parameter (SOUND): left
    // and right one step, up and down ten. dpad() is then never called.
    virtual bool dpadNudges() const { return false; }
    // True when R2 toggles the second row of parameters here (SOUND) instead of showing it
    // only while held.
    virtual bool rowToggles() const { return false; }
    // EDIT: L1 (-1) or R1 (+1). False lets the Desk turn the page.
    virtual bool shoulder(Studio& s, int dir) { return false; }
    // EDIT: a short tap of a colour button (Y X B A as 0..3) with no D-pad press during it.
    virtual void tap(Studio& s, int hue, bool select) {}
    // True when Select + tap is the room's own gesture (MIX: solo). Reset then needs a long
    // press with Select instead.
    virtual bool selectTaps() const { return false; }
    // EDIT: first refusal on every button edge that reaches the room (after Menu and the
    // compass, Start, F1, F2, and the system sheet). Return true to keep the edge: the Desk
    // then does nothing with it, so its colour, D-pad, R2, and shoulder handling above is
    // skipped. A room that keeps a button's press must keep its release too. This is how a
    // room runs something modal, such as a list the D-pad moves through.
    virtual bool button(Studio& s, const BtnEvent& e) { return false; }
    // EDIT: true while the room wants the sticks for itself. The Desk then lets go of the
    // page's parameters and calls sticks() once per frame instead of moving them.
    virtual bool ownsSticks(const Studio& s) const { return false; }
    // axes: lx, ly, rx, ry, each -1..1, up and right positive.
    virtual void sticks(Studio& s, const float axes[4]) {}
    // Once per frame.
    virtual void update(Studio& s) {}

    // ---- for a room that runs an editor of its own (NOTES) ----

    // The mode, the room, the focused track, or an overlay (the compass, the system sheet)
    // changed. A button the room was following may never report its release to it now: drop
    // whatever gesture was in progress.
    virtual void letGo(Studio& s) {}
    // The four cells of the showing row, after the Desk has filled them from the page: the
    // room may mark, hide, or re-colour them before they are drawn.
    virtual void dressCells(const Studio& s, int row, kit::CellView cells[4]) const {}
    // False when Select + a colour button does not reset that colour's parameter here,
    // because the room uses those buttons itself; the hint bar then does not offer it.
    virtual bool selectResets() const { return true; }

    // PLAY: first refusal on every button edge that reaches the play surface (the eight
    // keys, the shoulders, L2), as button() is for EDIT. Return true to keep the edge: the
    // surface then neither sounds nor shifts anything for it. A room that keeps a button's
    // press must keep its release too.
    virtual bool playButton(Studio& s, const BtnEvent& e) { return false; }
    // PLAY: a key of the play surface (0..7) has just started its note, or let it go. Not
    // called for edges the room kept.
    virtual void played(Studio& s, int key, int note, bool down) {}
    // PLAY: once per frame, before the play surface gets the sticks (axes as for sticks()).
    // Return true when the room used them; the surface then sees both sticks at rest.
    virtual bool playSticks(Studio& s, const float axes[4]) { return false; }
    // PLAY: return true, having filled `out`, to replace the usual play hints.
    virtual bool playHints(const Studio& s, std::vector<kit::Hint>& out) const { return false; }
    // PLAY: the two diamonds in the hint bar, already filled with the surface's notes or
    // pads. Return true after changing them.
    virtual bool playKeys(const Studio& s, kit::PlayKeys& keys) const { return false; }

    // The scene area (layout::kScene). touched: the colour a stick is moving, or -1.
    virtual void draw(Canvas& c, Studio& s, int touched) = 0;
    // EDIT hints for the room, before the always-available ones.
    virtual void hints(const Studio& s, std::vector<kit::Hint>& out) const = 0;

    void clampPage(const Studio& s);
};

// The small caption in the top-left corner of the scene: room, title, page name, page marks.
void drawRoomCaption(Canvas& c, const char* room, const std::string& title, const std::string& pageName, int page,
                     int pages);

}  // namespace nr
