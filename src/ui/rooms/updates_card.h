// SPDX-License-Identifier: GPL-3.0-or-later
// The updates card (wave 8), drawn over the scene like the tape browser. Three uses:
//
//   Offer   at start, when the start-up check found a newer version before anything was
//           played: what is new in three lines; A installs, B leaves it for later.
//   Note    at start, after the launcher went back by itself: which version did not start and
//           which one runs again. A or B closes it.
//   Sheet   the system sheet's "updates" row: the running version and lane, the last check's
//           result, and rows: check now, install <version> (when one is on offer), and go back
//           to <version> (when one is kept), which takes A held for half a second, with a ring.
//
// Installing, from any of them, keeps the card up with a progress bar and the step it is on;
// B stops a download (what came is kept for next time). When the new version is in place the
// card says so and the app restarts into it. A failure says why, and that nothing changed.
//
// It reads StudioHost::updateStatus() and acts through the host. UI thread only.
#pragma once

#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "ui/kit/chrome.h"
#include "ui/kit/hold.h"
#include "ui/rooms/studio.h"

namespace nr {

class UpdatesCard {
public:
    enum class Mode { Offer, Note, Sheet };
    enum class Did { Nothing, Close };
    enum Row : int { kCheck = 0, kInstall, kBack };

    void open(Mode mode, const Studio& s);
    void close();
    bool isOpen() const { return open_; }
    Mode mode() const { return mode_; }
    // The launcher's note ("back <from> <to> auto|hand"), for Mode::Note.
    void setNote(const std::string& note) { note_ = note; }

    // A button edge while the card is open. Close: the card has closed itself (B, or done).
    Did button(Studio& s, Btn b, bool down);
    // Once a frame while open: the hold on "go back".
    void update(Studio& s);
    void draw(Canvas& c, const Studio& s) const;
    void hints(const Studio& s, std::vector<kit::Hint>& out) const;

    // The rows the sheet's card has now, in order.
    std::vector<int> rows(const Studio& s) const;
    int selected() const { return sel_; }

private:
    bool open_ = false;
    Mode mode_ = Mode::Sheet;
    int sel_ = kCheck;
    std::string note_;
    kit::Hold hold_;   // A on "go back"
};

}  // namespace nr
