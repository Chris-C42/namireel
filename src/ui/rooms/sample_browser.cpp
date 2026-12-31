// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/sample_browser.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "engines/inst/sample_library.h"
#include "ui/kit/draw.h"
#include "ui/sound/kit_ui.h"

namespace nr {

namespace {

constexpr int kDelete = 1;   // what the hold is for

std::string upperOf(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = (char)std::toupper((unsigned char)c);
    return out;
}

bool byName(const SampleLibrary& lib, int a, int b) {
    const std::string& x = lib.name(a);
    const std::string& y = lib.name(b);
    return std::lexicographical_compare(x.begin(), x.end(), y.begin(), y.end(), [](char p, char q) {
        return std::tolower((unsigned char)p) < std::tolower((unsigned char)q);
    });
}

// A heading's text as small capitals draw it, without building strings each frame.
void heading(Canvas& c, float x, float y, const std::string& upper, Color col) {
    c.text(x, y, upper.c_str(), Font::Medium, 12.f, col, AlignLeft | AlignBaseline, 1.5f);
}

}  // namespace

void SampleBrowser::open(Studio& s) {
    open_ = true;
    keys_.close();
    hold_.cancel();
    holding_ = -1;
    renaming_ = -1;
    // Files copied to the card since the app started come in; the list follows when they land.
    s.host.rescanSamples();
    seenLibrary_ = 0xFFFFFFFFu;
    rebuild(s);
    top_ = 0;
    // Start on the first of the player's own, or the first there is.
    sel_ = -1;
    for (size_t r = 0; r < rows_.size() && sel_ < 0; ++r)
        if (rows_[r].index >= 0) sel_ = int(r);
    place(sel_);
}

void SampleBrowser::close(Studio& s) {
    if (open_ && s.host.auditioning() >= 0) s.host.stopAudition();
    open_ = false;
    keys_.close();
    hold_.cancel();
}

int SampleBrowser::selected() const {
    return sel_ >= 0 && sel_ < (int)rows_.size() ? rows_[(size_t)sel_].index : -1;
}

int SampleBrowser::sampleCount() const {
    int n = 0;
    for (const Row& r : rows_) n += r.index >= 0 ? 1 : 0;
    return n;
}

bool SampleBrowser::select(const Studio& s, const std::string& name) {
    const SampleLibrary& lib = sampleLibrary();
    for (size_t r = 0; r < rows_.size(); ++r) {
        if (rows_[r].index < 0 || lib.name(rows_[r].index) != name) continue;
        place(int(r));
        return true;
    }
    return false;
}

// Groups, each under its heading: the player's loose samples by name, each of the player's kits
// in pad order, the shipped loose samples by name, each shipped kit.
void SampleBrowser::rebuild(const Studio& s) {
    const SampleLibrary& lib = sampleLibrary();
    seenLibrary_ = lib.revision();
    seenCount_ = lib.count();
    rows_.clear();
    own_ = shipped_ = 0;
    std::vector<int> mine, theirs;
    for (int i = 0; i < lib.count(); ++i) {
        const SampleInfo& in = lib.info(i);
        if (in.gone) continue;
        (in.shipped ? shipped_ : own_) += 1;
        if (!in.kit.empty()) continue;
        (in.shipped ? theirs : mine).push_back(i);
    }
    std::sort(mine.begin(), mine.end(), [&](int a, int b) { return byName(lib, a, b); });
    std::sort(theirs.begin(), theirs.end(), [&](int a, int b) { return byName(lib, a, b); });
    auto group = [&](const std::string& title, const std::vector<int>& samples, bool own) {
        if (samples.empty()) return;
        Row h;
        h.heading = upperOf(title);
        rows_.push_back(h);
        for (int i : samples) {
            Row r;
            r.index = i;
            r.own = own;
            rows_.push_back(r);
        }
    };
    auto kits = [&](bool shipped) {
        for (const KitFolder& k : lib.kits()) {
            if (k.shipped != shipped) continue;
            std::vector<int> members(k.members, k.members + k.count);
            group(std::string(shipped ? "shipped kit: " : "kit: ") + k.name, members, !shipped);
        }
    };
    group("yours", mine, true);
    kits(false);
    group("shipped", theirs, false);
    kits(true);
    // The highlight stays on its sample, or failing that near where it was.
    int at = -1;
    for (size_t r = 0; r < rows_.size() && at < 0; ++r)
        if (rows_[r].index >= 0 && rows_[r].index == selIndex_) at = int(r);
    if (at < 0 && !rows_.empty()) {
        at = clamp(sel_, 0, (int)rows_.size() - 1);
        if (rows_[(size_t)at].index < 0) {
            int down = at, up = at;
            while (down < (int)rows_.size() && rows_[(size_t)down].index < 0) ++down;
            while (up >= 0 && rows_[(size_t)up].index < 0) --up;
            at = down < (int)rows_.size() ? down : up;
        }
    }
    sel_ = at;
    place(sel_);
    users(s);
}

void SampleBrowser::users(const Studio& s) {
    const SampleLibrary& lib = sampleLibrary();
    seenSound_ = s.doc.soundRevision();
    users_.assign((size_t)lib.count(), 0);
    const Project& p = s.doc.project();
    for (int t = 0; t < kTracks; ++t) {
        const ModuleState& ms = p.sounds[(size_t)t].instrument;
        const uint8_t bit = uint8_t(1u << t);
        if (kitui::isSampler(ms)) {
            const int k = kitui::driftSample(ms);
            if (k >= 0 && k < lib.count()) users_[(size_t)k] |= bit;
        } else if (kitui::isKit(ms)) {
            for (const KitPad& pad : kitui::kitRef(ms).pads) {
                const int k = lib.find(pad.sample);
                if (k >= 0 && k < lib.count()) users_[(size_t)k] |= bit;
            }
        }
    }
}

void SampleBrowser::place(int row) {
    const int n = (int)rows_.size();
    if (n == 0 || row < 0) {
        sel_ = -1;
        selIndex_ = -1;
        top_ = 0;
        return;
    }
    sel_ = clamp(row, 0, n - 1);
    selIndex_ = rows_[(size_t)sel_].index;
    // A row of what comes next (or the group's heading) stays in sight where there is one.
    const int last = n - kVisibleRows;
    if (sel_ - 1 < top_) top_ = sel_ - 1;
    if (sel_ + 1 > top_ + kVisibleRows - 1) top_ = sel_ + 1 - (kVisibleRows - 1);
    top_ = clamp(top_, 0, last > 0 ? last : 0);
}

void SampleBrowser::moveBy(int dir) {
    const int n = (int)rows_.size();
    if (n == 0 || sel_ < 0) return;
    int r = sel_;
    for (int i = 0; i < n; ++i) {
        r = (r + dir + n) % n;
        if (rows_[(size_t)r].index >= 0) break;
    }
    place(r);
}

void SampleBrowser::jumpGroup(int dir) {
    const int n = (int)rows_.size();
    if (n == 0 || sel_ < 0) return;
    // The heading above the highlight, then the one before or after it.
    int h = sel_;
    while (h >= 0 && rows_[(size_t)h].index >= 0) --h;
    int target = -1;
    if (dir > 0) {
        for (int r = sel_ + 1; r < n && target < 0; ++r)
            if (rows_[(size_t)r].index < 0) target = r;
    } else {
        for (int r = h - 1; r >= 0 && target < 0; --r)
            if (rows_[(size_t)r].index < 0) target = r;
        if (target < 0) target = h;   // already in the first group: its top
    }
    if (target < 0) return;
    if (target + 1 < n && rows_[(size_t)target + 1].index >= 0) place(target + 1);
}

SampleBrowser::Did SampleBrowser::button(Studio& s, Btn b, bool down) {
    if (!open_) return Did::Stayed;
    const SampleLibrary& lib = sampleLibrary();
    if (keys_.isOpen()) {
        switch (keys_.button(b, down, s.time)) {
        case kit::Keyboard::Result::Done:
            // The app says why when it will not have the name; the keyboard stays up for another
            // try. A rename lands when its file has moved (in a moment, on the worker). The name
            // as it was offered changes nothing.
            if (keys_.text() == sampleShortName(lib.name(renaming_).c_str()) || s.host.renameSample(renaming_, keys_.text()))
                keys_.close();
            break;
        case kit::Keyboard::Result::Cancelled: keys_.close(); break;
        default: break;
        }
        return Did::Stayed;
    }
    const int index = selected();
    if (b == Btn::B && !down) {
        // Let go before the ring was full: nothing is deleted.
        if (hold_.release() == kDelete && index >= 0)
            s.say(std::string("hold to delete ") + sampleShortName(lib.name(index).c_str()));
        holding_ = -1;
        return Did::Stayed;
    }
    if (!down) return Did::Stayed;
    if (b != Btn::B) {
        hold_.cancel();   // one thing at a time
        holding_ = -1;
    }
    const bool select = s.isHeld(Btn::Select) && b != Btn::Select;
    const bool own = sel_ >= 0 && rows_[(size_t)sel_].own;
    switch (b) {
    case Btn::Up: moveBy(-1); break;
    case Btn::Down: moveBy(1); break;
    case Btn::L1: jumpGroup(-1); break;
    case Btn::R1: jumpGroup(1); break;
    case Btn::A:
        if (index < 0 || select) break;
        if (s.host.auditioning() == index) s.host.stopAudition();
        else s.host.auditionSample(index, false);
        break;
    case Btn::X:
        if (!select || index < 0) break;
        if (!own) {
            s.say("a shipped sample keeps its name");
            break;
        }
        renaming_ = index;
        keys_.open("rename sample", sampleShortName(lib.name(index).c_str()));
        break;
    case Btn::B:
        if (!select) return Did::Back;
        if (index < 0) break;
        if (!own) {
            s.say("shipped samples stay");
            break;
        }
        hold_.begin(kDelete, s.time);
        holding_ = index;
        if (index < (int)users_.size() && users_[(size_t)index])
            s.say("the open tape plays it: it will go silent there", 2.0);
        break;
    default: break;
    }
    return Did::Stayed;
}

void SampleBrowser::update(Studio& s) {
    if (!open_) return;
    keys_.update(s.time);
    if (hold_.update(s.time) == kDelete && holding_ >= 0 && holding_ == selected()) s.host.deleteSample(holding_);
    const SampleLibrary& lib = sampleLibrary();
    if (lib.revision() != seenLibrary_ || lib.count() != seenCount_) rebuild(s);
    else if (s.doc.soundRevision() != seenSound_) users(s);
}

void SampleBrowser::draw(Canvas& c, const Studio& s) const {
    if (!open_) return;
    const Theme& t = theme();
    const SampleLibrary& lib = sampleLibrary();
    const Rect scene = layout::kScene;
    c.fillRect(scene.x, scene.y, scene.w, scene.h, t.background.alpha(0.78f));

    const int n = (int)rows_.size();
    const float w = 840.f, rowH = 42.f, head = 56.f;
    const float h = head + rowH * float(kVisibleRows) + 14.f;
    const float x = scene.cx() - w * 0.5f, y = scene.cy() - h * 0.5f;
    c.fillRoundedRect(x, y, w, h, 14.f, t.panel);
    c.strokeRoundedRect(x + 0.75f, y + 0.75f, w - 1.5f, h - 1.5f, 14.f, t.body, stroke::kHair);
    kit::caps(c, x + 28.f, y + 36.f, "samples", 14.f, kit::dim());
    char buf[64];
    std::snprintf(buf, sizeof buf, "%d yours  %d shipped", own_, shipped_);
    kit::caps(c, x + 560.f, y + 36.f, buf, 12.f, kit::dim(), AlignRight | AlignBaseline);
    if (n == 0) kit::caps(c, x + 40.f, y + head + 40.f, "no samples", 14.f, kit::dim());

    const float listW = 580.f;
    for (int i = 0; i < kVisibleRows && top_ + i < n; ++i) {
        const Row& row = rows_[(size_t)(top_ + i)];
        const float ry = y + head + rowH * float(i);
        const float base = ry + rowH * 0.5f + 8.f, mid = ry + rowH * 0.5f;
        if (row.index < 0) {
            // A group's heading, on a hairline.
            c.line(x + 28.f, ry + rowH - 8.f, x + listW - 10.f, ry + rowH - 8.f, t.body, stroke::kHair, Cap::Butt);
            heading(c, x + 30.f, ry + rowH - 14.f, row.heading, kit::dim());
            continue;
        }
        const bool sel = top_ + i == sel_;
        if (sel) c.fillRoundedRect(x + 12.f, ry + 3.f, listW - 18.f, rowH - 6.f, 8.f, kit::raised());
        const SampleData* smp = lib.raw(row.index);
        const uint8_t who = row.index < (int)users_.size() ? users_[(size_t)row.index] : 0;
        // The open tape plays it: a dot, and which tracks.
        if (who) c.fillCircle(x + 32.f, mid, 4.5f, t.neutral);
        kit::fitText(c, x + 50.f, base, sampleShortName(lib.name(row.index).c_str()), who ? Font::Medium : Font::Regular,
                     22.f, 280.f, sel || who ? t.neutral : kit::dim());
        if (smp) {
            std::snprintf(buf, sizeof buf, "%.1f s", smp->seconds());
            c.text(x + 420.f, base, buf, Font::Light, 20.f, sel ? t.neutral : kit::dim(), AlignRight | AlignBaseline);
        }
        if (sel && hold_.holding() == kDelete && holding_ == row.index) {
            kit::holdRing(c, x + 470.f, mid, hold_.progress(s.time), "delete");
        } else if (who) {
            int at = 0;
            for (int tr = 0; tr < kTracks; ++tr) {
                if (!(who & (1u << tr)) || at >= 4) continue;
                buf[0] = 'T';
                buf[1] = char('1' + tr);
                buf[2] = 0;
                c.text(x + 446.f + 28.f * float(at++), base - 2.f, buf, Font::Medium, 12.f, kit::dim(), AlignLeft | AlignBaseline, 1.5f);
            }
        }
    }
    if (n > kVisibleRows) {
        // Where the window is on the list.
        const float tx = x + listW - 2.f, ty = y + head + 6.f, th = rowH * float(kVisibleRows) - 12.f;
        c.line(tx, ty, tx, ty + th, t.body, 3.f, Cap::Round);
        const float span = th * float(kVisibleRows) / float(n);
        const float at = ty + (th - span) * float(top_) / float(n - kVisibleRows);
        c.line(tx, at, tx, at + span, t.neutral, 3.f, Cap::Round);
    }

    // The highlighted sample: its outline, where it is being heard, and what it is.
    const int index = selected();
    const SampleData* smp = lib.raw(index);
    const float ox = x + listW + 20.f, ow = w - listW - 44.f, oy = y + head + 20.f, oh = 150.f, omid = oy + oh * 0.5f;
    c.line(ox, omid, ox + ow, omid, kit::faint(), stroke::kHair, Cap::Butt);
    if (smp) {
        c.beginPath();
        const float step = ow / float(kSampleOutlinePoints - 1);
        for (int k = 0; k < kSampleOutlinePoints; ++k) {
            const float px = ox + step * float(k), py = omid - smp->outline[k] * oh * 0.5f - 0.75f;
            if (k == 0) c.moveTo(px, py);
            else c.lineTo(px, py);
        }
        for (int k = kSampleOutlinePoints - 1; k >= 0; --k)
            c.lineTo(ox + step * float(k), omid + smp->outline[k] * oh * 0.5f + 0.75f);
        c.closePath();
        c.fill(t.neutral.alpha(0.8f));
        if (s.host.auditioning() == index) {
            const float px = ox + ow * s.host.auditionPosition();
            c.line(px, oy - 4.f, px, oy + oh + 4.f, t.neutral, 2.f, Cap::Butt);
        }
        std::snprintf(buf, sizeof buf, "%s  %d hz", smp->channels == 2 ? "stereo" : "mono", smp->sampleRate);
        kit::caps(c, ox, oy + oh + 30.f, buf, 12.f, kit::dim());
        const SampleInfo& in = lib.info(index);
        kit::caps(c, ox, oy + oh + 52.f, in.shipped ? "shipped" : (in.kit.empty() ? "yours" : "in your kit"), 12.f,
                  kit::faint());
    }

    keys_.draw(c, scene);
}

void SampleBrowser::hints(const Studio& s, std::vector<kit::Hint>& out) const {
    using namespace kit;
    if (keys_.isOpen()) {
        keys_.hints(out);
        return;
    }
    if (hold_.holding() == kDelete) {
        out.push_back(holdHint("B", "keep holding", "delete", true));
        return;
    }
    const bool own = sel_ >= 0 && rows_[(size_t)sel_].own;
    if (s.isHeld(Btn::Select)) {
        if (own) {
            out.push_back(capHint("X", "rename"));
            out.push_back(holdHint("B", "", "delete"));
        }
        return;
    }
    out.push_back(dpadHint(kArmUp | kArmDown, "sample"));
    const bool hearing = selected() >= 0 && s.host.auditioning() == selected();
    out.push_back(capHint("A", hearing ? "stop" : "hear", hearing));
    out.push_back(capHint2("L1", "R1", "group"));
    if (own) out.push_back(capHint("SEL", "more"));
    out.push_back(capHint("B", "back"));
}

}  // namespace nr
