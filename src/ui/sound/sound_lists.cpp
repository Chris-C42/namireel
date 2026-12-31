// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/sound/sound_lists.h"

#include <cstdio>

#include "engines/inst/sample_library.h"
#include "ui/kit/draw.h"
#include "ui/theme.h"

namespace nr {
namespace soundui {

namespace {

// The lists share the system sheet's look: a raised panel with a hairline edge, small
// capitals for the heading, body-size rows, the chosen row on a lighter band.
constexpr float kRadius = 14.f;
constexpr float kRowText = type::kBody;   // 24: readable at arm's length on the 4-inch screen

void panel(Canvas& c, float x, float y, float w, float h) {
    const Theme& t = theme();
    c.fillRoundedRect(x, y, w, h, kRadius, t.panel);
    c.strokeRoundedRect(x + 0.75f, y + 0.75f, w - 1.5f, h - 1.5f, kRadius, t.body, stroke::kHair);
}

// The scene stays visible round the list, a little dimmed so the list reads first.
void backdrop(Canvas& c) {
    const Rect a = layout::kScene;
    c.fillRect(a.x, a.y, a.w, a.h, theme().background.alpha(0.5f));
}

const char* kindName(const ModuleInfo* m) {
    if (!m) return "";
    switch (m->kind) {
    case ModuleKind::Synth: return "synth";
    case ModuleKind::Drum: return "drums";
    case ModuleKind::Effect: return "effect";
    default: return "";
    }
}

}  // namespace

const char* sampleDisplayName(const char* name) { return sampleShortName(name); }

void drawPickList(Canvas& c, const PickList& v) {
    const Theme& t = theme();
    const Rect a = layout::kScene;
    const float x = a.x + layout::kMargin, w = 470.f;
    const float head = 50.f, blurbH = 48.f, patchH = 64.f;
    const float y = a.y + 44.f;   // under the room caption
    // Rows as tall as they always were, or as many as there are fit above the parameter band.
    const float room = (a.bottom() - 8.f - y - head - blurbH - patchH) / float(v.count > 0 ? v.count : 1);
    const float rowH = room < 46.f ? room : 46.f;
    const float h = head + rowH * float(v.count) + blurbH + patchH;

    c.save();
    c.setAlpha(v.alpha);
    backdrop(c);
    panel(c, x, y, w, h);
    kit::caps(c, x + 24.f, y + 32.f, v.title, 14.f, kit::dim());
    kit::dpadGlyph(c, x + w - 48.f, y + 27.f, kit::kArmUp | kit::kArmDown, false);

    // The list runs upwards, first choice at the bottom: Select + D-pad up steps to the next
    // module, so the highlight moves the way the thumb pushes.
    for (int i = 0; i < v.count; ++i) {
        const float ry = y + head + rowH * float(v.count - 1 - i);
        const bool cur = i == v.current;
        if (cur) {
            // The module in the slot: a lighter band and a neutral bar (the D-pad moves it, not
            // a colour, so no control colour).
            c.fillRoundedRect(x + 10.f, ry + 3.f, w - 20.f, rowH - 6.f, 9.f, kit::raised());
            c.fillRoundedRect(x + 16.f, ry + 0.28f * rowH, 4.f, 0.44f * rowH, 2.f, t.neutral);
        }
        const ModuleInfo* m = v.choices[i];
        const float base = ry + rowH * 0.5f + 8.5f;
        c.text(x + 30.f, base, m ? m->name : "empty", Font::Regular, kRowText, cur ? t.neutral : kit::dim());
        if (m) kit::caps(c, x + w - 30.f, base - 3.f, kindName(m), 12.f, cur ? kit::dim() : kit::faint(),
                         AlignRight | AlignBaseline);
    }
    if (v.divider > 0 && v.divider < v.count) {
        const float dy = y + head + rowH * float(v.count - v.divider);
        c.line(x + 24.f, dy, x + w - 24.f, dy, t.body, stroke::kHair, Cap::Butt);
    }

    // What the module in the slot is, in its own deadpan line.
    const float by = y + head + rowH * float(v.count);
    const char* blurb = "";
    if (v.current >= 0 && v.current < v.count)
        blurb = v.choices[v.current] ? v.choices[v.current]->blurb : v.empty;
    if (blurb && blurb[0])
        kit::fitText(c, x + 30.f, by + 30.f, blurb, Font::Light, 18.f, w - 60.f, kit::dim());

    // The patch, which Select + left / right steps through.
    const float py = by + blurbH;
    c.line(x + 24.f, py, x + w - 24.f, py, t.body, stroke::kHair, Cap::Butt);
    const float cy = py + patchH * 0.5f;
    kit::dpadGlyph(c, x + 24.f, cy, kit::kArmLeft | kit::kArmRight, false);
    kit::caps(c, x + 64.f, cy + 4.5f, "patch", 12.f, kit::dim());
    const bool has = v.patch && v.patch[0];
    kit::fitText(c, x + 136.f, cy + 8.5f, has ? v.patch : "none", Font::Regular, kRowText, w - 160.f,
                 has ? t.neutral : kit::faint());
    c.restore();
}

void drawSampleList(Canvas& c, const SampleList& v) {
    const Theme& t = theme();
    const Rect a = layout::kScene;
    const SampleLibrary& lib = sampleLibrary();
    const int loaded = v.rows ? v.rowCount : 0;
    // Every sample, then the "record" row; the highlighted row kept near the middle.
    const int total = loaded + 1;
    int at = v.record ? loaded : -1;
    for (int r = 0; r < loaded && at < 0; ++r)
        if (v.rows[r] == v.current) at = r;
    const int visible = total < 8 ? total : 8;
    int first = (at >= 0 ? at : 0) - visible / 2;
    if (first > total - visible) first = total - visible;
    if (first < 0) first = 0;

    const float x = a.x + layout::kMargin, w = 650.f;
    const float head = 50.f, rowH = 44.f, listW = 300.f;
    const float h = head + rowH * float(visible) + 16.f < 300.f ? 300.f : head + rowH * float(visible) + 16.f;
    const float y = a.y + 44.f;
    const Color hue = hueColor(v.hue);   // what the cell moves is drawn in its colour

    c.save();
    c.setAlpha(v.alpha);
    backdrop(c);
    panel(c, x, y, w, h);
    kit::caps(c, x + 24.f, y + 32.f, v.title, 14.f, kit::dim());
    char count[32];
    if (at >= 0 && at < loaded) std::snprintf(count, sizeof count, "%d of %d", (at + 1) & 0xFFFF, loaded & 0xFFFF);
    else std::snprintf(count, sizeof count, "%d", loaded & 0xFFFF);
    kit::caps(c, x + listW - 12.f, y + 32.f, count, 12.f, kit::faint(), AlignRight | AlignBaseline);

    for (int r = 0; r < visible; ++r) {
        const int i = first + r;
        const float ry = y + head + rowH * float(r);
        const bool cur = i == at;
        if (cur) {
            c.fillRoundedRect(x + 10.f, ry + 3.f, listW - 10.f, rowH - 6.f, 9.f, kit::raised());
            c.fillRoundedRect(x + 16.f, ry + 12.f, 4.f, rowH - 24.f, 2.f, hue);
        }
        const float base = ry + rowH * 0.5f + 8.f;
        if (i >= loaded) {
            // The last row records a new one from the microphone.
            c.fillCircle(x + 52.f, base - 7.f, 6.f, cur ? t.record : t.record.alpha(0.5f));
            c.text(x + 76.f, base, "record", Font::Regular, kRowText, cur ? t.neutral : kit::dim());
            continue;
        }
        const int index = v.rows[i];
        char num[16];
        std::snprintf(num, sizeof num, "%d", (i + 1) & 0xFFFF);
        c.text(x + 62.f, base, num, Font::Light, 20.f, cur ? t.neutral : kit::faint(), AlignRight | AlignBaseline);
        // The sound's own sample wears a dot while another is being chosen.
        if (index == v.own && v.choosing) c.fillCircle(x + 26.f, base - 7.f, 3.5f, t.neutral);
        if (lib.raw(index)) {
            kit::fitText(c, x + 76.f, base, sampleDisplayName(lib.name(index).c_str()), Font::Regular, kRowText,
                         listW - 92.f, cur ? t.neutral : kit::dim());
        }
    }

    // The highlighted sample's outline: its peaks across its whole length, mirrored.
    const float ox = x + listW + 24.f, ow = w - listW - 48.f;
    const float oy = y + head + 12.f, oh = h - head - 96.f > 220.f ? 220.f : h - head - 96.f, mid = oy + oh * 0.5f;
    const SampleData* sel = !v.record && at >= 0 && at < loaded ? lib.raw(v.rows[at]) : nullptr;
    if (v.record) {
        c.line(ox, mid, ox + ow, mid, kit::faint(), stroke::kHair, Cap::Butt);
        kit::caps(c, ox, y + 34.f, "a new sample", 14.f, kit::dim());
        kit::caps(c, ox, oy + oh + 34.f, "a: from the microphone", 12.f, kit::faint());
    } else if (sel) {
        kit::fitText(c, ox, y + 34.f, sampleDisplayName(lib.name(v.rows[at]).c_str()), Font::Regular, kRowText, ow, t.neutral);
        c.beginPath();
        const float step = ow / float(kSampleOutlinePoints - 1);
        for (int i = 0; i < kSampleOutlinePoints; ++i) {
            const float px = ox + step * float(i), py = mid - sel->outline[i] * oh * 0.5f - 0.75f;
            if (i == 0) c.moveTo(px, py);
            else c.lineTo(px, py);
        }
        for (int i = kSampleOutlinePoints - 1; i >= 0; --i)
            c.lineTo(ox + step * float(i), mid + sel->outline[i] * oh * 0.5f + 0.75f);
        c.closePath();
        c.fill(hue.alpha(0.85f));
        // Where it is being heard.
        if (v.hearing >= 0.f) {
            const float px = ox + ow * v.hearing;
            c.line(px, oy - 4.f, px, oy + oh + 4.f, t.neutral, 2.f, Cap::Butt);
        }
        // Short enough to need no heap on its way to the screen; the rate only when unusual.
        char info[40];
        const double secs = double(sel->frameCount()) / double(sel->sampleRate > 0 ? sel->sampleRate : 48000);
        if (sel->sampleRate == kSampleRate)
            std::snprintf(info, sizeof info, "%.2f s  %s", secs, sel->channels == 2 ? "stereo" : "mono");
        else
            std::snprintf(info, sizeof info, "%.2f s  %s  %d hz", secs, sel->channels == 2 ? "stereo" : "mono",
                          sel->sampleRate);
        kit::caps(c, ox, oy + oh + 34.f, info, 12.f, kit::dim());
    } else {
        // Nothing to play: a flat line where the outline would be.
        c.line(ox, mid, ox + ow, mid, kit::faint(), stroke::kHair, Cap::Butt);
        if (v.missing && v.missing[0]) {
            kit::fitText(c, ox, y + 34.f, sampleDisplayName(v.missing), Font::Regular, kRowText, ow, kit::dim());
            kit::caps(c, ox, oy + oh + 34.f, "missing: silent until the file is back", 12.f, kit::faint());
        } else {
            kit::caps(c, ox, y + 34.f, "empty", 14.f, kit::dim());
            kit::caps(c, ox, oy + oh + 34.f, "silent until a sample fills it", 12.f, kit::faint());
        }
    }
    c.restore();
}

void drawKitList(Canvas& c, const KitList& v) {
    const Theme& t = theme();
    const Rect a = layout::kScene;
    const SampleLibrary& lib = sampleLibrary();
    const std::vector<KitFolder>& kits = lib.kits();
    const int total = (int)kits.size();
    const int visible = total < 8 ? (total > 0 ? total : 1) : 8;
    int first = (v.current >= 0 ? v.current : 0) - visible / 2;
    if (first > total - visible) first = total - visible;
    if (first < 0) first = 0;

    const float x = a.x + layout::kMargin, w = 650.f;
    const float head = 50.f, rowH = 44.f, listW = 300.f;
    const float h = head + rowH * float(visible) + 16.f < 300.f ? 300.f : head + rowH * float(visible) + 16.f;
    const float y = a.y + 44.f;
    const Color hue = hueColor(0);   // the kit cell is blue

    c.save();
    c.setAlpha(v.alpha);
    backdrop(c);
    panel(c, x, y, w, h);
    kit::caps(c, x + 24.f, y + 32.f, "kits", 14.f, kit::dim());
    if (total == 0) {
        kit::caps(c, x + 30.f, y + head + 30.f, "no kit folders", 14.f, kit::dim());
        kit::caps(c, x + 30.f, y + head + 56.f, "a folder of wavs in samples is a kit", 12.f, kit::faint());
        c.restore();
        return;
    }
    for (int r = 0; r < visible; ++r) {
        const int i = first + r;
        const float ry = y + head + rowH * float(r);
        const bool cur = i == v.current;
        if (cur) {
            c.fillRoundedRect(x + 10.f, ry + 3.f, listW - 10.f, rowH - 6.f, 9.f, kit::raised());
            c.fillRoundedRect(x + 16.f, ry + 12.f, 4.f, rowH - 24.f, 2.f, hue);
        }
        const float base = ry + rowH * 0.5f + 8.f;
        const KitFolder& k = kits[(size_t)i];
        kit::fitText(c, x + 30.f, base, k.name.c_str(), Font::Regular, kRowText, listW - 80.f, cur ? t.neutral : kit::dim());
        if (!k.shipped) kit::caps(c, x + listW - 12.f, base - 3.f, "yours", 11.f, kit::faint(), AlignRight | AlignBaseline);
    }
    // The samples the selected kit puts on the pads, two columns of eight.
    if (v.current >= 0 && v.current < total) {
        const KitFolder& k = kits[(size_t)v.current];
        const float ox = x + listW + 24.f, colW = (w - listW - 48.f) * 0.5f;
        for (int p = 0; p < k.count && p < 16; ++p) {
            if (!lib.raw(k.members[p])) continue;
            const float px = ox + colW * float(p / 8), py = y + head + 4.f + 26.f * float(p % 8);
            char num[4];
            std::snprintf(num, sizeof num, "%d", p + 1);
            c.text(px + 18.f, py + 14.f, num, Font::Light, 14.f, kit::faint(), AlignRight | AlignBaseline);
            kit::fitText(c, px + 26.f, py + 14.f, sampleShortName(lib.name(k.members[p]).c_str()), Font::Regular, 16.f,
                         colW - 32.f, kit::dim());
        }
    }
    c.restore();
}

}  // namespace soundui
}  // namespace nr
