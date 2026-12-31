// SPDX-License-Identifier: GPL-3.0-or-later
// The controls card (wave 9): the system sheet's "controls" row. One drawn page for the room and
// slider position the player was in: the Brick (ui/help/brick_view.h) with the essential controls
// of that room's map labelled (guide/maps.json), the sticks' directions in their colours, the
// shoulder buttons from above, and a small QR code to that room's map in the web guide.
//
// While it is open:
//   - Select, R2, or Menu held redraws it with that layer's controls, for as long as it is held;
//     letting go goes back to the base layer. Where a room has no layer for the button held, the
//     base layer shows with that button's own entry, drawn held.
//   - The slider can be moved: the card follows it.
//   - B closes it, and the sheet with it: back to the room.
//   - Nothing else does anything: the buttons neither play nor edit. Start still plays and stops
//     the tape (it is always available), and the tape may go on playing.
//
// Which layer shows (view()):
//   base, slider at EDIT     the room's EDIT layer (SOUND's PATCH page: its own layer), with the
//                            always-there essentials (Start, F1, F2, Menu, the slider) added
//   base, slider at PLAY     NOTES: step entry; elsewhere the PLAY map's keys, pads (a drum track),
//                            or chords (a track on the chord surface)
//   Menu held                the rooms and tracks (the "always" map's Menu layer)
//   Select held              the room's Select layer; at PLAY, the chords' Select layer on the
//                            chord surface, else the "always" Select layer
//   R2 held                  the room's R2 layer at EDIT (TAPE, MIX, NOTES); at PLAY on the keys or
//                            pads, where R2 borrows EDIT, the room's EDIT layer
// A base view labels the essentials; a held view labels every entry of its layer.
#pragma once

#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "ui/help/brick_view.h"
#include "ui/help/guide_data.h"
#include "ui/help/qr.h"
#include "ui/kit/chrome.h"
#include "ui/rooms/studio.h"

namespace nr {

class ControlsCard {
public:
    enum class Did { Nothing, Close };

    // Opens for the room under the sheet; `roomPage` is the name of the page showing there
    // ("patch" on SOUND's PATCH page).
    void open(const Studio& s, const std::string& roomPage);
    void close() { open_ = false; }
    bool isOpen() const { return open_; }

    // A button edge while the card is open. Close: B.
    Did button(Studio& s, Btn b, bool down);
    void draw(Canvas& c, const Studio& s) const;
    void hints(const Studio& s, std::vector<kit::Hint>& out) const;

    // What it shows now.
    struct View {
        const guide::Map* map = nullptr;
        const guide::Layer* layer = nullptr;
        const guide::Layer* always = nullptr;   // the always-there essentials added to a base view
        const guide::Layer* base = nullptr;     // the layer with nothing held, for the held button's own entry
        const char* held = "";                  // "menu", "select", "r2", or "" (the base)
        bool fallback = false;                  // held, but drawn on the base layer
        bool play = false;                      // the slider
        RoomId room = RoomId::Sound;
        const char* page = "";                  // the guide's page for it: "maps/tape.html"
    };
    View view(const Studio& s) const;
    const char* editLayer() const;
    // The labels it draws for a view, in the order of its layer.
    struct Label {
        std::string control;   // a brick.json id, or a stick's axis ("ls-x")
        std::string text;
        bool essential = false;
    };
    static std::vector<Label> labels(const View& v);
    // The code it shows for a view's page; nullptr when it has none.
    const QrMatrix* code(const View& v) const;

private:
    // What a view draws, worked out when the view changes rather than every frame.
    struct Drawn {
        bool valid = false;
        const guide::Layer* layer = nullptr;
        const char* held = "";
        bool play = false, fallback = false;
        RoomId room = RoomId::Sound;
        std::vector<BrickLabel> labels;
        std::vector<LabelPlace> places;
        BrickState st;
        std::string title, mode, heldText, pageText, address;
        std::vector<std::string> note;
        const QrMatrix* qr = nullptr;
    };
    void prepare(Canvas& c, const View& v) const;

    bool open_ = false;
    RoomId room_ = RoomId::Sound;
    std::string roomPage_;
    std::vector<QrMatrix> codes_;   // one per map page, made when the card first opens
    mutable Drawn drawn_;
};

}  // namespace nr
