// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/tape_browser.h"

#include <cstdio>
#include <ctime>

#include "model/names.h"
#include "ui/kit/draw.h"

namespace nr {

namespace {

constexpr int kDelete = 1;   // what the hold is for

// "2:05", "empty" for a tape with nothing on it, "..." while the length is still being read.
void lengthText(double seconds, char* buf, size_t size) {
    if (seconds < 0.0) std::snprintf(buf, size, "...");
    else if (seconds < 0.5) std::snprintf(buf, size, "empty");
    else std::snprintf(buf, size, "%d:%02d", int(seconds + 0.5) / 60, int(seconds + 0.5) % 60);
}

// How long ago a tape was saved, in words. Ages rather than dates: they read at a glance, and
// a handheld's clock is not always set.
void ageText(int64_t savedAt, int64_t now, char* buf, size_t size) {
    buf[0] = 0;
    if (savedAt <= 0) return;
    const int64_t ago = now - savedAt;
    if (ago < 90) std::snprintf(buf, size, "just now");
    else if (ago < 3600) std::snprintf(buf, size, "%d min ago", int(ago / 60));
    else if (ago < 86400) std::snprintf(buf, size, "%d h ago", int(ago / 3600));
    else if (ago < 2 * 86400) std::snprintf(buf, size, "yesterday");
    else if (ago < 60 * 86400) std::snprintf(buf, size, "%d days ago", int(ago / 86400));
    else {
        const std::time_t t = std::time_t(savedAt);
        std::tm tm = std::tm();
        if (const std::tm* local = std::localtime(&t)) tm = *local;
        std::strftime(buf, size, "%d %b %Y", &tm);
    }
}

}  // namespace

void TapeBrowser::open(Studio& s) {
    open_ = true;
    keys_.close();
    hold_.cancel();
    s.host.refreshTapes();
    seen_ = s.host.tapesRevision();
    // Start on the tape that is open.
    const std::vector<TapeInfo>& list = s.host.tapes();
    int at = 0;
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].open) at = int(i);
    top_ = 0;
    place(s, at);
}

void TapeBrowser::close() {
    open_ = false;
    keys_.close();
    hold_.cancel();
}

std::string TapeBrowser::selectedName(const Studio& s) const {
    const std::vector<TapeInfo>& list = s.host.tapes();
    return sel_ >= 0 && size_t(sel_) < list.size() ? list[size_t(sel_)].name : std::string();
}

bool TapeBrowser::select(const Studio& s, const std::string& name) {
    const std::vector<TapeInfo>& list = s.host.tapes();
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].name != name) continue;
        place(s, int(i));
        return true;
    }
    return false;
}

void TapeBrowser::place(const Studio& s, int index) {
    const int n = int(s.host.tapes().size());
    sel_ = n > 0 ? clamp(index, 0, n - 1) : 0;
    selName_ = selectedName(s);
    // A row of what comes next stays in sight where there is one, as in the system sheet.
    const int last = n - kVisibleRows;
    if (sel_ - 1 < top_) top_ = sel_ - 1;
    if (sel_ + 1 > top_ + kVisibleRows - 1) top_ = sel_ + 1 - (kVisibleRows - 1);
    top_ = clamp(top_, 0, last > 0 ? last : 0);
}

void TapeBrowser::follow(const Studio& s) {
    seen_ = s.host.tapesRevision();
    if (!select(s, selName_)) place(s, sel_);
}

TapeBrowser::Did TapeBrowser::button(Studio& s, Btn b, bool down) {
    if (!open_) return Did::Stayed;
    if (keys_.isOpen()) {
        switch (keys_.button(b, down, s.time)) {
        case kit::Keyboard::Result::Done:
            // The app says why when it will not have the name; the keyboard stays up for
            // another try.
            if (s.host.renameTape(renaming_, keys_.text())) {
                selName_ = tidyName(keys_.text());
                keys_.close();
                follow(s);
            }
            break;
        case kit::Keyboard::Result::Cancelled: keys_.close(); break;
        default: break;
        }
        return Did::Stayed;
    }

    const std::vector<TapeInfo>& list = s.host.tapes();
    const bool have = sel_ >= 0 && size_t(sel_) < list.size();
    if (b == Btn::B && !down) {
        // Let go before the ring was full: nothing is deleted.
        if (hold_.release() == kDelete && have) s.say("hold to delete " + list[size_t(sel_)].name);
        return Did::Stayed;
    }
    if (!down) return Did::Stayed;
    if (b != Btn::B) hold_.cancel();   // one thing at a time
    const bool select = s.isHeld(Btn::Select) && b != Btn::Select;
    const int n = int(list.size());

    switch (b) {
    case Btn::Up:
        if (n > 0) place(s, (sel_ + n - 1) % n);
        break;
    case Btn::Down:
        if (n > 0) place(s, (sel_ + 1) % n);
        break;
    case Btn::A:
        if (!have || select) break;
        s.host.openTape(list[size_t(sel_)].name);
        return Did::Left;
    case Btn::X:
        if (select) {
            if (!have) break;
            renaming_ = list[size_t(sel_)].name;
            keys_.open("rename tape", renaming_);
        } else {
            s.host.newTape();
            return Did::Left;
        }
        break;
    case Btn::Y:
        if (have && !select) s.host.duplicateTape(list[size_t(sel_)].name);
        break;
    case Btn::B:
        if (!select) return Did::Back;
        if (!have) break;
        if (list[size_t(sel_)].open) s.say("this tape is open: open another first");
        else hold_.begin(kDelete, s.time);
        break;
    default: break;
    }
    return Did::Stayed;
}

