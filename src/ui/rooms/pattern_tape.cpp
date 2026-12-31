// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/pattern_tape.h"

#include <algorithm>

#include "core/types.h"
#include "model/automation.h"
#include "model/chord_follow.h"
#include "model/pattern.h"
#include "ui/theme.h"

namespace nr {

void drawPatternOnTape(Canvas& c, const Arrangement& a, const Clip& clip, int track, bool pads, double pos,
                       double pxPerFrame, float cx, float x0, float x1, float top, float h) {
    const Theme& t = theme();
    const double bpm = a.bpm;
    auto X = [&](int64_t tick) { return float(double(cx) + (double(ticksToFrames(tick, bpm)) - pos) * pxPerFrame); };
    const int64_t loop = clip.loopLength, end = clip.start + clip.length;
    const float passW = X(clip.start + loop) - X(clip.start);

    // The notches where each repeat starts, top and bottom: one stroke.
    if (passW >= 4.f) {
        bool any = false;
        for (int64_t base = clip.start + loop; base < end; base += loop) {
            const float x = X(base);
            if (x < x0 - 1.f) continue;
            if (x > x1 + 1.f) break;
            if (!any) c.beginPath();
            any = true;
            c.moveTo(x, top);
            c.lineTo(x, top + 7.f);
            c.moveTo(x, top + h - 7.f);
            c.lineTo(x, top + h);
        }
        if (any) c.stroke(t.neutral, 3.f, Cap::Butt);
    }
    if (clip.notes.empty()) return;

    // The notes of the first pass, then of the repeats: a tick each, by time and pitch. Zoomed
    // so far out that a pass is a sliver, the repeats are left to the notches.
    int lo = 127, hi = 0;
    ClipFollower follow(a, clip, pads);
    for (const Note& n : clip.notes) {
        if (int64_t(n.start) >= loop) break;
        lo = n.pitch < lo ? n.pitch : lo;
        hi = n.pitch > hi ? n.pitch : hi;
    }
    if (follow.on()) {
        // Room for wherever a chord takes them, the same all along the clip.
        lo -= 7;
        hi += 7;
    }
    const int span = hi - lo < 12 ? 12 : hi - lo;
    const int base0 = (lo + hi) / 2 - span / 2;
    const float right = X(end) - 2.f;
    const int32_t step = patternStep(clip);
    // Ratchets are told apart only where a step is wide enough to show them.
    const bool showRatchets = X(clip.start + step) - X(clip.start) >= 12.f;
    for (int pass = 0; pass < 2; ++pass) {
        bool any = false;
        for (int64_t base = clip.start; base < end; base += loop) {
            if ((base == clip.start) != (pass == 0)) continue;
            if (pass == 1 && passW < 6.f) break;
            if (X(base) > x1) break;
            if (X(base + loop) < x0) continue;
            for (const Note& n : clip.notes) {
                if (int64_t(n.start) >= loop || base + n.start >= end) break;
                if (!patternNotePlays(n, track, base + n.start)) continue;   // its step rests this pass
                const int pitch = follow.pitch(n, base + n.start);
                const int reps = showRatchets ? clamp(int(n.ratchet), 1, kMaxNoteRatchet) : 1;
                for (int j = 0; j < reps; ++j) {
                    int64_t on = 0, off = n.length;
                    if (reps > 1) ratchetSpan(step, n.length, reps, j, &on, &off);
                    float nx0 = X(base + n.start + on), nx1 = X(base + n.start + off);
                    if (nx1 < x0 || nx0 > x1) continue;
                    if (reps > 1) nx1 -= 1.5f;
                    if (nx1 < nx0 + 2.f) nx1 = nx0 + 2.f;
                    if (nx1 > right) nx1 = right;
                    const float ny = top + h - 5.f - float(pitch - base0) / float(span) * (h - 10.f);
                    if (!any) c.beginPath();
                    any = true;
                    c.moveTo(nx0 + 1.f, ny);
                    c.lineTo(std::max(nx1, nx0 + 2.f), ny);
                }
            }
        }
        if (any) c.stroke(pass == 0 ? t.neutral : mix(t.neutral, t.background, 0.45f), 2.5f, Cap::Butt);
    }
}

void drawMoveOnTape(Canvas& c, const Clip& clip, double bpm, double pos, double pxPerFrame, float cx, float x0,
                    float x1, float top, float h) {
    const AutoLane* lane = nullptr;
    float widest = -1.f;
    for (const AutoLane& l : clip.lanes) {
        if (!l.curve || l.points.empty()) continue;
        float lo = 1.f, hi = 0.f;
        for (const AutoPoint& p : l.points) {
            if (p.value < 0.f) continue;
            lo = std::min(lo, p.value);
            hi = std::max(hi, p.value);
        }
        if (hi - lo <= widest) continue;
        widest = hi - lo;
        lane = &l;
    }
    if (!lane) return;
    auto X = [&](int64_t tick) { return float(double(cx) + (double(ticksToFrames(tick, bpm)) - pos) * pxPerFrame); };
    auto Y = [&](float v) { return top + h - 3.f - v * (h - 6.f); };
    const int64_t content = std::max<int64_t>(clipContent(clip), 1), end = clip.start + clip.length;
    const float passW = X(clip.start + content) - X(clip.start);
    bool any = false;
    for (int64_t base = clip.start; base < end; base += content) {
        // So far out that a pass is a sliver, the first one stands for them all.
        if (base > clip.start && passW < 8.f) break;
        const int64_t stop = std::min(base + content, end);
        if (X(stop) < x0) continue;
        if (X(base) > x1) break;
        float v = laneValueAt(*lane, 0), px = X(base);
        bool pen = v >= 0.f;
        if (!any) c.beginPath();
        any = true;
        if (pen) c.moveTo(px, Y(v));
        for (const AutoPoint& p : lane->points) {
            if (p.tick <= 0 || base + p.tick > stop) continue;
            const float x = X(base + p.tick);
            if (p.value < 0.f) {
                if (pen) c.lineTo(x, Y(v));
                pen = false;
                continue;
            }
            // Points closer than the eye can tell apart add nothing but cost.
            if (pen && x - px < 1.5f && p.value - v < 0.1f && v - p.value < 0.1f) continue;
            if (!pen) c.moveTo(x, Y(p.value));
            else if (lane->hold) c.lineTo(x, Y(v));
            if (pen) c.lineTo(x, Y(p.value));
            pen = true;
            v = p.value;
            px = x;
        }
        if (pen) c.lineTo(X(stop), Y(laneValueBefore(*lane, stop - base)));
    }
    if (any) c.stroke(mix(theme().body, theme().neutral, 0.4f), 2.f, Cap::Round);
}

}  // namespace nr
