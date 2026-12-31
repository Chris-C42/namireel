// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/toy_view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "ui/kit/draw.h"
#include "ui/theme.h"

namespace nr {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kStripX0 = 92.f, kStripX1 = 988.f, kStripY0 = 468.f, kStripY1 = 546.f;
constexpr double kGlowTicks = 300.0;   // how long a thing shows that it has just sounded

void capsAt(Canvas& c, float x, float y, const char* text, float size, Color col, int align) {
    char up[64];
    size_t i = 0;
    for (; text && text[i] && i + 1 < sizeof up; ++i) up[i] = (text[i] >= 'a' && text[i] <= 'z') ? char(text[i] - 'a' + 'A') : text[i];
    up[i] = '\0';
    c.text(x, y, up, Font::Medium, size, col, align, 1.2f);
}

// 1 as a thing sounds, falling to 0.
void glows(const ToyPicture& p, float out[kToyThings]) {
    for (int i = 0; i < kToyThings; ++i) out[i] = 0.f;
    if (!p.moving || !p.hits) return;
    for (const ToyHit& h : *p.hits) {
        const double age = p.now - double(h.tick);
        if (age < 0.0) break;
        if (age < kGlowTicks) out[h.thing % kToyThings] = float(1.0 - age / kGlowTicks) * (0.4f + 0.6f * float(h.velocity) / 127.f);
    }
}

// The colour that has a thing on a page of what each one plays, or -1.
int hueOfThing(const ToyPicture& p, int thing) {
    if (p.focus != ToyFocus::Things) return -1;
    const int h = thing - p.first;
    return h >= 0 && h < 4 ? h : -1;
}

void nameUnder(Canvas& c, const ToyPicture& p, int thing, float x, float y, int align = AlignCenter | AlignBaseline) {
    const int h = hueOfThing(p, thing);
    capsAt(c, x, y, p.names[thing], h >= 0 ? 15.f : 13.f, h >= 0 ? hueColor(h) : kit::dim(), align);
}

// ---- the ring ----

void drawRings(Canvas& c, const ToyPicture& p) {
    const Theme& t = theme();
    const Toy& toy = *p.toy;
    const float cx = 292.f, cy = 276.f;
    const float radius[kToyRings] = {158.f, 124.f, 90.f, 56.f};
    const int32_t step = kToySteps[clamp<int>(toy.v[kRingStep], 0, kToyStepChoices - 1)];
    const double at = p.now / double(step);
    const int cur = int(at);
    const float in = float(at - double(cur));
    const bool own = p.focus != ToyFocus::Clip;   // the rings are the colours'
    float glow[kToyThings];
    glows(p, glow);

    // Each ring turns under one needle: the step at the top is the one that plays.
    for (int r = 0; r < kToyRings; ++r) {
        const int steps = clamp<int>(toy.v[size_t(kRingSteps + r)], 1, 32);
        const Color col = own ? hueColor(r) : mix(t.neutral, t.body, 0.18f * float(r));
        c.strokeCircle(cx, cy, radius[r], mix(t.body, col, 0.12f + 0.5f * glow[r]), p.touched == r && own ? 2.5f : stroke::kHair);
        // What this pass really plays on each of the steps ahead: 0 nothing, else the velocity.
        uint8_t vel[32] = {};
        bool ghost[32] = {};
        for (const ToyHit& h : *p.hits) {
            const int k = int(h.tick / step) - cur;
            if (k >= steps) break;
            if (k < 0 || h.thing != r) continue;
            vel[k] = h.velocity;
            ghost[k] = h.ghost;
        }
        const int ahead = int((int64_t(p.pass) + step - 1) / step) - cur;   // steps left in the pass
        // Steps, dropped hits, ghosts, then hits by how hard they are. Dots of one size are one
        // stroke, each a line too short to see with round ends: a fill would be a draw call a dot.
        static const float kDots[6] = {4.f, 0.f, 7.f, 13.f, 16.f, 19.f};
        for (int kind = 0; kind < 6; ++kind) {
            bool any = false;
            for (int k = 0; k < steps; ++k) {
                // Past the pass's end the ring begins again.
                const bool hit = ringHit(toy, r, k < ahead ? cur + k : k - ahead);
                const int v = k < ahead ? vel[k] : (hit ? 90 : 0);
                const int is = v > 0 ? (k < ahead && ghost[k] ? 2 : (v < 70 ? 3 : (v < 100 ? 4 : 5))) : (hit ? 1 : 0);
                if (is != kind) continue;
                const float a = -0.5f * kPi + (float(k) - in) * 2.f * kPi / float(steps);
                const float x = cx + radius[r] * std::cos(a), y = cy + radius[r] * std::sin(a);
                if (!any) c.beginPath();
                any = true;
                if (kind == 1) {
                    c.circle(x, y, 5.f);
                } else {
                    c.moveTo(x - 0.05f, y);
                    c.lineTo(x + 0.05f, y);
                }
            }
            if (!any) continue;
            const Color dot = kind == 0 ? mix(t.body, t.neutral, 0.35f) : (kind == 2 ? mix(t.background, col, 0.5f) : col);
            if (kind == 1) c.stroke(mix(t.background, col, 0.55f), stroke::kHair);
            else c.stroke(dot, kDots[kind], Cap::Round);
        }
    }
    c.beginPath();
    c.moveTo(cx - 8.f, cy - radius[0] - 26.f);
    c.lineTo(cx + 8.f, cy - radius[0] - 26.f);
    c.lineTo(cx, cy - radius[0] - 12.f);
    c.closePath();
    c.fill(t.neutral);
    c.line(cx, cy - radius[0] - 12.f, cx, cy - radius[3] + 12.f, t.neutral.alpha(0.35f), stroke::kHair, Cap::Butt);

    // What each ring is, in words, beside them.
    for (int r = 0; r < kToyRings; ++r) {
        const float y = 146.f + 84.f * float(r), x = 548.f;
        const Color col = own ? hueColor(r) : t.neutral;
        const bool lit = own && p.touched == r;
        const int steps = toy.v[size_t(kRingSteps + r)], hits = std::min<int>(toy.v[size_t(kRingHits + r)], steps);
        char buf[40];
        c.line(x - 26.f, y - 30.f, x - 26.f, y + 18.f, col.alpha(0.35f + 0.65f * glow[r]), 4.f + 4.f * glow[r], Cap::Butt);
        const bool shape = p.focus == ToyFocus::Shape && p.page == 0, turns = p.focus == ToyFocus::Shape && p.page == 1;
        if (hits > 0) std::snprintf(buf, sizeof buf, "%d in %d", hits, steps);
        else std::snprintf(buf, sizeof buf, "silent");
        c.text(x, y, buf, Font::Light, 40.f, shape ? col : mix(t.neutral, t.background, 0.2f), AlignLeft | AlignBaseline, lit ? 1.f : 0.f);
        std::snprintf(buf, sizeof buf, "turned %d", int(toy.v[size_t(kRingTurn + r)]) % std::max(1, steps));
        capsAt(c, x + 190.f, y - 14.f, buf, 13.f, turns && !p.second ? col : kit::dim(), AlignLeft | AlignBaseline);
        std::snprintf(buf, sizeof buf, "level %d", int(toy.v[size_t(kRingLevel + r)]));
        capsAt(c, x + 190.f, y + 5.f, buf, 13.f, turns && p.second ? col : kit::dim(), AlignLeft | AlignBaseline);
        capsAt(c, x + 310.f, y, p.names[r], 17.f, p.focus == ToyFocus::Things ? col : t.neutral, AlignLeft | AlignBaseline);
    }
}

// ---- the buoys ----

void drawBuoys(Canvas& c, const ToyPicture& p) {
    const Theme& t = theme();
    const Toy& toy = *p.toy;
    const int n = toyThings(toy);
    const bool own = p.focus == ToyFocus::Shape;
    const float water = 300.f, size = n > 6 ? 1.2f : 1.45f, lift = 6.f + 26.f * float(toy.v[kBuoySwell]) / 100.f;
    const float gap = std::min(150.f, 860.f / float(n)), x0 = 512.f - gap * 0.5f * float(n - 1);
    float glow[kToyThings];
    glows(p, glow);
    const Color blue = own ? hueColor(0) : mix(t.body, t.neutral, 0.6f), green = own ? hueColor(1) : mix(t.body, t.neutral, 0.5f);
    const Color white = own ? hueColor(2) : kit::dim(), orange = own ? hueColor(3) : mix(t.body, t.neutral, 0.3f);
    // The swell at a place along the row, as the buoys there feel it.
    auto surface = [&](float x) {
        const double turn = p.now / double(8 * kPPQ) - double((x - x0) / gap) * 5000.0 / 65536.0;
        return water - lift * float(std::sin(2.0 * 3.14159265358979 * turn));
    };

    // The chains: as long as each buoy's swing.
    c.beginPath();
    for (int b = 0; b < n; ++b) {
        const float x = x0 + gap * float(b), top = surface(x) + 14.f * size;
        const float len = 14.f + 62.f * (1.f - 4.f / float(4 + b * toy.v[kBuoySpread]));
        c.moveTo(x, top);
        c.lineTo(x, top + len);
        c.moveTo(x - 8.f, top + len);
        c.lineTo(x + 8.f, top + len);
    }
    c.stroke(orange, own && p.touched == 3 ? stroke::kBold : stroke::kLine);

    for (int b = 0; b < n; ++b) {
        const float x = x0 + gap * float(b), y = surface(x);
        const int32_t period = buoyPeriod(toy, b);
        const double phase = (p.now - double(buoyPhase(toy, p.roll, b))) / double(period);
        const float most = 0.2f + 0.34f * float(toy.v[kBuoySwell]) / 100.f;
        const float tilt = most * float(std::cos(2.0 * 3.14159265358979 * phase));
        // How long the first one takes to swing over and back.
        if (b == 0) {
            const float r = 112.f * size;
            c.strokeArc(x, y, r, -0.5f * kPi - most, -0.5f * kPi + most, white, own && p.touched == 2 ? stroke::kBold : 2.f);
            const float a = -0.5f * kPi + tilt;
            c.fillCircle(x + r * std::cos(a), y + r * std::sin(a), 4.5f, white);
        }
        c.save();
        c.translate(x, y);
        c.rotate(tilt);
        c.scale(size, size);
        // The cage and its bell.
        const Color cage = mix(t.neutral, t.background, 0.25f);
        c.beginPath();
        c.moveTo(-17.f, -4.f);
        c.lineTo(-7.f, -76.f);
        c.lineTo(7.f, -76.f);
        c.lineTo(17.f, -4.f);
        c.stroke(cage, 2.5f);
        c.beginPath();
        c.moveTo(-10.f, -34.f);
        c.quadTo(-8.f, -58.f, 0.f, -58.f);
        c.quadTo(8.f, -58.f, 10.f, -34.f);
        c.closePath();
        c.fill(mix(mix(t.body, t.neutral, 0.4f), t.neutral, glow[b]));
        c.fillCircle(0.f, -83.f, 4.f + 3.f * glow[b], mix(t.body, t.neutral, 0.3f + 0.7f * glow[b]));
        // The hull.
        c.beginPath();
        c.moveTo(-26.f, -5.f);
        c.lineTo(26.f, -5.f);
        c.lineTo(17.f, 14.f);
        c.lineTo(-17.f, 14.f);
        c.closePath();
        c.fill(mix(t.background, blue, own && p.touched == 0 ? 1.f : 0.75f));
        if (glow[b] > 0.02f) {
            // The sound of it, going out.
            const float r = 24.f + 34.f * (1.f - glow[b]);
            c.beginPath();
            c.arc(0.f, -46.f, r, -0.55f, 0.55f, true);
            c.stroke(t.neutral.alpha(glow[b]), 2.f);
            c.beginPath();
            c.arc(0.f, -46.f, r, kPi - 0.55f, kPi + 0.55f, true);
            c.stroke(t.neutral.alpha(glow[b]), 2.f);
        }
        c.restore();
        nameUnder(c, p, b, x, 438.f);
    }

    c.beginPath();
    for (int i = 0; i <= 96; ++i) {
        const float x = 24.f + 976.f * float(i) / 96.f;
        if (i == 0) c.moveTo(x, surface(x));
        else c.lineTo(x, surface(x));
    }
    c.stroke(green, own && p.touched == 1 ? stroke::kBold : stroke::kLine);
}

// ---- the pool ----

void drawPool(Canvas& c, const ToyPicture& p) {
    const Theme& t = theme();
    const Toy& toy = *p.toy;
    const float cx = 512.f, cy = 276.f, radius = 142.f;
    const int walls = toyThings(toy);
    const bool own = p.focus == ToyFocus::Shape;
    float glow[kToyThings];
    glows(p, glow);
    const Color blue = own ? hueColor(0) : t.neutral, green = own ? hueColor(1) : kit::dim();
    const Color white = own ? hueColor(2) : mix(t.body, t.neutral, 0.6f), orange = own ? hueColor(3) : kit::dim();
    const float turn = 2.f * kPi * float(poolTurn(toy, int32_t(p.now))) / 65536.f;

    c.fillCircle(cx, cy, radius, t.panel);
    const float half = kPi / float(walls), seam = 0.045f;
    c.beginPath();
    for (int w = 0; w < walls; ++w) {
        const float mid = turn + 2.f * half * float(w), a0 = mid - half + seam;
        c.moveTo(cx + (radius + 5.f) * std::cos(a0), cy + (radius + 5.f) * std::sin(a0));
        c.arc(cx, cy, radius + 5.f, a0, mid + half - seam, true);
    }
    c.stroke(mix(t.background, white, 0.6f), own && p.touched == 2 ? 9.f : 6.f, Cap::Round);
    for (int w = 0; w < walls; ++w) {
        const float mid = turn + 2.f * half * float(w);
        const int h = hueOfThing(p, w);
        if (glow[w] > 0.02f || h >= 0)
            c.strokeArc(cx, cy, radius + 5.f + 3.f * glow[w], mid - half + seam, mid + half - seam,
                        h >= 0 ? hueColor(h) : white.alpha(glow[w]), 6.f + 6.f * glow[w]);
        const float lx = cx + (radius + 30.f) * std::cos(mid), ly = cy + (radius + 24.f) * std::sin(mid) + 5.f;
        const float side = std::cos(mid);
        nameUnder(c, p, w, lx, ly, (side > 0.3f ? AlignLeft : (side < -0.3f ? AlignRight : AlignCenter)) | AlignBaseline);
    }

    // A wave that has just washed in.
    if (p.trace && p.moving) {
        for (const PebbleTrace::Wave& w : p.trace->waves) {
            const double age = p.now - double(w.tick);
            if (age < 0.0) break;
            if (age > 720.0) continue;
            const float k = float(age / 720.0), y = cy + radius * (0.75f - 0.5f * k), wide = std::sqrt(std::max(0.f, radius * radius - (y - cy) * (y - cy))) - 8.f;
            c.beginPath();
            for (int i = 0; i <= 24; ++i) {
                const float u = float(i) / 24.f * 2.f - 1.f;
                const float wy = y + 6.f * std::sin(u * 9.f + 5.f * k);
                if (i == 0) c.moveTo(cx + u * wide, wy);
                else c.lineTo(cx + u * wide, wy);
            }
            c.stroke(t.neutral.alpha(0.6f * (1.f - k)), stroke::kLine);
        }
    }

    // The pebbles and where they have just been.
    if (p.trace && p.trace->steps() > 0) {
        const PebbleTrace& tr = *p.trace;
        const double at = p.now / double(kPoolStep);
        const int last = tr.steps() - 1, now = clamp(int(at), 0, last);
        const float in = clamp(float(at - double(now)), 0.f, 1.f), k = radius / float(kPoolRadius) * 0.94f;
        auto place = [&](int step, int i, float* x, float* y) {
            const size_t o = size_t(step) * size_t(tr.pebbles) * 2u + size_t(i) * 2u;
            *x = cx + float(tr.xy[o]) * k;
            *y = cy + float(tr.xy[o + 1]) * k;
        };
        c.beginPath();
        for (int i = 0; i < tr.pebbles; ++i) {
            for (int s = std::max(0, now - 14); s <= now; s += 2) {
                float x, y;
                place(s, i, &x, &y);
                if (s == std::max(0, now - 14)) c.moveTo(x, y);
                else c.lineTo(x, y);
            }
        }
        if (now > 1) c.stroke(mix(t.panel, blue, 0.35f), stroke::kLine);
        for (int i = 0; i < tr.pebbles; ++i) {
            float x0, y0, x1, y1;
            place(now, i, &x0, &y0);
            place(std::min(now + 1, last), i, &x1, &y1);
            c.fillCircle(x0 + (x1 - x0) * in, y0 + (y1 - y0) * in, own && p.touched == 0 ? 10.f : 8.f, blue);
        }
    }

    // Gravity: a plumb line, longer the harder it pulls.
    {
        const float x = 236.f, top = cy - 120.f, len = 20.f + 190.f * float(toy.v[kPoolGravity]) / 100.f;
        c.beginPath();
        c.moveTo(x - 16.f, top);
        c.lineTo(x + 16.f, top);
        c.moveTo(x, top);
        c.lineTo(x, top + len);
        c.stroke(green, own && p.touched == 1 ? stroke::kBold : stroke::kLine);
        c.beginPath();
        c.moveTo(x - 9.f, top + len);
        c.lineTo(x + 9.f, top + len);
        c.lineTo(x, top + len + 20.f);
        c.closePath();
        c.fill(green);
    }
    // The spin: an arrow round the walls, as long as they are fast.
    {
        const float spin = float(toy.v[kPoolSpin]) / 100.f, r = radius + 104.f, from = -0.05f * spin;
        const float to = spin * 0.75f, w = own && p.touched == 3 ? stroke::kBold : stroke::kLine;
        if (std::fabs(spin) < 0.005f) {
            c.fillCircle(cx + r, cy, 5.f, orange);
        } else {
            c.beginPath();
            for (int i = 0; i <= 16; ++i) {
                const float a = from + (to - from) * float(i) / 16.f;
                if (i == 0) c.moveTo(cx + r * std::cos(a), cy + r * std::sin(a));
                else c.lineTo(cx + r * std::cos(a), cy + r * std::sin(a));
            }
            c.stroke(orange, w);
            const float dir = spin > 0.f ? 1.f : -1.f, ex = cx + r * std::cos(to), ey = cy + r * std::sin(to);
            const float tx = -std::sin(to) * dir, ty = std::cos(to) * dir;
            c.beginPath();
            c.moveTo(ex + tx * 14.f, ey + ty * 14.f);
            c.lineTo(ex - ty * 8.f, ey + tx * 8.f);
            c.lineTo(ex + ty * 8.f, ey - tx * 8.f);
            c.closePath();
            c.fill(orange);
        }
    }
}

// ---- the strip ----

// One pass from left to right, a row for each thing: what it plays, and where the tape is in it.
void drawStrip(Canvas& c, const ToyPicture& p) {
    const Theme& t = theme();
    const Toy& toy = *p.toy;
    const int things = toyThings(toy);
    const bool clip = p.focus == ToyFocus::Clip;
    const float rowH = (kStripY1 - kStripY0) / float(things);
    const double px = double(kStripX1 - kStripX0) / double(p.pass > 0 ? p.pass : 1);
    const bool rings = toy.kind == ToyKind::Ring && !clip;
    const bool roll = rollMatters(toy);

    c.fillRect(kStripX0, kStripY0, kStripX1 - kStripX0, kStripY1 - kStripY0, t.panel);
    // The beats, and the ends of the pass.
    c.beginPath();
    int32_t beat = kPPQ;
    while (double(beat) * px < 10.0) beat *= 4;
    for (int32_t b = beat; b < p.pass; b += beat) {
        const float x = kStripX0 + float(double(b) * px);
        c.moveTo(x, kStripY0);
        c.lineTo(x, kStripY1);
    }
    if (beat < p.pass) c.stroke(t.body.alpha(0.6f), 1.f, Cap::Butt);
    const Color ends = clip ? hueColor(0) : kit::dim();
    c.beginPath();
    c.moveTo(kStripX0, kStripY0 - 7.f);
    c.lineTo(kStripX0, kStripY1);
    c.moveTo(kStripX1, kStripY0 - 7.f);
    c.lineTo(kStripX1, kStripY1);
    c.moveTo(kStripX0, kStripY0 - 4.f);
    c.lineTo(kStripX1, kStripY0 - 4.f);
    c.stroke(ends, clip && p.touched == 0 ? stroke::kLine : stroke::kHair, Cap::Butt);

    const float gate = float(double(kToyGates[clamp<int>(toy.v[kToyGate], 0, kToyGateChoices - 1)]) * px);
    for (int thing = 0; thing < things; ++thing) {
        const float y = kStripY1 - rowH * (float(thing) + 0.5f);
        for (int kind = 0; kind < 2; ++kind) {   // hits, then the roll's own ghosts
            bool any = false;
            for (const ToyHit& h : *p.hits) {
                if (h.thing != thing || h.ghost != (kind == 1)) continue;
                const float x = kStripX0 + float(double(h.tick) * px);
                const float x1 = std::min(kStripX1, x + std::max(2.5f, gate - 1.5f));
                if (!any) c.beginPath();
                any = true;
                c.moveTo(x + 0.5f, y);
                c.lineTo(x1, y);
            }
            if (!any) continue;
            const int hue = hueOfThing(p, thing);
            Color col = rings ? hueColor(thing) : (hue >= 0 ? hueColor(hue) : (clip ? hueColor(1) : t.neutral));
            if (kind == 1) col = clip ? hueColor(2) : mix(t.panel, col, 0.5f);
            c.stroke(col.alpha(clip && kind == 0 && p.touched != 1 ? 0.8f : 1.f), std::max(2.f, rowH - (things > 5 ? 3.f : 5.f)), Cap::Butt);
        }
    }
    if (p.moving) {
        const float x = kStripX0 + float(p.now * px);
        c.line(x, kStripY0 - 8.f, x, kStripY1, t.neutral, 2.f, Cap::Butt);
    }
    capsAt(c, kStripX0 - 12.f, kStripY0 + 14.f, "pass", 12.f, clip ? hueColor(0) : kit::dim(), AlignRight | AlignBaseline);
    if (p.base[0]) {
        capsAt(c, kStripX0 - 12.f, kStripY1 - 20.f, "from", 11.f, clip ? hueColor(3) : kit::faint(), AlignRight | AlignBaseline);
        capsAt(c, kStripX0 - 12.f, kStripY1 - 4.f, p.base, 14.f, clip ? hueColor(3) : kit::dim(), AlignRight | AlignBaseline);
    }

    // The roll: what re-roll gave, and whether it does anything.
    char buf[72];
    if (!roll) std::snprintf(buf, sizeof buf, "exact: a re-roll changes nothing");
    else if (toy.vary) std::snprintf(buf, sizeof buf, "roll %04X   vary on: every pass its own", unsigned(toy.seed & 0xFFFFu));
    else std::snprintf(buf, sizeof buf, "roll %04X   every pass the same", unsigned(toy.seed & 0xFFFFu));
    capsAt(c, kStripX1, kStripY0 - 12.f, buf, 12.f, roll && toy.vary ? t.neutral : kit::dim(), AlignRight | AlignBaseline);
}

}  // namespace

