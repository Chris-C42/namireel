// SPDX-License-Identifier: GPL-3.0-or-later
// An on-screen keyboard for typing a short name with the gamepad. It knows nothing about what
// is being named: whoever opens it hands it the buttons, draws it, and reads the text when it
// says it is done.
//
//     kb.open("rename tape", "reef wave");
//     ...
//     switch (kb.button(e.button, e.down, s.time)) {         // every edge while kb.isOpen()
//     case kit::Keyboard::Result::Done: rename(kb.text()); kb.close(); break;
//     case kit::Keyboard::Result::Cancelled: kb.close(); break;
//     default: break;
//     }
//     kb.update(s.time);                                     // once a frame: held keys repeat
//     kb.draw(canvas, layout::kScene);                       // over whatever is behind it
//     kb.hints(hints);                                       // in place of the room's own
//
// Done does not close it: the owner may refuse the text (a name that is taken), say why, and
// leave the keyboard up for another try.
//
// Keys: four rows of ten. Digits, then the letters as on a typewriter, with a hyphen, and at
// the end of the last row space, delete, and done. Lower case only: names are shown in small
// capitals, and folders on a FAT card do not tell the cases apart.
//
//   D-pad   move over the keys (it goes round at the edges; held, it repeats)
//   A       type the key under the highlight
//   B       delete the last character (held, it repeats)
//   X       space
//   R1      done
//   L1      cancel
#pragma once

#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "ui/input.h"
#include "ui/kit/chrome.h"
#include "ui/theme.h"

namespace nr {
namespace kit {

class Keyboard {
public:
    enum class Result : uint8_t { None = 0, Done = 1, Cancelled = 2 };

    static constexpr int kRows = 4, kCols = 10;
    static constexpr char kSpace = ' ', kDelete = '\b', kDone = '\n';   // what key() gives for the last three keys
    static constexpr double kRepeatAfter = 0.4, kRepeatEvery = 0.1;

    // `title` says what is being named. Typing stops at maxLength characters.
    void open(const std::string& title, const std::string& text, int maxLength = 24);
    void close() { open_ = false; }
    bool isOpen() const { return open_; }
    const std::string& text() const { return text_; }

    Result button(Btn b, bool down, double now);
    void update(double now);
    void draw(Canvas& c, const Rect& area) const;
    void hints(std::vector<Hint>& out) const;

    // The key under the highlight, and where it is (for tests).
    char key() const { return keyAt(row_, col_); }
    int row() const { return row_; }
    int col() const { return col_; }
    static char keyAt(int row, int col);
    // Puts the highlight on a key; false when the keyboard has no such key.
    bool moveTo(char key);

private:
    void move(int dRow, int dCol);
    Result press(char key);

    bool open_ = false;
    std::string title_, text_;
    int max_ = 24;
    int row_ = 1, col_ = 0;
    Btn held_ = Btn::Count;   // the button that repeats while it is down
    double repeatAt_ = 0.0;
};

}  // namespace kit
}  // namespace nr
