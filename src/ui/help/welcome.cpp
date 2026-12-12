// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/help/welcome.h"

#include <cstdio>

#include "model/fs.h"
#include "ui/help/gull.h"
#include "ui/help/links.h"
#include "ui/kit/draw.h"
#include "ui/theme.h"

namespace nr {

namespace {

// The length of the UTF-8 sequence starting at s[i] when it is a valid one, else 0. No overlong
// forms, no surrogates, nothing past U+10FFFF.
size_t validSequence(const std::string& s, size_t i) {
    const unsigned char c = (unsigned char)s[i];
    if (c < 0x80) return 1;
    size_t n = 0;
    unsigned cp = 0, min = 0;
    if ((c & 0xE0) == 0xC0) {
        n = 2, cp = c & 0x1F, min = 0x80;
    } else if ((c & 0xF0) == 0xE0) {
        n = 3, cp = c & 0x0F, min = 0x800;
    } else if ((c & 0xF8) == 0xF0) {
        n = 4, cp = c & 0x07, min = 0x10000;
    } else {
        return 0;
    }
    if (i + n > s.size()) return 0;
    for (size_t k = 1; k < n; ++k) {
        const unsigned char d = (unsigned char)s[i + k];
        if ((d & 0xC0) != 0x80) return 0;
        cp = (cp << 6) | (d & 0x3F);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
    // Invisible formatting and the byte-order mark itself are dropped by the caller too.
    return n;
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && s[a] == ' ') ++a;
    while (b > a && s[b - 1] == ' ') --b;
    return s.substr(a, b - a);
}

// Clipped to n characters, with "..." when something was cut.
std::string clip(const std::string& s, size_t n) {
    if (utf8Length(s) <= n) return s;
    return trim(utf8Prefix(s, n > 3 ? n - 3 : n)) + "...";
}

// Lines no wider than `width`: by words, and a word too long for a line by characters.
std::vector<std::string> wrapText(Canvas& c, const std::string& text, Font f, float size, float width) {
    std::vector<std::string> lines;
    std::string line;
    size_t i = 0;
    while (i < text.size()) {
        size_t j = text.find(' ', i);
        if (j == std::string::npos) j = text.size();
        std::string word = text.substr(i, j - i);
        i = j + 1;
        if (word.empty()) continue;
        std::string tryLine = line.empty() ? word : line + " " + word;
        if (c.textWidth(tryLine.c_str(), f, size) <= width) {
            line = tryLine;
            continue;
        }
        if (!line.empty()) {
            lines.push_back(line);
            line.clear();
        }
        // The word alone: broken where it must be.
        while (!word.empty() && c.textWidth(word.c_str(), f, size) > width) {
            size_t n = utf8Length(word);
            size_t take = n;
            while (take > 1 && c.textWidth(utf8Prefix(word, take).c_str(), f, size) > width) --take;
            const std::string head = utf8Prefix(word, take);
            lines.push_back(head);
            word = word.substr(head.size());
            if (lines.size() > 64) return lines;   // never mind the rest of something absurd
        }
        line = word;
    }
    if (!line.empty()) lines.push_back(line);
    return lines;
}

}  // namespace

size_t utf8Length(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s)
        if ((c & 0xC0) != 0x80) ++n;
    return n;
}

std::string utf8Prefix(const std::string& s, size_t n) {
    size_t i = 0, count = 0;
    while (i < s.size()) {
        if (((unsigned char)s[i] & 0xC0) != 0x80) {
            if (count == n) break;
            ++count;
        }
        ++i;
    }
    return s.substr(0, i);
}

