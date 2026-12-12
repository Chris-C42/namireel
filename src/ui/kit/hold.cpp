// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/kit/hold.h"

#include "ui/kit/draw.h"

namespace nr {
namespace kit {

void holdRing(Canvas& c, float cx, float cy, float progress, const char* label) {
    const Theme& t = theme();
    const float r = 17.f;
    const float p = progress < 0.f ? 0.f : (progress > 1.f ? 1.f : progress);
    // A dark disc under it, so the ring reads over whatever the tape shows there.
    float w = 0.f;
    if (label && *label) w = capsWidth(c, label, 13.f) + 20.f;
    c.fillRoundedRect(cx - r - 7.f, cy - r - 7.f, 2.f * r + 14.f + w, 2.f * r + 14.f, r + 7.f, t.background.alpha(0.9f));
    c.strokeCircle(cx, cy, r, t.body, 5.f);
    if (p > 0.f) {
        const float top = -1.5707963f;
        c.beginPath();
        c.arc(cx, cy, r, top, top + 6.2831853f * p, true);
        c.stroke(t.neutral, 5.f, Cap::Butt);
    }
    if (label && *label) caps(c, cx + r + 12.f, cy + 5.f, label, 13.f, t.neutral);
}

}  // namespace kit
}  // namespace nr
