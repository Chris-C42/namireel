// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/kit/keyboard.h"

#include <cstdio>

#include "ui/kit/draw.h"

namespace nr {
namespace kit {

namespace {

const char kKeys[Keyboard::kRows][Keyboard::kCols + 1] = {
    "1234567890",
    "qwertyuiop",
    "asdfghjkl-",
    "zxcvbnm \b\n",
};

bool repeats(Btn b) { return b == Btn::Up || b == Btn::Down || b == Btn::Left || b == Btn::Right || b == Btn::B; }

}  // namespace

char Keyboard::keyAt(int row, int col) {
    if (row < 0 || row >= kRows || col < 0 || col >= kCols) return 0;
    return kKeys[row][col];
}

void Keyboard::open(const std::string& title, const std::string& text, int maxLength) {
    open_ = true;
    title_ = title;
    max_ = maxLength > 1 ? maxLength : 1;
    text_ = text.size() > size_t(max_) ? text.substr(0, size_t(max_)) : text;
    row_ = 1;
    col_ = 0;
    held_ = Btn::Count;
}

bool Keyboard::moveTo(char key) {
    for (int r = 0; r < kRows; ++r) {
        for (int c = 0; c < kCols; ++c) {
            if (kKeys[r][c] != key) continue;
            row_ = r;
            col_ = c;
            return true;
        }
    }
    return false;
}

void Keyboard::move(int dRow, int dCol) {
    row_ = (row_ + dRow + kRows) % kRows;
    col_ = (col_ + dCol + kCols) % kCols;
}

Keyboard::Result Keyboard::press(char key) {
    if (key == kDone) return Result::Done;
    if (key == kDelete) {
        if (!text_.empty()) text_.erase(text_.size() - 1);
        return Result::None;
    }
    if (key == 0 || text_.size() >= size_t(max_)) return Result::None;
    // No space to begin with, and no two together: the name would only be tidied afterwards.
    if (key == kSpace && (text_.empty() || text_[text_.size() - 1] == ' ')) return Result::None;
    text_ += key;
    return Result::None;
}

Keyboard::Result Keyboard::button(Btn b, bool down, double now) {
    if (!open_) return Result::None;
    if (!down) {
        if (b == held_) held_ = Btn::Count;
        return Result::None;
    }
    if (repeats(b)) {
        held_ = b;
        repeatAt_ = now + kRepeatAfter;
    }
    switch (b) {
    case Btn::Up: move(-1, 0); break;
    case Btn::Down: move(1, 0); break;
    case Btn::Left: move(0, -1); break;
    case Btn::Right: move(0, 1); break;
    case Btn::A: return press(key());
    case Btn::B: return press(kDelete);
    case Btn::X: return press(kSpace);
    case Btn::R1: return Result::Done;
    case Btn::L1: return Result::Cancelled;
    default: break;
    }
    return Result::None;
}

void Keyboard::update(double now) {
    if (!open_ || held_ == Btn::Count) return;
    while (now >= repeatAt_ - 1e-9) {
        repeatAt_ += kRepeatEvery;
        switch (held_) {
        case Btn::Up: move(-1, 0); break;
        case Btn::Down: move(1, 0); break;
        case Btn::Left: move(0, -1); break;
        case Btn::Right: move(0, 1); break;
        case Btn::B: press(kDelete); break;
        default: break;
        }
    }
}

void Keyboard::draw(Canvas& c, const Rect& area) const {
    if (!open_) return;
    const Theme& t = theme();
    c.fillRect(area.x, area.y, area.w, area.h, t.background.alpha(0.86f));

    const float keyW = 82.f, keyH = 56.f, gap = 8.f;
    const float gridW = keyW * float(kCols) + gap * float(kCols - 1);
    const float w = gridW + 56.f, h = 148.f + (keyH + gap) * float(kRows) + 14.f;
    const float x = area.cx() - w * 0.5f, y = area.cy() - h * 0.5f;
    c.fillRoundedRect(x, y, w, h, 14.f, t.panel);
    c.strokeRoundedRect(x + 0.75f, y + 0.75f, w - 1.5f, h - 1.5f, 14.f, t.body, stroke::kHair);
    caps(c, x + 28.f, y + 34.f, title_, 14.f, dim());
    char count[24];
    std::snprintf(count, sizeof count, "%d / %d", int(text_.size()), max_);
    caps(c, x + w - 28.f, y + 34.f, count, 12.f, dim(), AlignRight | AlignBaseline);

    // The name as typed so far, with a caret where the next letter goes.
    const float tx = x + 28.f, base = y + 100.f, size = 46.f;
    const std::string shown = upper(text_);
    c.text(tx, base, shown.c_str(), Font::Light, size, t.neutral, AlignLeft | AlignBaseline, 2.f);
    const float tw = c.textWidth(shown.c_str(), Font::Light, size, 2.f);
    if (text_.size() < size_t(max_)) c.fillRect(tx + tw + 5.f, base - 36.f, 3.f, 42.f, t.neutral);
    c.line(tx, base + 16.f, x + w - 28.f, base + 16.f, t.body, 2.f, Cap::Butt);

    // The keys: every outline in one stroke, then the highlight, then the letters.
    const float gx = x + 28.f, gy = y + 148.f;
    c.beginPath();
    for (int r = 0; r < kRows; ++r)
        for (int k = 0; k < kCols; ++k)
            if (r != row_ || k != col_)
                c.roundedRect(gx + float(k) * (keyW + gap) + 0.75f, gy + float(r) * (keyH + gap) + 0.75f, keyW - 1.5f, keyH - 1.5f, 9.f);
    c.stroke(t.body, stroke::kHair);
    c.fillRoundedRect(gx + float(col_) * (keyW + gap), gy + float(row_) * (keyH + gap), keyW, keyH, 9.f, t.neutral);
    for (int r = 0; r < kRows; ++r) {
        for (int k = 0; k < kCols; ++k) {
            const bool on = r == row_ && k == col_;
            const float cx = gx + float(k) * (keyW + gap) + keyW * 0.5f, cy = gy + float(r) * (keyH + gap) + keyH * 0.5f;
            const char key = kKeys[r][k];
            const Color col = on ? t.background : t.neutral;
            if (key == kSpace || key == kDelete || key == kDone) {
                caps(c, cx, cy + 1.f, key == kSpace ? "space" : (key == kDelete ? "delete" : "done"), 13.f, col,
                     AlignCenter | AlignMiddle);
            } else {
                const char label[2] = {char(key >= 'a' && key <= 'z' ? key - 'a' + 'A' : key), 0};
                c.text(cx, cy + 1.f, label, Font::Regular, 26.f, col, AlignCenter | AlignMiddle);
            }
        }
    }
}

void Keyboard::hints(std::vector<Hint>& out) const {
    out.push_back(dpadHint(kArmUp | kArmDown | kArmLeft | kArmRight, "key"));
    out.push_back(capHint("A", "type"));
    out.push_back(capHint("B", "delete"));
    out.push_back(capHint("X", "space"));
    out.push_back(capHint("R1", "done"));
    out.push_back(capHint("L1", "cancel"));
}

}  // namespace kit
}  // namespace nr
