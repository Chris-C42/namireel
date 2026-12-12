// SPDX-License-Identifier: GPL-3.0-or-later
// The only drawing interface the UI uses. Coordinates are in logical units on a
// kCanvasW x kCanvasH canvas (y down); the backend scales that to the real window.
// The NanoVG backend lives in the platform layer, so UI code never includes GL headers.
#pragma once

#include <cstdint>

namespace nr {

constexpr float kCanvasW = 1024.f;
constexpr float kCanvasH = 768.f;

struct Color {
    float r = 0.f, g = 0.f, b = 0.f, a = 1.f;
    constexpr Color() {}
    constexpr Color(float r_, float g_, float b_, float a_ = 1.f) : r(r_), g(g_), b(b_), a(a_) {}
    constexpr Color alpha(float na) const { return Color(r, g, b, a * na); }
};

// 0xRRGGBB
constexpr Color rgb(uint32_t hex, float a = 1.f) {
    return Color(float((hex >> 16) & 0xFF) / 255.f, float((hex >> 8) & 0xFF) / 255.f,
                 float(hex & 0xFF) / 255.f, a);
}
inline Color mix(Color a, Color b, float t) {
    return Color(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t);
}

enum class Font : uint8_t { Light = 0, Regular = 1, Medium = 2, SemiBold = 3 };
enum class Cap : uint8_t { Butt = 0, Round = 1, Square = 2 };
enum class Join : uint8_t { Miter = 0, Round = 1, Bevel = 2 };

// Text alignment: one horizontal flag OR'd with one vertical flag.
enum Align : uint8_t {
    AlignLeft = 1, AlignCenter = 2, AlignRight = 4,
    AlignTop = 8, AlignMiddle = 16, AlignBaseline = 32, AlignBottom = 64
};

class Canvas {
public:
    virtual ~Canvas() {}

    // --- state ---
    virtual void save() = 0;
    virtual void restore() = 0;
    virtual void translate(float x, float y) = 0;
    virtual void rotate(float radians) = 0;
    virtual void scale(float sx, float sy) = 0;
    virtual void clip(float x, float y, float w, float h) = 0;   // intersects with the current clip
    virtual void resetClip() = 0;
    virtual void setAlpha(float a) = 0;                           // multiplies everything drawn after

    // --- paths ---
    virtual void beginPath() = 0;
    virtual void moveTo(float x, float y) = 0;
    virtual void lineTo(float x, float y) = 0;
    virtual void quadTo(float cx, float cy, float x, float y) = 0;
    virtual void cubicTo(float c1x, float c1y, float c2x, float c2y, float x, float y) = 0;
    virtual void arc(float cx, float cy, float r, float a0, float a1, bool clockwise) = 0;   // radians
    virtual void rect(float x, float y, float w, float h) = 0;
    virtual void roundedRect(float x, float y, float w, float h, float radius) = 0;
    virtual void circle(float cx, float cy, float r) = 0;
    virtual void ellipse(float cx, float cy, float rx, float ry) = 0;
    virtual void closePath() = 0;
    // Marks the sub-path just added as a hole in the one before it.
    virtual void hole() = 0;

    virtual void fill(Color c) = 0;
    virtual void fillLinear(float x0, float y0, float x1, float y1, Color c0, Color c1) = 0;
    virtual void fillRadial(float cx, float cy, float innerR, float outerR, Color inner, Color outer) = 0;
    virtual void stroke(Color c, float width, Cap cap = Cap::Round, Join join = Join::Round) = 0;

    // --- text ---
    virtual void text(float x, float y, const char* utf8, Font font, float size, Color c,
                      int align = AlignLeft | AlignBaseline, float letterSpacing = 0.f) = 0;
    virtual float textWidth(const char* utf8, Font font, float size, float letterSpacing = 0.f) = 0;

    // --- shortcuts built on the above ---
    void line(float x0, float y0, float x1, float y1, Color c, float width, Cap cap = Cap::Round) {
        beginPath(); moveTo(x0, y0); lineTo(x1, y1); stroke(c, width, cap);
    }
    // xy holds count points as x0 y0 x1 y1 ...
    void polyline(const float* xy, int count, Color c, float width, bool closed = false) {
        if (count < 2) return;
        beginPath(); moveTo(xy[0], xy[1]);
        for (int i = 1; i < count; ++i) lineTo(xy[i * 2], xy[i * 2 + 1]);
        if (closed) closePath();
        stroke(c, width);
    }
    void fillRect(float x, float y, float w, float h, Color c) { beginPath(); rect(x, y, w, h); fill(c); }
    void strokeRect(float x, float y, float w, float h, Color c, float width) {
        beginPath(); rect(x, y, w, h); stroke(c, width, Cap::Butt, Join::Miter);
    }
    void fillRoundedRect(float x, float y, float w, float h, float radius, Color c) {
        beginPath(); roundedRect(x, y, w, h, radius); fill(c);
    }
    void strokeRoundedRect(float x, float y, float w, float h, float radius, Color c, float width) {
        beginPath(); roundedRect(x, y, w, h, radius); stroke(c, width);
    }
    void fillCircle(float cx, float cy, float r, Color c) { beginPath(); circle(cx, cy, r); fill(c); }
    void strokeCircle(float cx, float cy, float r, Color c, float width) {
        beginPath(); circle(cx, cy, r); stroke(c, width);
    }
    void strokeArc(float cx, float cy, float r, float a0, float a1, Color c, float width) {
        beginPath(); arc(cx, cy, r, a0, a1, true); stroke(c, width);
    }
};

}  // namespace nr
