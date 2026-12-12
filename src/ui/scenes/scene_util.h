// SPDX-License-Identifier: GPL-3.0-or-later
// Small helpers shared by the built-in scenes and tape machines. Canvas only: no SDL, GL, or
// NanoVG. Header-only so each scene stays one .cpp file.
#pragma once

#include <cmath>

#include "ui/scene.h"

namespace nr {
namespace scenes {

constexpr float kPi = 3.14159265358979f;
constexpr float kTau = 6.28318530717959f;

inline float sat(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }
inline float smoothstep01(float t) {
    t = sat(t);
    return t * t * (3.f - 2.f * t);
}
inline float fract(float v) { return v - std::floor(v); }

// Scenes are drawn in a fixed design box (1024 x 512 for module scenes) that is scaled
// uniformly into the area and centred, so every coordinate below is in box units.
inline void fitBox(Canvas& c, const Rect& a, float w, float h) {
    const float s = std::fmin(a.w / w, a.h / h);
    c.translate(a.x + (a.w - w * s) * 0.5f, a.y + (a.h - h * s) * 0.5f);
    c.scale(s, s);
}

// Colour rules. An element belongs to one colour (h) of one row (0 = main, 1 = R2). It wears
// that colour only while its row is showing; otherwise it is plain structure.
inline bool rowShowing(const SceneInput& in, int row) { return (row == 1) == in.altRow; }
inline bool isTouched(const SceneInput& in, int h, int row) { return rowShowing(in, row) && in.touched == h; }
inline Color tint(const SceneInput& in, int h, int row, Color otherwise) {
    if (!rowShowing(in, row)) return otherwise;
    return row == 1 ? hueDim(h) : hueColor(h);
}
inline float lineFor(const SceneInput& in, int h, int row) {
    return isTouched(in, h, row) ? stroke::kBold : stroke::kLine;
}

// A parameter value, 0..1.
inline float pv(const SceneInput& in, int index) { return sat(in.params[index]); }

// How much is sounding, 0..1.
inline float activity(const LiveState& l) { return sat(l.level * 1.6f); }

// A soft round glow.
inline void glow(Canvas& c, float x, float y, float r0, float r1, Color col) {
    c.beginPath();
    c.circle(x, y, r1);
    c.fillRadial(x, y, r0, r1, col, col.alpha(0.f));
}

// A soft elliptical glow (radial gradient squashed vertically).
inline void glowEllipse(Canvas& c, float x, float y, float rx, float ry, Color col) {
    c.save();
    c.translate(x, y);
    c.scale(1.f, ry / rx);
    c.beginPath();
    c.circle(0.f, 0.f, rx);
    c.fillRadial(0.f, 0.f, 0.f, rx, col, col.alpha(0.f));
    c.restore();
}

// ---- keeping a scene cheap ----
//
// The canvas sends a convex fill, an opaque stroke, or a see-through stroke made of separate
// straight segments to the GPU as one draw call each. A see-through curve costs three calls
// per sub-path, and a concave or many-part fill two per part. So the newer scenes draw their
// dim lines in opaque colours mixed towards the background, and put every mark that shares a
// style into one path.

// c, k of the way from the background: a dim colour that is still opaque.
inline Color shade(Color c, float k) {
    Color r = mix(theme().background, c, sat(k));
    r.a = 1.f;
    return r;
}

// Adds a dot to the current path. Stroked with round caps the dot's diameter is the stroke
// width, and any number of dots in one opaque stroke are a single draw call.
inline void addDot(Canvas& c, float x, float y) {
    c.moveTo(x - 0.3f, y);
    c.lineTo(x + 0.3f, y);
}

// The scope at u (0..1 across its 128 points, not wrapping), interpolated, held to -1..1.
inline float scopeLerp(const LiveState& l, float u) {
    const float f = sat(u) * 127.f;
    int i0 = int(f);
    if (i0 > 126) i0 = 126;
    const float t = f - float(i0);
    float a = l.scope[i0], b = l.scope[i0 + 1];
    a = a < -1.f ? -1.f : (a > 1.f ? 1.f : a);
    b = b < -1.f ? -1.f : (b > 1.f ? 1.f : b);
    return a + (b - a) * t;
}

// A fixed pseudo-random number in 0..1 for an integer seed: patterns of stones, barnacles, and
// stars that never change from frame to frame.
inline float hash01(int n) {
    uint32_t x = uint32_t(n) * 2654435761u + 0x9E3779B9u;
    x ^= x >> 15;
    x *= 2246822519u;
    x ^= x >> 13;
    x *= 3266489917u;
    x ^= x >> 16;
    return float(x & 0xFFFFFFu) / 16777215.f;
}

// A phase that only moves while something drives it: scenes keep one or two of these as their
// small static state, advanced by the frame's dt, so a quiet scene holds still.
struct Phase {
    double v = 0.0;
    float advance(float dt, float speed) {
        v += double(dt) * double(speed);
        if (v > 1.0e6) v = std::fmod(v, 1.0e6);
        return float(v);
    }
    float frac() const { return float(v - std::floor(v)); }
};

// ---- tape reels ----

// Pack radii and spoke angles of a pair of reels as a pure function of the tape position. Tape
// leaves the left reel and winds onto the right one. A reel's angle is the tape length that has
// passed over it divided by its pack radius, integrated in closed form (r^2 grows linearly with
// the wound length), so a still tape is still, a reversed tape turns backwards, and the fuller
// reel turns slower.
struct ReelPair {
    float packL = 0.f, packR = 0.f;    // pack radii in the caller's units
    float angleL = 0.f, angleR = 0.f;  // radians, clockwise on screen as the tape moves forward
};

// hub: bare hub radius; full: radius of a full pack; unitsPerSec: visible tape speed at rate 1.
inline ReelPair reelPair(double positionFrames, double lengthFrames, float hub, float full, double unitsPerSec) {
    ReelPair p;
    const double len = lengthFrames > 1.0 ? lengthFrames : 1.0;
    double pos = positionFrames < 0.0 ? 0.0 : (positionFrames > len ? len : positionFrames);
    const double total = len / double(kSampleRate) * unitsPerSec;   // whole tape, in length units
    const double wound = pos / double(kSampleRate) * unitsPerSec;   // on the right reel
    const double h2 = double(hub) * hub, f2 = double(full) * full;
    const double k = (f2 - h2) / total;                              // r^2 per unit of length
    const double rR = std::sqrt(h2 + k * wound);
    const double rL = std::sqrt(h2 + k * (total - wound));
    const double turnR = 2.0 * (rR - hub) / k;                       // integral of dL / r
    const double turnL = 2.0 * (full - rL) / k;
    p.packL = float(rL);
    p.packR = float(rR);
    p.angleL = float(std::fmod(turnL, 2.0 * 3.14159265358979));
    p.angleR = float(std::fmod(turnR, 2.0 * 3.14159265358979));
    return p;
}

// A peak level (0..1) on a meter scale running from -24 dB to +3 dB.
inline float meterPos(float level) {
    if (level <= 0.0001f) return 0.f;
    const float db = 20.f * std::log10(level);
    return sat((db + 24.f) / 27.f);
}

// A transport key with its symbol. kind: 0 rewind, 1 play, 2 stop, 3 fast forward, 4 record.
inline void transportKey(Canvas& c, float x, float y, float w, float h, int kind, bool down) {
    const Theme& t = theme();
    const float drop = down ? 2.f : 0.f;
    const float rad = h * 0.2f;
    if (down) c.fillRoundedRect(x, y + drop, w, h, rad, t.body);
    c.strokeRoundedRect(x, y + drop, w, h, rad, down ? t.neutral : t.body, stroke::kHair * 1.4f);
    const float cx = x + w * 0.5f, cy = y + h * 0.5f + drop, s = h * 0.21f;
    const Color g = down ? t.neutral : mix(t.neutral, t.background, 0.35f);
    c.beginPath();
    switch (kind) {
    case 0:
        c.moveTo(cx - 0.1f * s, cy - s); c.lineTo(cx - 1.5f * s, cy); c.lineTo(cx - 0.1f * s, cy + s); c.closePath();
        c.moveTo(cx + 1.4f * s, cy - s); c.lineTo(cx, cy); c.lineTo(cx + 1.4f * s, cy + s); c.closePath();
        break;
    case 1:
        c.moveTo(cx - 0.8f * s, cy - 1.15f * s); c.lineTo(cx + 1.15f * s, cy); c.lineTo(cx - 0.8f * s, cy + 1.15f * s);
        c.closePath();
        break;
    case 2:
        c.rect(cx - s, cy - s, 2.f * s, 2.f * s);
        break;
    case 3:
        c.moveTo(cx + 0.1f * s, cy - s); c.lineTo(cx + 1.5f * s, cy); c.lineTo(cx + 0.1f * s, cy + s); c.closePath();
        c.moveTo(cx - 1.4f * s, cy - s); c.lineTo(cx, cy); c.lineTo(cx - 1.4f * s, cy + s); c.closePath();
        break;
    default:
        c.circle(cx, cy, s);
        break;
    }
    c.fill(g);
}

}  // namespace scenes
}  // namespace nr
