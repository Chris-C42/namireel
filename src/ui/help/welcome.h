// SPDX-License-Identifier: GPL-3.0-or-later
// The welcome (wave 9). At the first start on a device (no state.json yet) a card welcomes the
// player: the gull, a few words on what NamiReel is, a QR code to the guide's quick start, and
// "A: begin". It is shown once; the guide card can show it again.
//
// If the data folder holds welcome.txt (written by whoever gives the Brick), the card greets the
// player by name and shows the giver's note: the first line is the name, the rest the note. The
// file is read, never written or removed. It may be anything: UTF-8 with or without a byte-order
// mark, Windows or Unix line ends, very long, or not text at all. parseWelcome() keeps what can be
// shown (valid UTF-8, no control characters: ui/help/welcome_text.h), and the card clips what does
// not fit.
#pragma once

#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "ui/help/qr.h"
#include "ui/help/welcome_text.h"
#include "ui/input.h"
#include "ui/kit/chrome.h"

namespace nr {

class WelcomeCard {
public:
    enum class Did { Nothing, Close };

    void open(const WelcomeText& text);
    void close() { open_ = false; }
    bool isOpen() const { return open_; }
    const WelcomeText& text() const { return text_; }

    // A closes it ("begin"); nothing else does anything.
    Did button(Btn b, bool down);
    // Over the whole screen but the hint bar.
    void draw(Canvas& c) const;
    void hints(std::vector<kit::Hint>& out) const;

    // The lines the card would draw for the giver's note at this width, at most `maxLines`.
    static std::vector<std::string> noteLines(Canvas& c, const WelcomeText& t, float width, float size, int maxLines);

private:
    // Its words, laid out at the first frame after it opens, not every frame.
    void layOut(Canvas& c) const;

    bool open_ = false;
    WelcomeText text_;
    QrMatrix code_;
    mutable bool laidOut_ = false;
    mutable std::string hello_, address_;
    mutable std::vector<std::string> note_, about_;
};

}  // namespace nr
