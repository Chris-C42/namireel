// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/pattern_tape.h"

#include <algorithm>

#include "core/types.h"
#include "model/pattern.h"
#include "ui/theme.h"

namespace nr {

void drawPatternOnTape(Canvas& c, const Clip& clip, int track, double bpm, double pos, double pxPerFrame, float cx,
                       float x0, float x1, float top, float h) {
    const Theme& t = theme();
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
    for (const Note& n : clip.notes) {
        if (int64_t(n.start) >= loop) break;
        lo = n.pitch < lo ? n.pitch : lo;
        hi = n.pitch > hi ? n.pitch : hi;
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
                const int reps = showRatchets ? clamp(int(n.ratchet), 1, kMaxNoteRatchet) : 1;
                for (int j = 0; j < reps; ++j) {
                    int64_t on = 0, off = n.length;
                    if (reps > 1) ratchetSpan(step, n.length, reps, j, &on, &off);
                    float nx0 = X(base + n.start + on), nx1 = X(base + n.start + off);
                    if (nx1 < x0 || nx0 > x1) continue;
                    if (reps > 1) nx1 -= 1.5f;
                    if (nx1 < nx0 + 2.f) nx1 = nx0 + 2.f;
                    if (nx1 > right) nx1 = right;
                    const float ny = top + h - 5.f - float(n.pitch - base0) / float(span) * (h - 10.f);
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

}  // namespace nr