std::string cleanUtf8(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        const size_t n = validSequence(s, i);
        if (n == 0) {
            ++i;   // a stray byte: left out
            continue;
        }
        const unsigned char c = (unsigned char)s[i];
        if (n == 1) {
            if (c == '\t') out += ' ';
            else if (c >= 0x20 && c != 0x7F) out += char(c);
        } else if (!(n == 3 && c == 0xEF && (unsigned char)s[i + 1] == 0xBB && (unsigned char)s[i + 2] == 0xBF) &&
                   !(n == 2 && c == 0xC2 && (unsigned char)s[i + 1] < 0xA0)) {
            // Not a byte-order mark, and not one of the C1 control characters.
            out.append(s, i, n);
        }
        i += n;
    }
    return out;
}

WelcomeText parseWelcome(const std::string& bytes) {
    WelcomeText t;
    std::string text = bytes.size() > kWelcomeFileBytes ? bytes.substr(0, kWelcomeFileBytes) : bytes;
    // Lines, whatever ends them.
    std::vector<std::string> lines;
    std::string line;
    for (size_t i = 0; i < text.size(); ++i) {
        const char ch = text[i];
        if (ch == '\r' || ch == '\n') {
            lines.push_back(line);
            line.clear();
            if (ch == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
        } else {
            line += ch;
        }
    }
    lines.push_back(line);
    for (std::string& l : lines) l = trim(cleanUtf8(l));
    size_t at = 0;
    while (at < lines.size() && lines[at].empty()) ++at;
    if (at == lines.size()) return t;
    t.fromFile = true;
    t.name = clip(lines[at], kWelcomeNameChars);
    // The note: the lines after the name, blank runs kept as one blank line between paragraphs,
    // none at either end.
    size_t chars = 0;
    for (size_t i = at + 1; i < lines.size(); ++i) {
        const std::string& l = lines[i];
        if (l.empty()) {
            if (!t.note.empty() && !t.note.back().empty()) t.note.push_back("");
            continue;
        }
        if (t.note.size() >= kWelcomeNoteLines || chars >= kWelcomeNoteChars) {
            if (!t.note.empty() && t.note.back().empty()) t.note.pop_back();
            if (!t.note.empty()) t.note.back() = clip(t.note.back() + " ...", utf8Length(t.note.back()) + 4);
            break;
        }
        const size_t room = kWelcomeNoteChars - chars;
        const std::string kept = clip(l, room);
        chars += utf8Length(kept);
        t.note.push_back(kept);
    }
    while (!t.note.empty() && t.note.back().empty()) t.note.pop_back();
    return t;
}

WelcomeText readWelcomeFile(const std::string& dataDir) {
    if (dataDir.empty()) return WelcomeText();
    const std::string path = fs::join(dataDir, "welcome.txt");
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return WelcomeText();
    std::string bytes(kWelcomeFileBytes, '\0');
    const size_t got = std::fread(&bytes[0], 1, bytes.size(), f);
    std::fclose(f);
    bytes.resize(got);
    return parseWelcome(bytes);
}

std::vector<std::string> WelcomeCard::noteLines(Canvas& c, const WelcomeText& t, float width, float size, int maxLines) {
    std::vector<std::string> out;
    for (const std::string& para : t.note) {
        if (para.empty()) {
            if (!out.empty()) out.push_back("");
            continue;
        }
        for (const std::string& l : wrapText(c, para, Font::Regular, size, width)) out.push_back(l);
    }
    if (int(out.size()) > maxLines) {
        out.resize(size_t(maxLines));
        while (!out.empty() && out.back().empty()) out.pop_back();
        if (!out.empty()) {
            // The last line shown says there was more.
            std::string& last = out.back();
            while (!last.empty() && c.textWidth((last + "...").c_str(), Font::Regular, size) > width)
                last = utf8Prefix(last, utf8Length(last) - 1);
            last += "...";
        }
    }
    return out;
}

void WelcomeCard::open(const WelcomeText& text) {
    open_ = true;
    text_ = text;
    laidOut_ = false;
    if (!code_.ok()) encodeQr(links::guide(links::kQuickStartPage), &code_);
}

WelcomeCard::Did WelcomeCard::button(Btn b, bool down) {
    if (!open_ || !down) return Did::Nothing;
    if (b == Btn::A) {
        close();
        return Did::Close;
    }
    return Did::Nothing;
}

namespace {

constexpr float kWelcomeX = 372.f, kWelcomeRight = 990.f;
const char* const kAbout = "NamiReel is a pocket tape studio: eight tracks of tape, small drawn instruments, and chords "
                           "under your thumbs. Tap Menu at any time: the controls of every room are at the top of the list.";

}  // namespace

void WelcomeCard::layOut(Canvas& c) const {
    laidOut_ = true;
    const float w = kWelcomeRight - kWelcomeX;
    // "Ahoy, Sandy." (a name clipped short already ends in "...", or may end in its own stop).
    hello_ = text_.name.empty() ? std::string("Ahoy there.") : "Ahoy, " + text_.name;
    const char last = hello_.empty() ? '.' : hello_.back();
    if (last != '.' && last != '!' && last != '?') hello_ += '.';
    note_ = text_.note.empty() ? std::vector<std::string>() : noteLines(c, text_, w, 23.f, 6);
    about_ = wrapText(c, kAbout, Font::Regular, 21.f, w);
    address_ = links::readable(links::guide(links::kQuickStartPage));
}

void WelcomeCard::draw(Canvas& c) const {
    if (!open_) return;
    if (!laidOut_) layOut(c);
    const Theme& t = theme();
    const float top = 0.f, bottom = layout::kHints.y;
    c.fillRect(0.f, top, kCanvasW, bottom - top, t.background);
    c.save();
    c.clip(0.f, top, kCanvasW, bottom - top);

    // The left: the gull, as on the guide's pages, and under it the quick start for the phone.
    drawGull(c, "stand", 52.f, 40.f, 250.f, 0.75f);
    c.line(64.f, 260.f, 292.f, 260.f, t.body, stroke::kHair, Cap::Round);
    const float colCx = 172.f;
    if (code_.ok()) {
        const float side = qrSide(code_, 5.f);
        const float qx = colCx - side * 0.5f, qy = 378.f;
        kit::caps(c, colCx, 322.f, "your first song", 13.f, t.neutral, AlignCenter | AlignBaseline);
        c.text(colCx, 348.f, "twelve steps, on your phone", Font::Regular, 17.f, kit::dim(), AlignCenter | AlignBaseline);
        drawQr(c, code_, qx, qy, 5.f);
        kit::fitText(c, colCx, qy + side + 26.f, address_, Font::Regular, 14.f, 300.f, kit::dim(), AlignCenter | AlignBaseline);
    }

    // The right: the greeting, the giver's note, and what NamiReel is.
    const float x = kWelcomeX, right = kWelcomeRight, w = right - x;
    kit::caps(c, x, 84.f, "welcome to namireel", 14.f, kit::dim());
    kit::fitText(c, x, 150.f, hello_, Font::Light, 56.f, w, t.neutral);
    float y = 206.f;
    if (!note_.empty()) {
        const float size = 23.f, step = 31.f;
        for (const std::string& l : note_) {
            if (!l.empty()) c.text(x, y, l.c_str(), Font::Regular, size, t.neutral);
            y += l.empty() ? step * 0.5f : step;
        }
        y -= 6.f;
    } else {
        y -= 20.f;
    }
    c.line(x, y, right, y, t.body, stroke::kHair, Cap::Butt);
    y += 42.f;
    for (const std::string& l : about_) {
        c.text(x, y, l.c_str(), Font::Regular, 21.f, kit::dim());
        y += 30.f;
    }

    // A: begin.
    const float by = 626.f;
    const float kw = kit::keyCap(c, x, by, "A", true);
    c.text(x + kw + 12.f, by + 8.f, "begin", Font::Medium, 24.f, t.neutral);
    c.restore();
}

void WelcomeCard::hints(std::vector<kit::Hint>& out) const {
    if (!open_) return;
    out.push_back(kit::capHint("A", "begin"));
}

}  // namespace nr
