// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/sound/mod_view.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "ui/kit/draw.h"

namespace nr {
namespace soundui {

namespace {

// How far a depth takes a value over a source's range: the lower and upper offsets.
void reach(float depth, const ModNow& m, float* lo, float* hi) {
    const float x = depth * m.lo, y = depth * m.hi;
    *lo = x < y ? x : y;
    *hi = x < y ? y : x;
}

float clamp01(float v) { return v >= 0.f ? (v <= 1.f ? v : 1.f) : 0.f; }

// Small capitals as kit::caps draws them, from a fixed buffer: the MOD pages and the banner
// draw every frame and must not touch the heap.
struct Caps {
    char buf[64];
    explicit Caps(const char* s) {
        int i = 0;
        for (; s && s[i] && i < 63; ++i) buf[i] = (s[i] >= 'a' && s[i] <= 'z') ? char(s[i] - 'a' + 'A') : s[i];
        buf[i] = 0;
    }
    static float spacing(float size) { return size >= 16.f ? type::kLabelSpacing : 1.5f; }
    void draw(Canvas& c, float x, float y, float size, Color col, int align = AlignLeft | AlignBaseline) const {
        c.text(x, y, buf, Font::Medium, size, col, align, spacing(size));
    }
    float width(Canvas& c, float size) const { return c.textWidth(buf, Font::Medium, size, spacing(size)); }
    // Shrinks (down to 55 %) to fit maxWidth, as kit::fitText does.
    void fit(Canvas& c, float x, float y, float size, float maxWidth, Color col) const {
        float sz = size;
        for (int i = 0; i < 8 && width(c, sz) > maxWidth && sz > size * 0.55f; ++i) sz *= 0.92f;
        draw(c, x, y, sz, col);
    }
};

}  // namespace

ModNow modNow(const Studio& s, int track, int source) {
    ModNow n;
    if (track < 0 || track >= kTracks) return n;
    const Sound& snd = s.doc.project().sounds[(size_t)track];
    const ModuleState& m = source == kModB ? snd.modB : snd.mod;
    if (m.id.empty() || !m.on) return n;
    const ModuleInfo* info = s.registry.find(m.id.c_str());
    if (!info || info->kind != ModuleKind::Mod) return n;
    n.info = info;
    n.value = clamp(source == kModB ? s.live.modValueB[track] : s.live.modValue[track], -1.f, 1.f);
    if (modUnipolar(*info, m.params.data())) {
        n.lo = 0.f;
        n.value = clamp(n.value, 0.f, 1.f);
    }
    return n;
}

bool modulatable(const ParamInfo* p) { return p && p->curve != ParamCurve::Stepped; }

void modulatedParams(const ModuleState& ms, const ModuleInfo* info, const ModNow& a, const ModNow& b, float* out) {
    for (int i = 0; i < kParamsPerModule; ++i) {
        const float base = ms.params[(size_t)i];
        const float da = a.active() ? ms.depth[(size_t)i] : 0.f;
        const float db = b.active() ? ms.depthB[(size_t)i] : 0.f;
        if (!info || (da == 0.f && db == 0.f) || !modulatable(paramAt(*info, i))) {
            out[i] = base;
            continue;
        }
        // As the renderer sends it: one source alone exactly as one source always was.
        out[i] = db == 0.f ? modulatedValue(base, da, a.value)
                           : (da == 0.f ? modulatedValue(base, db, b.value) : modulatedValue2(base, da, a.value, db, b.value));
    }
}

void modulatedParams(const ModuleState& ms, const ModuleInfo* info, const ModNow& mod, float* out) {
    modulatedParams(ms, info, mod, ModNow(), out);
}

Sweep sweepOf(const ModuleState& ms, const ParamInfo* p, int index, const ModNow& a, const ModNow& b) {
    Sweep w;
    if (!modulatable(p) || index < 0 || index >= kParamsPerModule) return w;
    const float da = a.active() ? ms.depth[(size_t)index] : 0.f;
    const float db = b.active() ? ms.depthB[(size_t)index] : 0.f;
    if (da == 0.f && db == 0.f) return w;
    const float base = ms.params[(size_t)index];
    float aLo = 0.f, aHi = 0.f, bLo = 0.f, bHi = 0.f;
    if (da != 0.f) {
        reach(da, a, &aLo, &aHi);
        w.a = true;
        w.aLo = clamp01(base + aLo);
        w.aHi = clamp01(base + aHi);
    }
    if (db != 0.f) {
        reach(db, b, &bLo, &bHi);
        w.b = true;
        w.bLo = clamp01(base + bLo);
        w.bHi = clamp01(base + bHi);
    }
    w.on = true;
    w.lo = clamp01(base + aLo + bLo);
    w.hi = clamp01(base + aHi + bHi);
    w.now = db == 0.f ? modulatedValue(base, da, a.value)
                      : (da == 0.f ? modulatedValue(base, db, b.value) : modulatedValue2(base, da, a.value, db, b.value));
    return w;
}

bool sweepOf(const ModuleState& ms, const ParamInfo* p, int index, const ModNow& mod, float* lo, float* hi,
             float* now) {
    const Sweep w = sweepOf(ms, p, index, mod, ModNow());
    if (!w.on) return false;
    *lo = w.lo;
    *hi = w.hi;
    *now = w.now;
    return true;
}

void depthText(float depth, char* buf, int bufSize) {
    const long pct = std::lround(clamp(depth, -1.f, 1.f) * 100.f);
    if (pct == 0) std::snprintf(buf, (size_t)bufSize, "0 %%");
    else std::snprintf(buf, (size_t)bufSize, "%+ld %%", pct);
}

// ---- the MOD pages ----

void drawModList(Canvas& c, const ModList& v) {
    const Theme& t = theme();
    const Rect a = kModListArea;
    // A panel of its own beside the picture, so the list never sits on the drawing.
    c.fillRect(a.x, a.y, a.w, a.h, t.panel);
    c.line(a.x, a.y, a.x, a.bottom(), t.body, stroke::kHair, Cap::Butt);
    const float lx = a.x + 24.f, rx = a.right() - layout::kMargin;
    const float bottom = a.bottom() - (v.banner ? 64.f : 0.f) - 14.f;
    float y = a.y + 44.f;
    Caps(v.source == kModB ? "source b moves" : "source a moves").draw(c, lx, y, 14.f, kit::dim());
    y += 16.f;
    c.line(lx, y, rx, y, t.body, stroke::kHair, Cap::Butt);
    if (v.count == 0) {
        Caps("nothing yet").draw(c, lx, y + 40.f, 16.f, t.neutral);
        if (v.sourceEmpty) {
            Caps("hold select here").draw(c, lx, y + 72.f, 12.f, kit::dim());
            Caps("to pick a source").draw(c, lx, y + 92.f, 12.f, kit::dim());
            return;
        }
        Caps("on an instrument or").draw(c, lx, y + 72.f, 12.f, kit::dim());
        Caps(v.source == kModB ? "effect page or on mod a," : "effect page,").draw(c, lx, y + 92.f, 12.f, kit::dim());
        Caps(v.source == kModB ? "tap r3 and push a stick" : "tap l3 and push a stick").draw(c, lx, y + 112.f, 12.f, kit::dim());
        return;
    }
    // Each line: the slot and module small above, the parameter and its depth below.
    const float lineH = 44.f;
    const int fits = int((bottom - y) / lineH);
    const int shown = v.count <= fits ? v.count : (fits > 1 ? fits - 1 : 0);
    char buf[48];
    y += 8.f;
    for (int i = 0; i < shown; ++i, y += lineH) {
        const ModTargetLine& line = v.targets[i];
        std::snprintf(buf, sizeof buf, "%s  %s", line.slot, line.module);
        Caps(buf).draw(c, lx, y + 14.f, 11.f, kit::dim());
        Caps(line.param).fit(c, lx, y + 36.f, 17.f, rx - lx - 74.f, t.neutral);
        depthText(line.depth, buf, sizeof buf);
        c.text(rx, y + 36.f, buf, Font::Regular, 20.f, t.neutral, AlignRight | AlignBaseline);
    }
    if (shown < v.count) {
        std::snprintf(buf, sizeof buf, "and %d more", v.count - shown);
        Caps(buf).draw(c, lx, y + 26.f, 13.f, t.neutral);
    }
}

void drawDepthBanner(Canvas& c, const DepthBanner& v) {
    const Theme& t = theme();
    const Rect a = layout::kScene;
    const float h = 64.f, y = a.bottom() - h;
    c.fillRect(a.x, y, a.w, h, t.panel.alpha(0.96f));
    c.line(a.x, y + 1.f, a.right(), y + 1.f, t.neutral, stroke::kLine, Cap::Butt);
    const float mid = y + h * 0.5f + 1.f, base = mid + 7.f;
    float x = a.x + layout::kMargin;

    // A solid tag that says whose depths these are: it is the first thing the eye meets.
    const char* tag = v.source == kModB ? "DEPTH B" : "DEPTH A";
    const float tagW = c.textWidth(tag, Font::SemiBold, 20.f, 2.f) + 28.f;
    c.fillRoundedRect(x, mid - 18.f, tagW, 36.f, 8.f, t.neutral);
    c.text(x + tagW * 0.5f, mid + 1.f, tag, Font::SemiBold, 20.f, t.background, AlignCenter | AlignMiddle, 2.f);
    x += tagW + 20.f;

    if (!v.name) {
        const Caps empty(v.source == kModB ? "mod b is empty" : "mod a is empty");
        empty.draw(c, x, base, 14.f, kit::dim());
        x += empty.width(c, 14.f) + 20.f;
    } else {
        const Caps name(v.name);
        name.draw(c, x, base, 16.f, t.neutral);
        x += name.width(c, 16.f) + 16.f;
        // The source now, on its range.
        const float w = 110.f, my = mid;
        c.line(x, my, x + w, my, t.body, 2.f, Cap::Round);
        const float span = v.hi - v.lo;
        const float pos = span > 0.f ? clamp((v.value - v.lo) / span, 0.f, 1.f) : 0.f;
        if (v.lo < 0.f) c.line(x + w * 0.5f, my - 6.f, x + w * 0.5f, my + 6.f, t.body, 1.5f, Cap::Butt);
        c.fillCircle(x + w * pos, my, 6.f, t.neutral);
        x += w + 20.f;
    }
    if (v.onSourceA) Caps("moving a").draw(c, x, base, 13.f, kit::dim());

    // How to leave, and how to switch, at the right.
    const Caps leave(v.latched ? (v.source == kModB ? "tap r3: done" : "tap l3: done") : "let go: done");
    float rx = a.right() - layout::kMargin;
    leave.draw(c, rx, base, 14.f, t.neutral, AlignRight | AlignBaseline);
    if (v.latched && !v.onSourceA) {
        rx -= leave.width(c, 14.f) + 22.f;
        Caps(v.source == kModB ? "l3: depth a" : "r3: depth b").draw(c, rx, base, 13.f, kit::dim(), AlignRight | AlignBaseline);
    }
}

}  // namespace soundui
}  // namespace nr
