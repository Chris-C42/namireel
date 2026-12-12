// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/kit/draw.h"

#include <cctype>
#include <cmath>

namespace nr {
namespace kit {

Color dim() { return mix(theme().neutral, theme().background, 0.45f); }
Color faint() { return mix(theme().neutral, theme().background, 0.74f); }
Color raised() { return mix(theme().panel, theme().body, 0.35f); }

std::string upper(const std::string& s) {
    std::string out = s;
    for (char& ch : out) ch = (char)std::toupper((unsigned char)ch);
    return out;
}

void caps(Canvas& c, float x, float y, const std::string& s, float size, Color col, int align) {
    c.text(x, y, upper(s).c_str(), Font::Medium, size, col, align, size >= 16.f ? type::kLabelSpacing : 1.5f);
}

float capsWidth(Canvas& c, const std::string& s, float size) {
    return c.textWidth(upper(s).c_str(), Font::Medium, size, size >= 16.f ? type::kLabelSpacing : 1.5f);
}

void fitText(Canvas& c, float x, float y, const std::string& s, Font font, float size, float maxWidth, Color col,
             int align, float spacing) {
    float sz = size;
    for (int i = 0; i < 8; ++i) {
        if (c.textWidth(s.c_str(), font, sz, spacing) <= maxWidth || sz <= size * 0.55f) break;
        sz *= 0.92f;
    }
    c.text(x, y, s.c_str(), font, sz, col, align, spacing);
}

float keyCap(Canvas& c, float x, float cy, const char* name, bool lit) {
    const Theme& t = theme();
    const float h = 24.f;
    const float w = c.textWidth(name, Font::SemiBold, 12.f, 1.f) + 16.f;
    const float ww = w < h ? h : w;
    if (lit) c.fillRoundedRect(x, cy - h * 0.5f, ww, h, 6.f, t.neutral);
    else c.strokeRoundedRect(x + 0.75f, cy - h * 0.5f + 0.75f, ww - 1.5f, h - 1.5f, 6.f, dim(), stroke::kHair);
    c.text(x + ww * 0.5f, cy + 0.5f, name, Font::SemiBold, 12.f, lit ? t.background : t.neutral,
           AlignCenter | AlignMiddle, 1.f);
    return ww;
}

float dpadGlyph(Canvas& c, float x, float cy, int arms, bool lit) {
    const Theme& t = theme();
    const float a = 7.5f;   // arm size
    const float cx = x + a * 1.5f;
    const float ox[4] = {0.f, a, 0.f, -a}, oy[4] = {-a, 0.f, a, 0.f};
    for (int i = 0; i < 4; ++i) {
        const float bx = cx + ox[i] - a * 0.5f, by = cy + oy[i] - a * 0.5f;
        if (arms & (1 << i)) c.fillRoundedRect(bx - 0.5f, by - 0.5f, a + 1.f, a + 1.f, 1.5f, lit ? t.neutral : mix(t.neutral, t.background, 0.15f));
        else c.strokeRoundedRect(bx + 0.5f, by + 0.5f, a - 1.f, a - 1.f, 1.5f, faint(), 1.f);
    }
    c.fillRoundedRect(cx - a * 0.5f + 1.f, cy - a * 0.5f + 1.f, a - 2.f, a - 2.f, 1.f, faint());
    return a * 3.f;
}

float faceGlyph(Canvas& c, float x, float cy, int which, bool lit, bool hues) {
    const Theme& t = theme();
    const float o = 7.f, r = 3.6f;
    const float cx = x + o + r;
    const float ox[4] = {0.f, o, 0.f, -o}, oy[4] = {-o, 0.f, o, 0.f};
    // Bit order up, right, down, left is X, A, B, Y: their colours are green, orange, white, blue.
    const int hueOf[4] = {1, 3, 2, 0};
    for (int i = 0; i < 4; ++i) {
        const bool on = (which & (1 << i)) != 0;
        const Color col = hues ? hueColor(hueOf[i]) : (lit ? t.neutral : mix(t.neutral, t.background, 0.15f));
        if (on) c.fillCircle(cx + ox[i], cy + oy[i], r + 0.6f, col);
        else c.strokeCircle(cx + ox[i], cy + oy[i], r - 0.4f, faint(), 1.f);
    }
    return (o + r) * 2.f;
}

float stickGlyph(Canvas& c, float x, float cy, float dx, float dy, bool lit) {
    const Theme& t = theme();
    const float r = 10.f;
    c.strokeCircle(x + r, cy, r - 0.75f, lit ? t.neutral : dim(), stroke::kHair);
    c.fillCircle(x + r + dx * 4.f, cy - dy * 4.f, 3.5f, lit ? t.neutral : mix(t.neutral, t.background, 0.15f));
    return r * 2.f;
}

float meterPos(float peak) {
    if (!(peak > 0.f)) return 0.f;
    const float db = 20.f * std::log10(peak);
    return clamp((db + 48.f) / 51.f, 0.f, 1.f);
}

void vMeter(Canvas& c, float x, float y, float w, float h, float peakL, float peakR) {
    const Theme& t = theme();
    const float bw = (w - 2.f) * 0.5f;
    const float pk[2] = {peakL, peakR};
    for (int ch = 0; ch < 2; ++ch) {
        const float bx = x + float(ch) * (bw + 2.f);
        c.fillRect(bx, y, bw, h, mix(t.panel, t.body, 0.5f));
        const float m = meterPos(pk[ch]);
        if (m > 0.f) {
            const float mh = h * m;
            c.fillRect(bx, y + h - mh, bw, mh, pk[ch] >= 0.999f ? t.neutral : mix(t.neutral, t.background, 0.35f));
        }
    }
}

void transportMark(Canvas& c, float cx, float cy, int state) {
    const Theme& t = theme();
    if (state == 2) {
        c.fillCircle(cx, cy, 7.f, t.record);
    } else if (state == 1) {
        c.beginPath();
        c.moveTo(cx - 5.f, cy - 7.f);
        c.lineTo(cx + 7.f, cy);
        c.lineTo(cx - 5.f, cy + 7.f);
        c.closePath();
        c.fill(t.neutral);
    } else {
        c.fillRoundedRect(cx - 6.f, cy - 6.f, 12.f, 12.f, 2.f, dim());
    }
}

}  // namespace kit
}  // namespace nr
