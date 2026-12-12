// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/updates_card.h"

#include <cstdio>

#include "ui/kit/draw.h"

namespace nr {

namespace {

using upd::Phase;

constexpr int kBackHold = 1;

const upd::UpdateStatus& statusOf(const Studio& s) {
    static const upd::UpdateStatus kNone;
    const upd::UpdateStatus* p = s.host.updateStatus();
    return p ? *p : kNone;
}

bool offerStands(const upd::UpdateStatus& st) {
    return !st.offered.empty() && !st.goingBack && (st.phase == Phase::Offer || st.phase == Phase::Failed);
}

std::string megabytes(int64_t bytes) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.1f", double(bytes) / double(1 << 20));
    return buf;
}

// Words laid into lines no wider than `width`, at most `maxLines` (the last one cut short).
std::vector<std::string> wrap(Canvas& c, const std::string& text, Font f, float size, float width, int maxLines) {
    std::vector<std::string> lines;
    std::string line, word;
    size_t i = 0;
    while (i <= text.size()) {
        const char ch = i < text.size() ? text[i] : ' ';
        ++i;
        if (ch != ' ') {
            word.push_back(ch);
            continue;
        }
        if (word.empty()) continue;
        const std::string tryLine = line.empty() ? word : line + " " + word;
        if (!line.empty() && c.textWidth(tryLine.c_str(), f, size) > width) {
            lines.push_back(line);
            line = word;
        } else {
            line = tryLine;
        }
        word.clear();
        if (int(lines.size()) == maxLines) return lines;
    }
    if (!line.empty() && int(lines.size()) < maxLines) lines.push_back(line);
    return lines;
}

// The four steps of an install, the one under way bright.
void drawSteps(Canvas& c, float x, float y, Phase p) {
    const Theme& t = theme();
    static const char* const kNames[4] = {"download", "check", "unpack", "test"};
    int at = 0;
    switch (p) {
    case Phase::Downloading: at = 0; break;
    case Phase::Verifying: at = 1; break;
    case Phase::Unpacking: at = 2; break;
    case Phase::Testing: at = 3; break;
    default: at = 4; break;
    }
    float cx = x;
    for (int i = 0; i < 4; ++i) {
        // Done: a dim dot. Under way: a bright dot in a ring. To come: an outline.
        if (i < at) {
            c.fillCircle(cx + 5.f, y - 5.f, 4.f, kit::dim());
        } else if (i == at) {
            c.fillCircle(cx + 5.f, y - 5.f, 4.f, t.neutral);
            c.strokeCircle(cx + 5.f, y - 5.f, 8.f, t.neutral, 1.5f);
        } else {
            c.strokeCircle(cx + 5.f, y - 5.f, 4.f, t.body, 2.f);
        }
        kit::caps(c, cx + 20.f, y, kNames[i], 13.f, i == at ? t.neutral : kit::dim());
        cx += 20.f + kit::capsWidth(c, kNames[i], 13.f) + 30.f;
    }
}

void drawBar(Canvas& c, float x, float y, float w, float share) {
    const Theme& t = theme();
    c.line(x, y, x + w, y, t.body, 6.f, Cap::Round);
    if (share > 0.f) c.line(x, y, x + w * (share > 1.f ? 1.f : share), y, t.neutral, 6.f, Cap::Round);
}

// What the card says about the last check, in the sheet.
std::string checkText(const upd::UpdateStatus& st) {
    switch (st.phase) {
    case Phase::Idle: return "not checked yet";
    case Phase::Checking: return "checking...";
    case Phase::UpToDate: return "up to date";
    case Phase::NoAnswer: return "no answer: " + st.detail;
    case Phase::Offer: return st.offered + " is out";
    case Phase::Failed: return "installing " + st.offered + " failed";
    default: return std::string();
    }
}

}  // namespace

void UpdatesCard::open(Mode mode, const Studio& s) {
    open_ = true;
    mode_ = mode;
    sel_ = kCheck;
    hold_.cancel();
    (void)s;
}

void UpdatesCard::close() {
    open_ = false;
    hold_.cancel();
}

std::vector<int> UpdatesCard::rows(const Studio& s) const {
    const upd::UpdateStatus& st = statusOf(s);
    std::vector<int> r;
    r.push_back(kCheck);
    if (offerStands(st)) r.push_back(kInstall);
    if (!st.previous.empty()) r.push_back(kBack);
    return r;
}

