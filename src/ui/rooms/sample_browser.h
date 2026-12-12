// SPDX-License-Identifier: GPL-3.0-or-later
// The sample browser (wave 7): every sample in the library, the player's own apart from the ones
// shipped with the app, each with its length and the tracks of the open tape that play it. It is
// reached from the system sheet ("samples") and shown in its place, as the tape browser is.
//
//   D-pad up / down   move the highlight (it goes round at the ends)
//   L1 / R1           the previous / next group: yours, each of your kits, shipped, each shipped kit
//   A                 hear the highlighted sample, plain, on the focused track; again, stop
//   Select + X        rename it, on the on-screen keyboard (ui/kit/keyboard.h). Yours only
//   Select + B        held for half a second: delete it. The file goes to the trash folder; the
//                     open tape's sounds that played it go silent and keep its name. Yours only
//   B                 back to the system sheet
//
// Opening it looks at the samples folder again (StudioHost::rescanSamples), so files and kit
// folders copied to the card while the app runs come in. The work itself is the app's; the
// browser asks, and the app says what happened in the status strip.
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

class SampleBrowser {
public:
    enum class Did : uint8_t {
        Stayed = 0,   // the browser is still up
        Back = 1,     // B: show the sheet's own list again
    };
    static constexpr int kVisibleRows = 9;

    void open(Studio& s);
    void close(Studio& s);
    bool isOpen() const { return open_; }

    Did button(Studio& s, Btn b, bool down);
    // Once a frame: the delete hold, the keyboard's repeats, and a library that has changed.
    void update(Studio& s);
    void draw(Canvas& c, const Studio& s) const;
    void hints(const Studio& s, std::vector<kit::Hint>& out) const;

    // ---- for tests ----
    // The library index under the highlight, or -1.
    int selected() const;
    // Puts the highlight on the sample called `name`; false when the list has none.
    bool select(const Studio& s, const std::string& name);
    bool typing() const { return keys_.isOpen(); }
    kit::Keyboard& keyboard() { return keys_; }
    bool deleting() const { return hold_.holding() != 0; }
    // How many rows the list has (headers included), and how many of them are samples.
    int rowCount() const { return (int)rows_.size(); }
    int sampleCount() const;

private:
    struct Row {
        int index = -1;          // a library sample; -1 for a group's heading
        bool own = false;        // the player's: it can be renamed and deleted
        std::string heading;     // a heading's text, in capitals
    };

    void rebuild(const Studio& s);
    void place(int row);                      // moves the highlight and scrolls to it
    void moveBy(int dir);                     // to the next sample row that way, round the ends
    void jumpGroup(int dir);
    void users(const Studio& s);              // who plays what, when the tape or the library changed

    bool open_ = false;
    std::vector<Row> rows_;
    int sel_ = -1, top_ = 0;
    int selIndex_ = -1;                       // the highlighted sample, kept by index across rebuilds
    uint32_t seenLibrary_ = 0xFFFFFFFFu;
    int seenCount_ = -1;
    uint64_t seenSound_ = 0;
    std::vector<uint8_t> users_;              // per library index: a bit for each track that plays it
    int own_ = 0, shipped_ = 0;
    kit::Keyboard keys_;
    int renaming_ = -1;                       // the sample the keyboard is naming
    kit::Hold hold_;                          // Select + B
    int holding_ = -1;                        // the sample the ring is for
};

}  // namespace nr