void drawToy(Canvas& c, const ToyPicture& p) {
    if (!p.toy || !p.hits) return;
    switch (p.toy->kind) {
    case ToyKind::Buoys: drawBuoys(c, p); break;
    case ToyKind::Pool: drawPool(c, p); break;
    default: drawRings(c, p); break;
    }
    drawStrip(c, p);
}

void drawToyMark(Canvas& c, ToyKind kind, float cx, float cy, float r, Color col, float width) {
    if (kind == ToyKind::Ring) {
        c.beginPath();
        c.circle(cx, cy, r * 0.9f);
        c.circle(cx, cy, r * 0.45f);
        c.stroke(col, width);
        c.beginPath();
        for (int i = 0; i < 3; ++i) {
            const float a = -0.5f * kPi + 2.f * kPi * float(i * 3) / 8.f;
            c.circle(cx + r * 0.9f * std::cos(a), cy + r * 0.9f * std::sin(a), std::max(width, r * 0.17f));
        }
        c.fill(col);
    } else if (kind == ToyKind::Buoys) {
        c.save();
        c.translate(cx, cy + r * 0.45f);
        c.rotate(0.28f);
        c.beginPath();
        c.moveTo(-r * 0.32f, 0.f);
        c.lineTo(-r * 0.12f, -r * 1.2f);
        c.lineTo(r * 0.12f, -r * 1.2f);
        c.lineTo(r * 0.32f, 0.f);
        c.moveTo(-r * 0.55f, 0.f);
        c.lineTo(r * 0.55f, 0.f);
        c.lineTo(r * 0.32f, r * 0.3f);
        c.lineTo(-r * 0.32f, r * 0.3f);
        c.closePath();
        c.stroke(col, width);
        c.restore();
        c.beginPath();
        c.moveTo(cx - r, cy + r * 0.62f);
        c.quadTo(cx - r * 0.5f, cy + r * 0.3f, cx, cy + r * 0.62f);
        c.quadTo(cx + r * 0.5f, cy + r * 0.94f, cx + r, cy + r * 0.62f);
        c.stroke(col, width);
    } else {
        c.beginPath();
        for (int i = 0; i < 5; ++i) {
            const float a0 = 2.f * kPi * float(i) / 5.f + 0.12f, a1 = 2.f * kPi * float(i + 1) / 5.f - 0.12f;
            c.moveTo(cx + r * 0.9f * std::cos(a0), cy + r * 0.9f * std::sin(a0));
            c.arc(cx, cy, r * 0.9f, a0, a1, true);
        }
        c.stroke(col, width);
        c.beginPath();
        c.circle(cx - r * 0.3f, cy + r * 0.25f, std::max(width, r * 0.16f));
        c.circle(cx + r * 0.32f, cy - r * 0.1f, std::max(width, r * 0.16f));
        c.fill(col);
    }
}