UpdatesCard::Did UpdatesCard::button(Studio& s, Btn b, bool down) {
    if (!open_) return Did::Nothing;
    const upd::UpdateStatus& st = statusOf(s);
    if (!down) {
        if (b == Btn::A && hold_.down() == kBackHold && hold_.release() == kBackHold)
            s.say("hold A to go back to " + st.previous);
        return Did::Nothing;
    }
    if (upd::installing(st.phase)) {
        // Installing: the card stays until it is done; B stops a download.
        if (b == Btn::B) {
            if (st.phase == Phase::Downloading) s.host.cancelUpdate();
            else if (st.phase != Phase::Ready) s.say("one moment");
        }
        return Did::Nothing;
    }
    switch (mode_) {
    case Mode::Note:
        if (b == Btn::A || b == Btn::B) {
            close();
            return Did::Close;
        }
        return Did::Nothing;
    case Mode::Offer:
        if (b == Btn::A && offerStands(st)) s.host.installUpdate();
        else if (b == Btn::B) {
            close();
            return Did::Close;
        }
        return Did::Nothing;
    case Mode::Sheet: break;
    }
    const std::vector<int> r = rows(s);
    int at = 0;
    for (size_t i = 0; i < r.size(); ++i)
        if (r[i] == sel_) at = int(i);
    switch (b) {
    case Btn::Up:
        hold_.cancel();
        sel_ = r[size_t((at + int(r.size()) - 1) % int(r.size()))];
        break;
    case Btn::Down:
        hold_.cancel();
        sel_ = r[size_t((at + 1) % int(r.size()))];
        break;
    case Btn::A:
        if (sel_ == kCheck) s.host.checkUpdates();
        else if (sel_ == kInstall) s.host.installUpdate();
        else if (sel_ == kBack) hold_.begin(kBackHold, s.time);
        break;
    case Btn::B:
        close();
        return Did::Close;
    default: break;
    }
    return Did::Nothing;
}

void UpdatesCard::update(Studio& s) {
    if (!open_) return;
    if (mode_ == Mode::Sheet && !upd::installing(statusOf(s).phase)) {
        // The rows come and go with the status: keep the selection on one that is there. (While
        // installing they are not shown, and the selection waits.)
        const std::vector<int> r = rows(s);
        bool there = false;
        for (int x : r) there = there || x == sel_;
        if (!there) {
            sel_ = r[0];
            hold_.cancel();
        }
    }
    if (hold_.update(s.time) == kBackHold) s.host.goBackVersion();
}

