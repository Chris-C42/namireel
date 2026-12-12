// SPDX-License-Identifier: GPL-3.0-or-later
// The guide card (wave 9): the system sheet's "guide" row. A large QR code to the players' guide
// on the web, its address in plain words, and a line saying what is there. A shows the welcome
// again (ui/help/welcome.h); B goes back to the sheet.
#pragma once

#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "ui/help/qr.h"
#include "ui/kit/chrome.h"
#include "ui/rooms/studio.h"

namespace nr {

class GuideCard {
public:
    enum class Did { Nothing, Back, Welcome };

    void open();
    void close() { open_ = false; }
    bool isOpen() const { return open_; }

    Did button(Btn b, bool down);
    void draw(Canvas& c) const;
    void hints(std::vector<kit::Hint>& out) const;

    const QrMatrix& code() const { return code_; }

private:
    bool open_ = false;
    QrMatrix code_;
    std::string address_;   // as people read it
};

}  // namespace nr