void drawToyShelf(Canvas& c, int at) {
    const Theme& t = theme();
    const Rect sc = layout::kScene;
    c.fillRect(sc.x, sc.y, sc.w, sc.h, t.background.alpha(0.82f));
    static const char* const kSays[kToyKinds][2] = {{"up to four rings of hits,", "spread as evenly as they go"},
                                                    {"bells on a swell that drift", "apart and fall into step"},
                                                    {"pebbles thrown into", "a ring of ringing walls"}};
    const float w = 280.f, h = 296.f, gap = 26.f, x0 = sc.cx() - 1.5f * w - gap, y0 = sc.cy() - 0.5f * h;
    kit::caps(c, sc.cx(), y0 - 28.f, "a clip that plays itself", 16.f, kit::dim(), AlignCenter | AlignBaseline);
    for (int i = 0; i < kToyKinds; ++i) {
        const float x = x0 + (w + gap) * float(i);
        const bool lit = i == at;
        c.fillRoundedRect(x, y0, w, h, 10.f, lit ? kit::raised() : t.panel);
        if (lit) c.strokeRoundedRect(x + 1.f, y0 + 1.f, w - 2.f, h - 2.f, 10.f, t.neutral, 2.5f);
        drawToyMark(c, ToyKind(i), x + w * 0.5f, y0 + 106.f, 58.f, lit ? t.neutral : kit::dim(), stroke::kLine);
        kit::caps(c, x + w * 0.5f, y0 + 212.f, toyKindName(ToyKind(i)), 20.f, lit ? t.neutral : kit::dim(), AlignCenter | AlignBaseline);
        for (int k = 0; k < 2; ++k)
            c.text(x + w * 0.5f, y0 + 242.f + 22.f * float(k), kSays[i][k], Font::Regular, 16.f, kit::dim(), AlignCenter | AlignBaseline);
    }
}

}  // namespace nr