void UpdatesCard::draw(Canvas& c, const Studio& s) const {
    if (!open_) return;
    const Theme& t = theme();
    const upd::UpdateStatus& st = statusOf(s);
    const Rect scene = layout::kScene;
    c.fillRect(scene.x, scene.y, scene.w, scene.h, t.background.alpha(0.82f));

    const float w = 640.f, h = 392.f;
    const float x = scene.cx() - w * 0.5f, y = scene.cy() - h * 0.5f;
    const float in = x + 36.f, textW = w - 72.f;
    c.fillRoundedRect(x, y, w, h, 14.f, t.panel);
    c.strokeRoundedRect(x + 0.75f, y + 0.75f, w - 1.5f, h - 1.5f, 14.f, t.body, stroke::kHair);

    const char* head = mode_ == Mode::Offer ? "new version" : (mode_ == Mode::Note ? "went back" : "updates");
    kit::caps(c, in, y + 38.f, head, 14.f, kit::dim());
    // The stable lane is the ordinary one and is not named: only another lane says so.
    if (!st.lane.empty() && st.lane != "stable") kit::caps(c, x + w - 36.f, y + 38.f, st.lane + " lane", 12.f, kit::dim(), AlignRight | AlignBaseline);

    char buf[160];
    if (upd::installing(st.phase)) {
        // ---- installing: the step, the bar, and what to expect ----
        if (st.phase == Phase::Ready) {
            std::snprintf(buf, sizeof buf, "%s %s", st.goingBack ? "going back to" : "restarting into", st.offered.c_str());
            c.text(in, y + 104.f, buf, Font::Medium, 34.f, t.neutral);
            c.text(in, y + 150.f, st.goingBack ? "NamiReel starts again on the version from before."
                                               : "In place and checked. NamiReel starts again on it.",
                   Font::Regular, 21.f, kit::dim());
            c.text(in, y + 182.f, "Your tapes and samples stay as they are.", Font::Regular, 21.f, kit::dim());
            drawBar(c, in, y + 250.f, textW, 1.f);
            return;
        }
        std::snprintf(buf, sizeof buf, "installing %s", st.offered.c_str());
        c.text(in, y + 104.f, buf, Font::Medium, 34.f, t.neutral);
        drawSteps(c, in, y + 152.f, st.phase);
        const float share = st.total > 0 ? float(double(st.got) / double(st.total)) : 0.f;
        drawBar(c, in, y + 196.f, textW, st.phase == Phase::Downloading ? share : 1.f);
        if (st.phase == Phase::Downloading) {
            std::snprintf(buf, sizeof buf, "%s of %s MB", megabytes(st.got).c_str(), megabytes(st.total).c_str());
            c.text(in, y + 236.f, buf, Font::Light, 22.f, t.neutral);
            std::snprintf(buf, sizeof buf, "%d %%", int(share * 100.f));
            c.text(x + w - 36.f, y + 236.f, buf, Font::Light, 22.f, t.neutral, AlignRight | AlignBaseline);
        } else {
            const char* what = st.phase == Phase::Verifying ? "checking the download against what was published"
                               : st.phase == Phase::Unpacking ? "unpacking beside the version you have"
                                                               : "making sure the new version starts";
            c.text(in, y + 236.f, what, Font::Regular, 21.f, kit::dim());
        }
        c.text(in, y + 300.f, "It restarts by itself when it is done.", Font::Regular, 21.f, kit::dim());
        c.text(in, y + 330.f, "Your tapes and samples stay as they are.", Font::Regular, 21.f, kit::dim());
        return;
    }

    if (st.phase == Phase::Failed && mode_ != Mode::Note) {
        std::snprintf(buf, sizeof buf, "%s could not be installed", st.offered.c_str());
        c.text(in, y + 104.f, buf, Font::Medium, 30.f, t.neutral);
        float ly = y + 150.f;
        for (const std::string& l : wrap(c, st.detail, Font::Regular, 21.f, textW, 3)) {
            c.text(in, ly, l.c_str(), Font::Regular, 21.f, kit::dim());
            ly += 30.f;
        }
        std::snprintf(buf, sizeof buf, "Nothing was changed: this is still %s.", st.running.c_str());
        c.text(in, ly + 16.f, buf, Font::Regular, 21.f, t.neutral);
        if (mode_ == Mode::Offer) return;
    }

    switch (mode_) {
    case Mode::Offer: {
        if (st.phase == Phase::Failed) return;
        std::snprintf(buf, sizeof buf, "NamiReel %s", st.offered.c_str());
        c.text(in, y + 104.f, buf, Font::Medium, 38.f, t.neutral);
        std::snprintf(buf, sizeof buf, "you have %s", st.running.c_str());
        kit::caps(c, in, y + 136.f, buf, 13.f, kit::dim());
        c.line(in, y + 158.f, x + w - 36.f, y + 158.f, t.body, stroke::kHair, Cap::Butt);
        float ly = y + 200.f;
        for (const std::string& n : st.notes) {
            c.fillCircle(in + 5.f, ly - 7.f, 3.5f, t.neutral);
            kit::fitText(c, in + 22.f, ly, n, Font::Regular, 23.f, textW - 22.f, t.neutral);
            ly += 38.f;
        }
        if (st.detail == "stopped") {
            std::snprintf(buf, sizeof buf, "download stopped at %s of %s MB: A carries on", megabytes(st.got).c_str(),
                          megabytes(st.total).c_str());
            kit::caps(c, in, y + h - 30.f, buf, 12.f, kit::dim());
        } else {
            kit::caps(c, in, y + h - 30.f, "a later start offers it again", 12.f, kit::dim());
        }
        return;
    }
    case Mode::Note: {
        // "back <from> <to> auto|hand"
        std::string from, to;
        {
            const size_t a = note_.find(' '), b = a == std::string::npos ? a : note_.find(' ', a + 1);
            const size_t e = b == std::string::npos ? b : note_.find(' ', b + 1);
            if (b != std::string::npos) {
                from = note_.substr(a + 1, b - a - 1);
                to = note_.substr(b + 1, e == std::string::npos ? std::string::npos : e - b - 1);
            }
        }
        std::snprintf(buf, sizeof buf, "this is %s again", to.c_str());
        c.text(in, y + 104.f, buf, Font::Medium, 34.f, t.neutral);
        float ly = y + 160.f;
        std::snprintf(buf, sizeof buf, "%s did not start, so NamiReel went back to the version you had before.",
                      from.c_str());
        for (const std::string& l : wrap(c, buf, Font::Regular, 22.f, textW, 3)) {
            c.text(in, ly, l.c_str(), Font::Regular, 22.f, t.neutral);
            ly += 32.f;
        }
        ly += 12.f;
        std::snprintf(buf, sizeof buf, "%s will not be offered again; the version after it will.", from.c_str());
        for (const std::string& l : wrap(c, buf, Font::Regular, 22.f, textW, 2)) {
            c.text(in, ly, l.c_str(), Font::Regular, 22.f, kit::dim());
            ly += 32.f;
        }
        return;
    }
    case Mode::Sheet: break;
    }

    // ---- the sheet's card ----
    if (st.phase != Phase::Failed) {
        std::snprintf(buf, sizeof buf, "NamiReel %s", st.running.c_str());
        c.text(in, y + 100.f, buf, Font::Medium, 34.f, t.neutral);
        kit::fitText(c, in, y + 140.f, "last check: " + checkText(st), Font::Regular, 21.f, textW, kit::dim());
        kit::fitText(c, in, y + 196.f, "With Wi-Fi on, a newer version is offered when NamiReel starts.", Font::Regular,
                     19.f, textW, kit::dim());
    }
    const std::vector<int> r = rows(s);
    const float rowH = 44.f;
    float ry = y + h - 26.f - rowH * float(r.size());
    for (int row : r) {
        const bool sel = row == sel_;
        if (sel) c.fillRoundedRect(x + 18.f, ry + 3.f, w - 36.f, rowH - 6.f, 8.f, kit::raised());
        const float base = ry + rowH * 0.5f + 8.f, mid = ry + rowH * 0.5f;
        std::string label;
        if (row == kCheck) label = st.phase == Phase::Checking ? "checking..." : "check now";
        else if (row == kInstall) label = "install " + st.offered;
        else label = "go back to " + st.previous;
        c.text(in, base, label.c_str(), Font::Regular, 23.f, sel ? t.neutral : kit::dim());
        if (row == kInstall && sel && !st.notes.empty()) {
            kit::fitText(c, x + w - 36.f, base - 2.f, st.notes[0], Font::Regular, 17.f, 300.f, kit::dim(),
                         AlignRight | AlignBaseline);
        }
        if (row == kBack && sel) {
            if (hold_.holding() == kBackHold) kit::holdRing(c, x + w - 170.f, mid, hold_.progress(s.time), "go back");
            else kit::caps(c, x + w - 36.f, base - 2.f, "hold a", 12.f, kit::dim(), AlignRight | AlignBaseline);
        }
        ry += rowH;
    }
}

void UpdatesCard::hints(const Studio& s, std::vector<kit::Hint>& out) const {
    if (!open_) return;
    const upd::UpdateStatus& st = statusOf(s);
    if (upd::installing(st.phase)) {
        if (st.phase == Phase::Downloading) out.push_back(kit::capHint("B", "stop"));
        return;
    }
    switch (mode_) {
    case Mode::Note: out.push_back(kit::capHint("A", "ok")); return;
    case Mode::Offer:
        if (offerStands(st)) out.push_back(kit::capHint("A", st.phase == Phase::Failed ? "try again" : "install"));
        out.push_back(kit::capHint("B", "later"));
        return;
    case Mode::Sheet: break;
    }
    out.push_back(kit::dpadHint(kit::kArmUp | kit::kArmDown, "select"));
    if (sel_ == kCheck) out.push_back(kit::capHint("A", "check"));
    else if (sel_ == kInstall) out.push_back(kit::capHint("A", "install"));
    else out.push_back(kit::holdHint("A", "", "go back", hold_.down() == kBackHold));
    out.push_back(kit::capHint("B", "back"));
}

}  // namespace nr
