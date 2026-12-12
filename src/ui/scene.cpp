// SPDX-License-Identifier: GPL-3.0-or-later
// The scene registry and the plain fallbacks used when a module or machine has no drawing yet.
#include "ui/scene.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace nr {

namespace {

struct SceneEntry {
    std::string key;
    SceneFn fn;
};
struct MachineEntry {
    std::string id;
    TapeMachineFn fn;
};

std::vector<SceneEntry>& scenes() {
    static std::vector<SceneEntry> v;
    return v;
}
std::vector<MachineEntry>& machines() {
    static std::vector<MachineEntry> v;
    return v;
}

SceneFn lookup(const std::string& key) {
    for (const SceneEntry& e : scenes())
        if (e.key == key) return e.fn;
    return nullptr;
}

const float kPi = 3.14159265f;

void drawReel(Canvas& c, float cx, float cy, float r, float pack, float angle) {
    const Theme& t = theme();
    // Tape pack, flange, hub, three spokes.
    c.fillCircle(cx, cy, r * (0.34f + 0.60f * pack), t.body);
    c.strokeCircle(cx, cy, r, t.neutral, stroke::kLine);
    c.fillCircle(cx, cy, r * 0.30f, t.background);
    c.strokeCircle(cx, cy, r * 0.30f, t.neutral, stroke::kLine);
    for (int i = 0; i < 3; ++i) {
        const float a = angle + float(i) * (2.f * kPi / 3.f);
        c.line(cx + std::cos(a) * r * 0.30f, cy + std::sin(a) * r * 0.30f,
               cx + std::cos(a) * r * 0.92f, cy + std::sin(a) * r * 0.92f, t.neutral, stroke::kLine);
    }
}

}  // namespace

void registerScene(const char* key, SceneFn fn) {
    for (SceneEntry& e : scenes())
        if (e.key == key) { e.fn = fn; return; }
    scenes().push_back({key, fn});
}

SceneFn findScene(const char* moduleId, int page) {
    if (!moduleId || !moduleId[0]) return nullptr;
    char paged[96];
    std::snprintf(paged, sizeof paged, "%s#%d", moduleId, page);
    if (SceneFn fn = lookup(paged)) return fn;
    return lookup(moduleId);
}

void drawScene(Canvas& canvas, const char* moduleId, const SceneInput& in) {
    canvas.save();
    canvas.clip(in.area.x, in.area.y, in.area.w, in.area.h);
    if (SceneFn fn = findScene(moduleId, in.page)) fn(canvas, in);
    else drawGenericScene(canvas, in);
    canvas.restore();
}

void drawGenericScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const Rect a = in.area;
    const int base = in.page * 8 + (in.altRow ? 4 : 0);

    // Four dials, one per colour, swept by the parameter value.
    const float r = a.h * 0.16f;
    const float cy = a.y + a.h * 0.36f;
    for (int h = 0; h < 4; ++h) {
        const float cx = a.x + a.w * (0.125f + 0.25f * float(h));
        const float v = in.params ? clamp(in.params[base + h], 0.f, 1.f) : 0.f;
        const float a0 = kPi * 0.75f, a1 = kPi * 2.25f;
        c.strokeArc(cx, cy, r, a0, a1, t.body, stroke::kLine);
        const Color col = in.altRow ? hueDim(h) : hueColor(h);
        c.strokeArc(cx, cy, r, a0, a0 + (a1 - a0) * v, col, in.touched == h ? stroke::kBold : stroke::kLine);
        const float ang = a0 + (a1 - a0) * v;
        c.fillCircle(cx + std::cos(ang) * r, cy + std::sin(ang) * r, in.touched == h ? 9.f : 6.f, col);
    }

    // The module's scope along the bottom.
    if (in.live) {
        const int n = 128;
        float pts[n * 2];
        const float x0 = a.x + layout::kMargin * 2.f, x1 = a.right() - layout::kMargin * 2.f;
        const float mid = a.y + a.h * 0.78f, amp = a.h * 0.14f;
        for (int i = 0; i < n; ++i) {
            pts[i * 2] = x0 + (x1 - x0) * float(i) / float(n - 1);
            pts[i * 2 + 1] = mid - clamp(in.live->scope[i], -1.f, 1.f) * amp;
        }
        c.line(x0, mid, x1, mid, t.body, stroke::kHair);
        c.polyline(pts, n, t.neutral, stroke::kLine);
    }
}

void registerTapeMachine(const char* machineId, TapeMachineFn fn) {
    for (MachineEntry& e : machines())
        if (e.id == machineId) { e.fn = fn; return; }
    machines().push_back({machineId, fn});
}

void drawTapeMachine(Canvas& c, const TapeMachineView& v) {
    c.save();
    c.clip(v.area.x, v.area.y, v.area.w, v.area.h);
    TapeMachineFn fn = nullptr;
    for (const MachineEntry& e : machines())
        if (v.machineId && e.id == v.machineId) fn = e.fn;
    if (fn) {
        fn(c, v);
    } else {
        // Plain reels: tape moves from the left reel to the right one as the position advances.
        const Theme& t = theme();
        const float frac = v.lengthFrames > 0.0 ? clamp(float(v.positionFrames / v.lengthFrames), 0.f, 1.f) : 0.f;
        const float r = v.area.h * 0.36f;
        const float cy = v.area.cy();
        const float lx = v.area.x + v.area.w * 0.30f, rx = v.area.x + v.area.w * 0.70f;
        // One turn of an average reel per 1.5 s of tape.
        const float angle = float(std::fmod(v.positionFrames / (double)kSampleRate / 1.5, 1.0)) * 2.f * kPi;
        drawReel(c, lx, cy, r, 1.f - frac, angle);
        drawReel(c, rx, cy, r, frac, angle);
        const float headY = v.area.bottom() - v.area.h * 0.08f;
        c.beginPath();
        c.moveTo(lx, cy + r);
        c.lineTo(v.area.cx() - 40.f, headY);
        c.lineTo(v.area.cx() + 40.f, headY);
        c.lineTo(rx, cy + r);
        c.stroke(t.neutral, stroke::kHair);
        c.fillRoundedRect(v.area.cx() - 18.f, headY - 14.f, 36.f, 20.f, 4.f, v.recording ? t.record : t.body);
    }
    c.restore();
}

}  // namespace nr
