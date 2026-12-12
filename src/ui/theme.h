// SPDX-License-Identifier: GPL-3.0-or-later
// Colours, sizes, and the screen layout every room shares. See DESIGN.md sections 4 and 8.
// A theme is data: swap the Theme and the whole app recolours.
#pragma once

#include "core/types.h"
#include "gfx/canvas.h"

namespace nr {

struct Rect {
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
    constexpr Rect() {}
    constexpr Rect(float x_, float y_, float w_, float h_) : x(x_), y(y_), w(w_), h(h_) {}
    constexpr float right() const { return x + w; }
    constexpr float bottom() const { return y + h; }
    constexpr float cx() const { return x + w * 0.5f; }
    constexpr float cy() const { return y + h * 0.5f; }
    constexpr Rect inset(float d) const { return Rect(x + d, y + d, w - 2.f * d, h - 2.f * d); }
};

struct Theme {
    Color background = rgb(0x0B0B0E);
    Color panel = rgb(0x14141A);       // slightly raised surfaces (strips, cells)
    Color body = rgb(0x34324A);        // dim structure: outlines of things that do not move
    Color neutral = rgb(0xB9B4D0);     // line work and text that is not a control
    Color hue[4] = {rgb(0x5B8CFF), rgb(0x2EE6A6), rgb(0xF2EFE6), rgb(0xFF7A3D)};   // blue, green, white, orange
    Color record = rgb(0xFF4B5C);      // the record light; used for nothing else
    Color warn = rgb(0xFF4B5C);        // the load figure when the sound engine cannot keep up
};

inline Theme& theme() {
    static Theme t;
    return t;
}

// A control colour. Anything drawn with it must be something that control changes.
inline Color hueColor(Hue h) { return theme().hue[int(h)]; }
inline Color hueColor(int h) { return theme().hue[h & 3]; }
// The same colour for the R2 row or an inactive state.
inline Color hueDim(int h) { return mix(theme().hue[h & 3], theme().background, 0.55f); }

namespace layout {
// The fixed bands of every room, top to bottom, on the 1024 x 768 canvas.
constexpr Rect kStatus(0.f, 0.f, 1024.f, 48.f);
constexpr Rect kScene(0.f, 48.f, 1024.f, 512.f);    // 2:1
constexpr Rect kParams(0.f, 560.f, 1024.f, 128.f);  // four cells of 256
constexpr Rect kHints(0.f, 688.f, 1024.f, 80.f);
constexpr float kMargin = 24.f;
constexpr Rect paramCell(int hue) { return Rect(256.f * float(hue), 560.f, 256.f, 128.f); }
}  // namespace layout

namespace type {
// Font sizes in canvas units.
constexpr float kTiny = 14.f;      // hint bar captions
constexpr float kLabel = 18.f;     // small capitals: parameter names, tags
constexpr float kBody = 24.f;      // lists and sheets
constexpr float kTitle = 34.f;     // module names
constexpr float kValue = 68.f;     // the large light numerals
constexpr float kLabelSpacing = 2.f;   // letter spacing for small capitals
}  // namespace type

namespace stroke {
constexpr float kHair = 1.5f;      // grids, guides
constexpr float kLine = 3.f;       // the standard monoline
constexpr float kBold = 5.f;       // the element under your thumb
}  // namespace stroke

}  // namespace nr
