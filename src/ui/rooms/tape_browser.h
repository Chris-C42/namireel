// SPDX-License-Identifier: GPL-3.0-or-later
// The tape browser: every tape on the shelf with its length and when it was last saved. It is
// reached from the system sheet ("tapes") and shown in its place.
//
//   D-pad up / down   move the highlight
//   A                 open the highlighted tape (the open one is put away first)
//   X                 a new tape, with a name made up for it
//   Y                 copy the highlighted tape ("reef wave" gives "reef wave 2")
//   Select + X        rename it, on the on-screen keyboard (ui/kit/keyboard.h)
//   Select + B        held for half a second: delete it. The tape goes to the trash folder; the
//                     open tape cannot be deleted
//   B                 back to the system sheet
//
// The work itself is the app's (StudioHost): the browser only asks, and the app says what
// happened in the status strip.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "ui/kit/chrome.h"
#include "ui/kit/hold.h"
#include "ui/kit/keyboard.h"
#include "ui/rooms/studio.h"

namespace nr {

class TapeBrowser {
public:
    // What a button did, as far as the sheet around the browser is concerned.
    enum class Did : uint8_t {
        Stayed = 0,   // the browser is still up
        Back = 1,     // B: show the sheet's own list again
        Left = 2,     // a tape was opened or made: close the whole sheet
    };
    static constexpr int kVisibleRows = 9;

    void open(Studio& s);
    void close();
    bool isOpen() const { return open_; }

    Did button(Studio& s, Btn b, bool down);
    // Once a frame: the delete hold, the keyboard's repeats, and a list that has changed.
    void update(Studio& s);
    void draw(Canvas& c, const Studio& s) const;
    void hints(const Studio& s, std::vector<kit::Hint>& out) const;

    // ---- for tests ----
    int selected() const { return sel_; }
    // The highlighted tape's name; empty when the shelf is empty.
    std::string selectedName(const Studio& s) const;
    // Puts the highlight on a tape; false when there is none of that name.
    bool select(const Studio& s, const std::string& name);
    bool typing() const { return keys_.isOpen(); }
    kit::Keyboard& keyboard() { return keys_; }
    bool deleting() const { return hold_.holding() != 0; }

private:
    void place(const Studio& s, int index);   // moves the highlight and scrolls to it
    void follow(const Studio& s);             // keeps the highlight on its tape when the list changes

    bool open_ = false;
    int sel_ = 0, top_ = 0;
    std::string selName_;       // the tape under the highlight, by name
    uint32_t seen_ = 0;         // the list's revision when it was last looked at
    kit::Keyboard keys_;
    std::string renaming_;      // the tape the keyboard is naming
    kit::Hold hold_;            // Select + B
};

}  // namespace nr