void TapeBrowser::update(Studio& s) {
    if (!open_) return;
    keys_.update(s.time);
    if (hold_.update(s.time) == kDelete && !selName_.empty()) s.host.deleteTape(selName_);
    if (s.host.tapesRevision() != seen_) follow(s);
}

void TapeBrowser::draw(Canvas& c, const Studio& s) const {
    if (!open_) return;
    const Theme& t = theme();
    const Rect scene = layout::kScene;
    c.fillRect(scene.x, scene.y, scene.w, scene.h, t.background.alpha(0.78f));

    const std::vector<TapeInfo>& list = s.host.tapes();
    const int n = int(list.size());
    const int shown = n < kVisibleRows ? (n > 0 ? n : 1) : kVisibleRows;
    const float w = 760.f, rowH = 44.f, head = 56.f;
    const float h = head + rowH * float(kVisibleRows) + 14.f;
    const float x = scene.cx() - w * 0.5f, y = scene.cy() - h * 0.5f;
    c.fillRoundedRect(x, y, w, h, 14.f, t.panel);
    c.strokeRoundedRect(x + 0.75f, y + 0.75f, w - 1.5f, h - 1.5f, 14.f, t.body, stroke::kHair);
    kit::caps(c, x + 28.f, y + 36.f, "tapes", 14.f, kit::dim());
    char buf[48];
    std::snprintf(buf, sizeof buf, "%d on the shelf", n);
    kit::caps(c, x + w - 28.f, y + 36.f, buf, 12.f, kit::dim(), AlignRight | AlignBaseline);

    if (n == 0) {
        kit::caps(c, x + w * 0.5f, y + head + 40.f, "no tapes here yet: x makes one", 14.f, kit::dim(), AlignCenter | AlignBaseline);
    }
    const int64_t now = int64_t(std::time(nullptr));
    for (int i = 0; i < shown && top_ + i < n; ++i) {
        const TapeInfo& tape = list[size_t(top_ + i)];
        const float ry = y + head + rowH * float(i);
        const bool sel = top_ + i == sel_;
        const float base = ry + rowH * 0.5f + 8.f, mid = ry + rowH * 0.5f;
        if (sel) c.fillRoundedRect(x + 12.f, ry + 3.f, w - 38.f, rowH - 6.f, 8.f, kit::raised());
        // The open tape wears a dot.
        if (tape.open) c.fillCircle(x + 32.f, mid, 4.5f, t.neutral);
        kit::fitText(c, x + 50.f, base, tape.name, tape.open ? Font::Medium : Font::Regular, 23.f, 360.f,
                     sel || tape.open ? t.neutral : kit::dim());
        lengthText(tape.seconds, buf, sizeof buf);
        c.text(x + 500.f, base, buf, Font::Light, 22.f, sel ? t.neutral : kit::dim(), AlignRight | AlignBaseline);
        if (sel && hold_.holding() == kDelete) {
            // The ring takes the place of the age while it fills.
            kit::holdRing(c, x + 572.f, mid, hold_.progress(s.time), "delete");
        } else {
            ageText(tape.savedAt, now, buf, sizeof buf);
            kit::caps(c, x + w - 46.f, base - 2.f, buf, 12.f, kit::dim(), AlignRight | AlignBaseline);
        }
    }

    if (n > kVisibleRows) {
        // Where the window is on the list.
        const float tx = x + w - 16.f, ty = y + head + 6.f, th = rowH * float(kVisibleRows) - 12.f;
        c.line(tx, ty, tx, ty + th, t.body, 3.f, Cap::Round);
        const float span = th * float(kVisibleRows) / float(n);
        const float at = ty + (th - span) * float(top_) / float(n - kVisibleRows);
        c.line(tx, at, tx, at + span, t.neutral, 3.f, Cap::Round);
    }

    keys_.draw(c, scene);
}

void TapeBrowser::hints(const Studio& s, std::vector<kit::Hint>& out) const {
    using namespace kit;
    if (keys_.isOpen()) {
        keys_.hints(out);
        return;
    }
    if (hold_.holding() == kDelete) {
        out.push_back(holdHint("B", "keep holding", "delete", true));
        return;
    }
    if (s.isHeld(Btn::Select)) {
        out.push_back(capHint("X", "rename"));
        out.push_back(holdHint("B", "", "delete"));
        return;
    }
    out.push_back(dpadHint(kArmUp | kArmDown, "tape"));
    out.push_back(capHint("A", "open"));
    out.push_back(capHint("X", "new"));
    out.push_back(capHint("Y", "copy"));
    out.push_back(capHint("SEL", "more"));
    out.push_back(capHint("B", "back"));
}

}  // namespace nr
