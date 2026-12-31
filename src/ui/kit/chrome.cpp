// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/kit/chrome.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "ui/kit/draw.h"

namespace nr {
namespace kit {

// ---- status strip ----

bool tipShows(const StatusInfo& s) {
    return !s.tip.empty() && s.tipAlpha > 0.f && (s.flash.empty() || s.flashAlpha <= 0.f) && s.busy.empty() && !s.overload;
}

void drawStatus(Canvas& c, const StatusInfo& s) {
    const Theme& t = theme();
    const bool tip = tipShows(s);
    const Rect r = layout::kStatus;
    c.fillRect(r.x, r.y, r.w, r.h, t.panel);
    c.line(r.x, r.bottom(), r.right(), r.bottom(), t.body, stroke::kHair, Cap::Butt);
    const float base = 31.f, mid = 24.f;

    // Left: the transport mark and the tape's name. In overdub a small plus stands at the
    // mark's upper right, in the record colour while recording, so the mode is never a surprise.
    transportMark(c, 34.f, mid, s.transport);
    if (s.overdub) {
        const float px = 47.f, py = mid - 8.f, arm = 4.f;
        c.beginPath();
        c.moveTo(px - arm, py);
        c.lineTo(px + arm, py);
        c.moveTo(px, py - arm);
        c.lineTo(px, py + arm);
        c.stroke(s.transport == 2 ? t.record : t.neutral, 2.5f, Cap::Butt);
    }
    fitText(c, 54.f, base, upper(s.tape), Font::SemiBold, 18.f, 190.f, t.neutral, AlignLeft | AlignBaseline,
            type::kLabelSpacing);

    // The counter: minutes:seconds.tenths, then bar.beat. A tip takes its place for a moment.
    char buf[64];
    if (!tip) {
        const double secs = s.seconds > 0.0 ? s.seconds : 0.0;
        const int tenths = int(secs * 10.0);
        std::snprintf(buf, sizeof buf, "%02d:%02d.%d", tenths / 600, (tenths / 10) % 60, tenths % 10);
        c.text(268.f, base + 1.f, buf, Font::Regular, 22.f, t.neutral, AlignLeft | AlignBaseline, 1.f);
        std::snprintf(buf, sizeof buf, "%d.%d", s.bar, s.beat);
        c.text(372.f, base + 1.f, buf, Font::Light, 22.f, t.neutral, AlignLeft | AlignBaseline, 1.f);
        const float bw = c.textWidth(buf, Font::Light, 22.f, 1.f);
        caps(c, 372.f + bw + 6.f, base, "bar", 11.f, dim());
    }

    // Right, from the edge inwards: focused track, machine, tempo, load.
    float x = r.right() - layout::kMargin;
    std::snprintf(buf, sizeof buf, "T%d", s.focus + 1);
    c.text(x, base, buf, Font::SemiBold, 20.f, t.neutral, AlignRight | AlignBaseline, 1.f);
    x -= c.textWidth(buf, Font::SemiBold, 20.f, 1.f) + 26.f;
    caps(c, x, base, s.machine, 14.f, dim(), AlignRight | AlignBaseline);
    x -= capsWidth(c, s.machine, 14.f) + 26.f;
    caps(c, x, base, "bpm", 11.f, dim(), AlignRight | AlignBaseline);
    x -= capsWidth(c, "bpm", 11.f) + 5.f;
    const double bpmR = std::floor(s.bpm * 10.0 + 0.5) / 10.0;
    if (std::fabs(bpmR - std::floor(bpmR)) < 0.05) std::snprintf(buf, sizeof buf, "%.0f", bpmR);
    else std::snprintf(buf, sizeof buf, "%.1f", bpmR);
    c.text(x, base + 1.f, buf, Font::Regular, 20.f, t.neutral, AlignRight | AlignBaseline, 1.f);
    x -= c.textWidth(buf, Font::Regular, 20.f, 1.f) + 26.f;
    if (s.overload) {
        // The engine could not keep up: the figure flashes in the warning colour, with a block
        // behind it on the bright half of each flash, for as long as the caller says.
        std::snprintf(buf, sizeof buf, "LOAD %d%%", int(s.load * 100.f + 0.5f));
        const float w = c.textWidth(buf, Font::SemiBold, 13.f, 1.5f);
        const bool lit = s.overloadPulse >= 0.5f;
        if (lit) c.fillRoundedRect(x - w - 7.f, mid - 11.f, w + 14.f, 22.f, 4.f, t.warn);
        c.text(x, base, buf, Font::SemiBold, 13.f, lit ? t.background : t.warn, AlignRight | AlignBaseline, 1.5f);
        x -= w + 22.f;
    } else if (s.load > 0.5f) {
        std::snprintf(buf, sizeof buf, "LOAD %d%%", int(s.load * 100.f + 0.5f));
        c.text(x, base, buf, Font::Medium, 13.f, s.load > 0.85f ? t.neutral : dim(), AlignRight | AlignBaseline, 1.5f);
        x -= c.textWidth(buf, Font::Medium, 13.f, 1.5f) + 22.f;
    }

    // Background work: a small pulsing mark and its name, where the message would start.
    float left = 470.f;
    if (!s.busy.empty() && x - left > 120.f) {
        const float pulse = clamp(s.busyPulse, 0.f, 1.f);
        c.fillCircle(left + 5.f, mid, 4.f, mix(dim(), t.neutral, pulse));
        caps(c, left + 16.f, base, s.busy, 12.f, t.neutral);
        left += 16.f + capsWidth(c, s.busy, 12.f) + 18.f;
    }

    if (tip) {
        // After the gull's head (the Desk draws it), one line in the guide's voice.
        const float tx = kTipX + 50.f;
        c.save();
        c.setAlpha(clamp(s.tipAlpha, 0.f, 1.f));
        fitText(c, tx, base, s.tip, Font::Regular, 19.f, x - tx - 14.f, t.neutral, AlignLeft | AlignBaseline);
        c.restore();
    }

    // A short message between the two groups, fading out.
    if (!s.flash.empty() && s.flashAlpha > 0.f) {
        if (x - left > 60.f) {
            c.save();
            c.setAlpha(clamp(s.flashAlpha, 0.f, 1.f));
            fitText(c, left, base, upper(s.flash), Font::Medium, 14.f, x - left, t.neutral, AlignLeft | AlignBaseline,
                    type::kLabelSpacing);
            c.restore();
        }
    }
}

// ---- parameter band ----

namespace {

// "440 hz" -> "440" and "hz". A value that does not start like a number stays whole.
void splitValue(const std::string& v, std::string& num, std::string& unit) {
    num = v;
    unit.clear();
    if (v.empty()) return;
    const char f = v[0];
    const bool numeric = (f >= '0' && f <= '9') || f == '-' || f == '+' || f == '.';
    if (!numeric) return;
    const size_t sp = v.find(' ');
    if (sp == std::string::npos) return;
    num = v.substr(0, sp);
    unit = v.substr(sp + 1);
}

}  // namespace

void drawParamBand(Canvas& c, const CellView cells[4], int rowMark) {
    const Theme& t = theme();
    const Rect band = layout::kParams;
    c.fillRect(band.x, band.y, band.w, band.h, t.panel);
    if (rowMark == 2) c.line(band.x, band.y + 1.f, band.right(), band.y + 1.f, t.neutral, stroke::kLine, Cap::Butt);
    else c.line(band.x, band.y, band.right(), band.y, t.body, stroke::kHair, Cap::Butt);
    if (rowMark > 0) {
        // Which row is showing: "1" and "2", the showing one filled.
        const float w = 22.f, h = 18.f, y = band.y + 12.f;
        for (int r = 0; r < 2; ++r) {
            const float x = band.right() - layout::kMargin - (r == 0 ? 2.f * w + 4.f : w);
            const bool on = rowMark == r + 1;
            if (on) c.fillRoundedRect(x, y, w, h, 5.f, t.neutral);
            else c.strokeRoundedRect(x + 0.75f, y + 0.75f, w - 1.5f, h - 1.5f, 5.f, dim(), stroke::kHair);
            c.text(x + w * 0.5f, y + h * 0.5f + 0.5f, r == 0 ? "1" : "2", Font::SemiBold, 12.f,
                   on ? t.background : dim(), AlignCenter | AlignMiddle);
        }
    }
    for (int h = 0; h < 4; ++h) {
        const Rect cell = layout::paramCell(h);
        if (h > 0) c.line(cell.x, cell.y + 18.f, cell.x, cell.bottom() - 18.f, t.body, stroke::kHair, Cap::Butt);
        const CellView& v = cells[h];
        if (!v.used) continue;

        const float glow = clamp(v.glow, 0.f, 1.f);
        Color col;
        if (v.neutral) col = mix(dim(), t.neutral, glow);
        else if (v.alt) col = mix(mix(hueColor(h), t.background, 0.42f), mix(hueColor(h), t.background, 0.12f), glow);
        else col = mix(mix(hueColor(h), t.background, 0.14f), hueColor(h), glow);

        const float x0 = cell.x + layout::kMargin, x1 = cell.right() - layout::kMargin;
        if (v.recording) c.fillCircle(x0 + 5.f, cell.y + 28.f, 5.f, t.record);
        caps(c, x0 + (v.recording ? 16.f : 0.f), cell.y + 33.f, v.name, 15.f, col);
        if (v.marked) {
            // The cell being edited: an outline round its whole box, in its own colour and at
            // full strength whatever the cell's glow, so it reads at a glance on a small screen.
            const Color mark = v.neutral ? t.neutral : (v.alt ? mix(hueColor(h), t.background, 0.12f) : hueColor(h));
            c.strokeRoundedRect(cell.x + 7.f, cell.y + 7.f, cell.w - 14.f, cell.h - 14.f, 12.f, mark, 2.f);
        }

        std::string num, unit;
        splitValue(v.value, num, unit);
        const float base = cell.y + 96.f;
        const float maxW = x1 - x0;
        float size = type::kValue;
        float w = c.textWidth(num.c_str(), Font::Light, size, 0.f);
        const float unitW = unit.empty() ? 0.f : capsWidth(c, unit, 14.f) + 8.f;
        while (w + unitW > maxW && size > 30.f) {
            size *= 0.9f;
            w = c.textWidth(num.c_str(), Font::Light, size, 0.f);
        }
        c.text(x0 - 2.f, base, num.c_str(), Font::Light, size, col, AlignLeft | AlignBaseline);
        if (!unit.empty()) caps(c, x0 + w + 6.f, base, unit, 14.f, mix(col, t.background, 0.3f));

        // The underline: where the value sits in its range.
        const float uy = cell.y + 112.f;
        const float n = clamp(v.norm, 0.f, 1.f);
        if (v.sweep && (v.sweepA || v.sweepB)) {
            // Two sources: what both reach together, soft, with each one's own sweep as a strip,
            // A along the top and B, paler, along the bottom.
            const float a = x0 + (x1 - x0) * clamp(v.sweepLo, 0.f, 1.f);
            const float b = x0 + (x1 - x0) * clamp(v.sweepHi, 0.f, 1.f);
            const float w = b - a > 8.f ? b - a : 8.f;
            c.fillRoundedRect(b - a > 8.f ? a : 0.5f * (a + b) - 4.f, uy - 7.f, w, 14.f, 4.f, col.alpha(0.16f));
            const float strip[2][2] = {{v.aLo, v.aHi}, {v.bLo, v.bHi}};
            const bool on[2] = {v.sweepA, v.sweepB};
            for (int k = 0; k < 2; ++k) {
                if (!on[k]) continue;
                const float sa = x0 + (x1 - x0) * clamp(strip[k][0], 0.f, 1.f);
                const float sb = x0 + (x1 - x0) * clamp(strip[k][1], 0.f, 1.f);
                const float sw = sb - sa > 6.f ? sb - sa : 6.f;
                const float sx = sb - sa > 6.f ? sa : 0.5f * (sa + sb) - 3.f;
                const bool focus = v.sweepFocus == k + 1;
                const Color sc = k == 0 ? col : mix(col, t.neutral, 0.45f);
                c.fillRoundedRect(sx, k == 0 ? uy - 7.f : uy + 2.5f, sw, 4.5f, 2.f,
                                  sc.alpha(focus ? 1.f : (v.sweepFocus ? 0.3f : 0.62f)));
            }
        } else if (v.sweep) {
            // Modulated: a soft band behind the underline over the range the source sweeps.
            const float a = x0 + (x1 - x0) * clamp(v.sweepLo, 0.f, 1.f);
            const float b = x0 + (x1 - x0) * clamp(v.sweepHi, 0.f, 1.f);
            const float w = b - a > 8.f ? b - a : 8.f;
            c.fillRoundedRect(b - a > 8.f ? a : 0.5f * (a + b) - 4.f, uy - 5.f, w, 10.f, 5.f, col.alpha(0.3f));
        }
        c.line(x0, uy, x1, uy, t.body, 2.f, Cap::Butt);
        if (v.bipolar) {
            const float mid = (x0 + x1) * 0.5f, px = x0 + (x1 - x0) * n;
            c.line(mid, uy - 4.f, mid, uy + 4.f, t.body, 1.5f, Cap::Butt);
            if (std::fabs(px - mid) > 0.5f) c.line(mid, uy, px, uy, col, stroke::kLine, Cap::Butt);
            c.fillCircle(px, uy, 3.5f, col);
        } else {
            const float px = x0 + (x1 - x0) * n;
            if (px > x0 + 0.5f) c.line(x0, uy, px, uy, col, stroke::kLine, Cap::Butt);
        }

        // ... and a ring where the source has taken it now.
        if (v.sweep) c.strokeCircle(x0 + (x1 - x0) * clamp(v.sweepNow, 0.f, 1.f), uy, 5.f, col, 2.f);
    }
}

// ---- hint bar ----

Hint capHint(const char* key, const char* caption, bool lit) {
    Hint h;
    h.keys[0].kind = HintKey::Cap;
    h.keys[0].name = key;
    h.keyCount = 1;
    h.caption = caption;
    h.lit = lit;
    return h;
}

Hint holdHint(const char* key, const char* tap, const char* held, bool lit) {
    Hint h = capHint(key, tap, lit);
    h.held = held;
    return h;
}

Hint capHint2(const char* key1, const char* key2, const char* caption, bool lit) {
    Hint h = capHint(key1, caption, lit);
    h.keys[1].kind = HintKey::Cap;
    h.keys[1].name = key2;
    h.keyCount = 2;
    return h;
}

Hint dpadHint(int arms, const char* caption, bool lit) {
    Hint h;
    h.keys[0].kind = HintKey::Dpad;
    h.keys[0].bits = arms;
    h.keyCount = 1;
    h.caption = caption;
    h.lit = lit;
    return h;
}

Hint faceHint(int buttons, const char* caption, bool lit) {
    Hint h;
    h.keys[0].kind = HintKey::Face;
    h.keys[0].bits = buttons;
    h.keyCount = 1;
    h.caption = caption;
    h.lit = lit;
    return h;
}

Hint stickHint(float dx, float dy, const char* caption, bool lit) {
    Hint h;
    h.keys[0].kind = HintKey::Stick;
    h.keys[0].dx = dx;
    h.keys[0].dy = dy;
    h.keyCount = 1;
    h.caption = caption;
    h.lit = lit;
    return h;
}

namespace {

const float kCaptionSize = 13.f;
const float kCaptionSpacing = 1.5f;

float keyWidth(Canvas& c, const HintKey& k) {
    switch (k.kind) {
    case HintKey::Dpad: return 22.5f;
    case HintKey::Face: return 21.2f;
    case HintKey::Stick: return 20.f;
    default: {
        const float w = c.textWidth(k.name.c_str(), Font::SemiBold, 12.f, 1.f) + 16.f;
        return w < 24.f ? 24.f : w;
    }
    }
}

float drawKey(Canvas& c, float x, float cy, const HintKey& k, bool lit) {
    switch (k.kind) {
    case HintKey::Dpad: return dpadGlyph(c, x, cy, k.bits, lit);
    case HintKey::Face: return faceGlyph(c, x, cy, k.bits, lit);
    case HintKey::Stick: return stickGlyph(c, x, cy, k.dx, k.dy, lit);
    default: return keyCap(c, x, cy, k.name.c_str(), lit);
    }
}

const float kHoldMark = 22.f;   // the room the small ring of a hold takes between the two captions

float hintWidth(Canvas& c, const Hint& h) {
    float w = 0.f;
    for (int i = 0; i < h.keyCount; ++i) w += keyWidth(c, h.keys[i]) + (i > 0 ? 4.f : 0.f);
    w += 8.f + c.textWidth(upper(h.caption).c_str(), Font::Medium, kCaptionSize, kCaptionSpacing);
    if (!h.held.empty()) w += kHoldMark + c.textWidth(upper(h.held).c_str(), Font::Medium, kCaptionSize, kCaptionSpacing);
    return w;
}

// One cluster of the play surface: four key caps in a diamond with the note on each.
void diamond(Canvas& c, float cx, float cy, const PlayKeys& k, int first, bool face) {
    const Theme& t = theme();
    // Play order within a cluster is down, left, up, right.
    const float ox[4] = {0.f, -42.f, 0.f, 42.f}, oy[4] = {16.f, 0.f, -16.f, 0.f};
    const float w = 40.f, h = 21.f;
    for (int i = 0; i < 4; ++i) {
        const int key = first + i;
        const float x = cx + ox[i] - w * 0.5f, y = cy + oy[i] - h * 0.5f;
        const bool lit = k.held[key];
        if (!lit && k.mark[key]) c.fillRoundedRect(x, y, w, h, face ? h * 0.5f : 5.f, mix(t.body, t.neutral, 0.25f));
        if (lit) c.fillRoundedRect(x, y, w, h, face ? h * 0.5f : 5.f, t.neutral);
        else if (k.mark[key] == 2) c.strokeRoundedRect(x + 1.f, y + 1.f, w - 2.f, h - 2.f, face ? h * 0.5f - 1.f : 5.f, t.neutral, 2.f);
        else c.strokeRoundedRect(x + 0.75f, y + 0.75f, w - 1.5f, h - 1.5f, face ? h * 0.5f - 0.75f : 5.f, dim(),
                                 stroke::kHair);
        // A long name (a chord's, "Bm7b5") is set smaller rather than spilling out of its cap.
        float size = 12.f;
        if (k.names[key].size() >= 5) {
            const float tw = c.textWidth(k.names[key].c_str(), Font::Medium, size, 0.5f);
            if (tw > w - 6.f) size = std::fmax(9.f, size * (w - 6.f) / tw);
        }
        c.text(x + w * 0.5f, y + h * 0.5f + 0.5f, k.names[key].c_str(), Font::Medium, size,
               lit ? t.background : t.neutral, AlignCenter | AlignMiddle, 0.5f);
    }
}

}  // namespace

void drawHints(Canvas& c, const std::vector<Hint>& hints, bool play, const PlayKeys* keys) {
    const Theme& t = theme();
    const Rect r = layout::kHints;
    c.line(r.x, r.y, r.right(), r.y, t.body, stroke::kHair, Cap::Butt);
    const float cy = r.cy();

    // The mode tag at the right.
    const float tagW = 78.f, tagH = 30.f;
    const float tagX = r.right() - layout::kMargin - tagW;
    c.fillRoundedRect(tagX, cy - tagH * 0.5f, tagW, tagH, 8.f, t.neutral);
    c.text(tagX + tagW * 0.5f, cy + 0.5f, play ? "PLAY" : "EDIT", Font::SemiBold, 16.f, t.background,
           AlignCenter | AlignMiddle, 2.f);
    const float limit = tagX - 20.f;

    float x = layout::kMargin;
    if (keys) {
        diamond(c, x + 62.f, cy, *keys, 0, false);
        diamond(c, x + 62.f + 140.f, cy, *keys, 4, true);
        x += 62.f + 140.f + 62.f + 22.f;
        caps(c, x, cy - 6.f, keys->shiftName, 11.f, dim());
        c.text(x, cy + 17.f, keys->shiftText.c_str(), Font::Light, 24.f, t.neutral, AlignLeft | AlignBaseline);
        x += 44.f;
        if (keys->sustain) {
            caps(c, x, cy + 5.f, "sus", 12.f, t.neutral);
            x += 36.f;
        }
        x += 12.f;
    }

    for (const Hint& h : hints) {
        const float w = hintWidth(c, h);
        if (x + w > limit) break;
        float kx = x;
        for (int i = 0; i < h.keyCount; ++i) {
            if (i > 0) kx += 4.f;
            kx += drawKey(c, kx, cy, h.keys[i], h.lit);
        }
        caps(c, kx + 8.f, cy + 4.5f, h.caption, kCaptionSize, h.lit ? t.neutral : dim());
        if (!h.held.empty()) {
            // What a hold does: a small ring, three quarters full, then its name.
            const float hx = kx + 8.f + capsWidth(c, h.caption, kCaptionSize) + kHoldMark * 0.5f;
            c.strokeCircle(hx, cy, 5.5f, t.body, 2.5f);
            c.beginPath();
            c.arc(hx, cy, 5.5f, -1.5707963f, 3.1415927f, true);
            c.stroke(h.lit ? t.neutral : dim(), 2.5f, Cap::Butt);
            caps(c, hx + kHoldMark * 0.5f, cy + 4.5f, h.held, kCaptionSize, h.lit ? t.neutral : dim());
        }
        x += w + 24.f;
    }
}

}  // namespace kit
}  // namespace nr
