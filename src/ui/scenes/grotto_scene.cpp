// SPDX-License-Identifier: GPL-3.0-or-later
// nami.grotto, page 0 (REVERB): a sea cave seen from the water. The tunnel inside is ribbed
// with arches, and each arch lights with the tail as it was a moment ago: the newest sound at
// the mouth, the oldest deep inside, so an echo runs into the cave and fades there.
//
//   blue    size      the cave mouth: how wide and tall
//   green   decay     the back of the cave: the longer the tail, the deeper the tunnel goes
//   white   tone      a shaft of daylight through a hole in the roof: brighter, wider
//   orange  mix       a rowing boat: out on the open sea it hears the dry sound, rowed into the
//                     tunnel it hears the cave
// R2 row:
//   blue    kind      the shape of the mouth: a round grotto (room), a low flat slab (plate),
//                     a tall pointed vault (hall), a narrow cleft with a coil of kelp (spring)
//   green   predelay  stepping stones into the tunnel: the echoes begin past the last one
//   white   motion    light playing on the tunnel roof, wavering
//   orange  hold      the rowing boat drops anchor and the tail stops fading
// Live: the arches are the wet signal's envelope over the last second (LiveState::scope);
// the tunnel glows with the tail's energy now (v[1]); the roof light wavers with the motion
// phase (v[3]); the mouth morphs as the kind glides (v[4]); the anchor follows hold (v[5]).
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kWater = 404.f;          // the sea at the cliff foot
const float kCX = 470.f;             // the mouth's middle
const int kArches = 26;
const int kProfile = 25;             // points across an arch

// Grotto's parameters and live values (engines/fx/grotto.h).
const int kSize = 0, kDecay = 1, kTone = 2, kMix = 3, kKind = 4, kPredelay = 5, kMotion = 6, kHold = 7;
const int kLiveEnergy = 1, kLiveMotion = 3, kLiveKind = 4, kLiveHold = 5;

struct State {
    Phase shimmer, oars;
};
State& state() {
    static State s;
    return s;
}

// The mouth's outline for a blend of the four kinds: points from the left foot over the top
// to the right foot, relative to (kCX, kWater).
struct Mouth {
    float x[kProfile], y[kProfile];
    float top;   // the highest point's height above the water
};

float profile(int kind, float xn) {
    const float a = std::fabs(xn);
    switch (kind) {
    case 0: return std::sqrt(sat(1.f - a * a));                                          // round
    case 1: return std::pow(sat(1.f - std::pow(a, 6.f)), 1.f / 6.f);                    // a flat slab
    case 2: return std::sqrt(std::fmax(0.f, 4.f - (a + 1.f) * (a + 1.f))) / 1.7320508f;  // pointed
    default: return std::pow(sat(1.f - a * a), 0.7f);                                    // a cleft
    }
}

void makeMouth(Mouth& m, float size, float kind) {
    // Width and height of each kind at this size.
    static const float kWide[4] = {1.f, 1.35f, 0.82f, 0.56f};
    static const float kTall[4] = {1.f, 0.56f, 1.22f, 1.08f};
    float wgt[4] = {0.f, 0.f, 0.f, 0.f};
    const float k = clamp(kind, 0.f, 3.f);
    int k0 = int(k);
    if (k0 > 2) k0 = 2;
    const float f = k - float(k0);
    wgt[k0] = 1.f - f;
    wgt[k0 + 1] = f;
    const float halfW = 120.f + 150.f * size, tall = 150.f + 176.f * size;
    m.top = 0.f;
    for (int i = 0; i < kProfile; ++i) {
        const float xn = -1.f + 2.f * float(i) / float(kProfile - 1);
        float x = 0.f, y = 0.f;
        for (int j = 0; j < 4; ++j) {
            if (wgt[j] <= 0.f) continue;
            x += wgt[j] * xn * halfW * kWide[j];
            y += wgt[j] * profile(j, xn) * tall * kTall[j];
        }
        m.x[i] = x;
        m.y[i] = -y;
        m.top = std::fmax(m.top, y);
    }
}

// The mouth scaled towards the vanishing point by s (1 = the mouth itself).
void addArch(Canvas& c, const Mouth& m, float vy, float s) {
    for (int i = 0; i < kProfile; ++i) {
        const float x = kCX + m.x[i] * s, y = vy + (kWater + m.y[i] - vy) * s;
        if (i == 0) c.moveTo(x, y);
        else c.lineTo(x, y);
    }
}

// Perspective: how big an arch at depth z looks.
float depthScale(float z) { return 1.f / (1.f + z); }

// A rowing boat side on, bow to the left (heading in), at (x, y) on the water, scale s.
void drawRowingBoat(Canvas& c, float x, float y, float s, float oar, bool anchored, float anchorDrop, Color col,
                    float width) {
    const Theme& t = theme();
    c.save();
    c.translate(x, y);
    c.scale(s, s);
    if (anchored) {
        // The rode runs down from the bow to the anchor.
        const float d = 26.f + 34.f * anchorDrop;
        c.beginPath();
        c.moveTo(-26.f, -2.f);
        c.quadTo(-34.f, d * 0.5f, -30.f, d);
        c.moveTo(-30.f, d);
        c.lineTo(-30.f, d + 12.f);
        c.moveTo(-37.f, d + 4.f);
        c.lineTo(-23.f, d + 4.f);
        c.moveTo(-38.f, d + 8.f);
        c.quadTo(-30.f, d + 18.f, -22.f, d + 8.f);
        c.stroke(col, stroke::kHair * 1.8f / s);
    }
    // Hull.
    c.beginPath();
    c.moveTo(-36.f, -12.f);
    c.lineTo(30.f, -9.f);
    c.quadTo(28.f, 4.f, 16.f, 6.f);
    c.lineTo(-20.f, 6.f);
    c.quadTo(-32.f, 2.f, -36.f, -12.f);
    c.closePath();
    c.fill(t.background);
    c.stroke(col, width / s);
    // Rower and oar.
    c.fillCircle(2.f, -21.f, 5.f, col);
    c.beginPath();
    c.moveTo(2.f, -16.f);
    c.lineTo(2.f, -10.f);
    if (!anchored) {
        const float a = 0.5f + 0.35f * oar;
        c.moveTo(0.f, -13.f);
        c.lineTo(0.f + 40.f * std::cos(a), -13.f + 40.f * std::sin(a));
    }
    c.stroke(col, width / s);
    c.restore();
}

}  // namespace

void drawGrottoScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const int base = in.page * 8;
    const float size = pv(in, base + kSize), decay = pv(in, base + kDecay), tone = pv(in, base + kTone);
    const float mixv = pv(in, base + kMix);
    const int kindStep = stepOf(pv(in, base + kKind), 4);
    const float predelay = pv(in, base + kPredelay), motion = pv(in, base + kMotion);
    const bool hold = stepOf(pv(in, base + kHold), 2) == 1;
    const bool mainRow = !in.altRow;
    const float energy = sat(l.v[kLiveEnergy]);
    const bool sounding = l.level > 0.f || energy > 0.f;
    const float act = activity(l);
    // The kind glides between shapes while the effect runs; at rest it is the selector.
    const float kind = sounding ? clamp(l.v[kLiveKind] * 3.f, 0.f, 3.f) : float(kindStep);
    const float holdNow = sounding ? sat(l.v[kLiveHold]) : (hold ? 1.f : 0.f);
    const float motionPhase = l.v[kLiveMotion];

    st.shimmer.advance(in.dt, sounding ? 0.4f + 1.2f * energy : 0.f);
    st.oars.advance(in.dt, sounding && !hold ? 0.7f : 0.f);

    Mouth m;
    makeMouth(m, size, kind);
    const float vy = kWater - 0.32f * m.top;                 // the tunnel's vanishing point
    const float zBack = 0.5f + 5.5f * decay;                 // how deep it goes (green)
    const float zFront = 0.12f + 0.9f * predelay;            // where the echoes begin (R2 green)

    c.save();
    fitBox(c, in.area, kW, kH);

    // The cliff, with a strip of sky over its top.
    c.beginPath();
    c.rect(0.f, 0.f, kW, kWater);
    c.fillLinear(0.f, 0.f, 0.f, kWater, mix(t.panel, t.body, 0.55f), mix(t.background, t.body, 0.5f));
    c.beginPath();
    c.moveTo(0.f, 0.f);
    c.lineTo(kW, 0.f);
    c.lineTo(kW, 22.f);
    c.quadTo(780.f, 34.f, 600.f, 20.f);
    c.quadTo(380.f, 6.f, 180.f, 26.f);
    c.quadTo(90.f, 34.f, 0.f, 18.f);
    c.closePath();
    c.fill(t.background);
    // Strata: long faint lines across the rock, broken by the mouth.
    {
        const float halfOpen = std::fabs(m.x[0]) + 16.f;
        c.beginPath();
        for (int k = 0; k < 7; ++k) {
            const float y = 70.f + 46.f * float(k) + 8.f * hash01(k + 200);
            const float tilt = 10.f * (hash01(k + 210) - 0.5f);
            const bool cut = y > kWater - m.top - 12.f;
            const float xa = cut ? kCX - halfOpen : kW;
            c.moveTo(0.f, y + tilt);
            c.lineTo(xa, y - tilt * (xa / kW));
            if (cut) {
                c.moveTo(kCX + halfOpen, y);
                c.lineTo(kW, y - tilt);
            }
        }
        c.stroke(mix(t.background, t.body, 0.85f), stroke::kHair);
    }

    // ---- inside: darkness, the tunnel's water, the ribs lit by the tail ----
    c.beginPath();
    addArch(c, m, vy, 1.f);
    c.closePath();
    c.fill(mix(t.background, t.body, 0.12f + 0.2f * energy));
    // The water floor running in to the back.
    {
        const float sb = depthScale(zBack);
        const float half0 = std::fabs(m.x[0]), halfB = half0 * sb;
        const float yb = vy + (kWater - vy) * sb;
        c.beginPath();
        c.moveTo(kCX - half0, kWater);
        c.lineTo(kCX - halfB, yb);
        c.lineTo(kCX + halfB, yb);
        c.lineTo(kCX + half0, kWater);
        c.closePath();
        c.fill(mix(t.background, t.body, 0.3f + 0.15f * energy));
    }
    // Ribs: arch k stands between where the echoes begin and the back, and shows the tail as
    // it was (k / n) of a second ago. They are spaced by how big they look, and fewer when the
    // tunnel is short, so they never crowd into a blur. Five brightness steps, one stroke each.
    {
        const float sFront = depthScale(zFront), sBack = depthScale(zBack) * 1.04f;
        const int n = clamp(int((sFront - sBack) * 34.f), 5, kArches);
        float level[kArches], scale[kArches];
        for (int k = 0; k < n; ++k) {
            const float u0 = 1.f - float(k) / float(n), u1 = 1.f - float(k + 1) / float(n);
            float lv = 0.f;
            for (int j = 0; j < 5; ++j) lv = std::fmax(lv, scopeLerp(l, u1 + (u0 - u1) * float(j) / 4.f));
            // The scope is on a 60 dB scale; the top 36 dB is what the eye follows.
            level[k] = sat((lv - 0.4f) / 0.6f);
            scale[k] = sFront - (sFront - sBack) * std::pow(float(k) / float(n - 1), 0.85f);
        }
        for (int b = 0; b < 5; ++b) {
            bool any = false;
            c.beginPath();
            for (int k = 0; k < n; ++k) {
                const int bucket = level[k] < 0.06f ? 0 : 1 + clamp(int(level[k] * 4.f), 0, 3);
                if (bucket != b) continue;
                addArch(c, m, vy, scale[k]);
                any = true;
            }
            if (!any) continue;
            const Color col = b == 0 ? mix(t.background, t.body, 0.75f) : shade(t.neutral, 0.2f + 0.2f * float(b));
            c.stroke(col, b == 0 ? stroke::kHair : stroke::kHair + 0.5f * float(b));
        }
    }

    // ---- the back of the cave (green: decay) ----
    {
        const float sb = depthScale(zBack);
        const Color col = mainRow ? hueColor(1) : shade(t.neutral, 0.55f);
        c.beginPath();
        addArch(c, m, vy, sb);
        c.closePath();
        c.fill(mix(t.background, col, mainRow ? 0.22f + 0.2f * energy : 0.15f));
        c.beginPath();
        addArch(c, m, vy, sb);
        c.closePath();
        c.stroke(col, mainRow ? lineFor(in, 1, 0) : stroke::kLine);
    }

    // ---- light on the roof (R2 white: motion), wavering with the motion LFO ----
    if (in.altRow || motion > 0.02f) {
        const Color col = tint(in, 2, 1, shade(t.neutral, 0.3f));
        const float w = in.altRow ? lineFor(in, 2, 1) : stroke::kHair * 1.4f;
        const int n = 2 + int(motion * 5.f);
        c.beginPath();
        for (int k = 0; k < n; ++k) {
            const float z = 0.25f + (zBack - 0.25f) * (float(k) + 0.5f) / float(n) * 0.7f;
            const float s = depthScale(z) * 0.86f;
            const float wob = 0.6f + 5.f * motion;
            for (int i = 5; i <= kProfile - 6; ++i) {
                const float x = kCX + m.x[i] * s;
                const float y = vy + (kWater + m.y[i] - vy) * s + 6.f * s +
                                wob * s * std::sin(float(i) * 1.3f + kTau * motionPhase * (k & 1 ? 1.f : -1.f) + float(k));
                if (i == 5) c.moveTo(x, y);
                else c.lineTo(x, y);
            }
        }
        c.stroke(col, w);
    }

    // ---- the shaft of daylight (white: tone) ----
    {
        const float z = 0.55f, s = depthScale(z);
        const Color col = mainRow ? hueColor(2) : t.neutral;
        const float roof = vy + (kWater - m.top - vy) * s, floor = vy + (kWater - vy) * s;
        const float x = kCX - 0.28f * std::fabs(m.x[0]) * s;
        const float wTop = 6.f + 14.f * tone, wBot = 14.f + 60.f * tone;
        const float a = (mainRow ? 0.16f + 0.4f * tone : 0.08f + 0.12f * tone) + (isTouched(in, 2, 0) ? 0.15f : 0.f);
        c.beginPath();
        c.moveTo(x - wTop, roof);
        c.lineTo(x + wTop, roof);
        c.lineTo(x + wBot + 18.f, floor);
        c.lineTo(x - wBot + 18.f, floor);
        c.closePath();
        c.fillLinear(0.f, roof, 0.f, floor, col.alpha(a), col.alpha(a * 0.25f));
        // Where it lands on the water.
        glowEllipse(c, x + 18.f, floor, wBot * 1.3f, wBot * 0.3f, col.alpha(a * 1.2f));
        // The hole in the roof it falls through.
        c.beginPath();
        c.ellipse(x, roof, wTop + 3.f, 3.f + 2.f * tone);
        c.stroke(mainRow ? col : shade(t.neutral, 0.5f), mainRow ? lineFor(in, 2, 0) * 0.8f : stroke::kHair);
    }

    // ---- stepping stones into the tunnel (R2 green: predelay) ----
    if (in.altRow || predelay > 0.02f) {
        // One stone per stride of the gap, zigzagging in; nearer ones bigger.
        const Color col = tint(in, 1, 1, shade(t.neutral, 0.35f));
        const int n = 1 + int(predelay * 4.f);
        const float big = in.altRow && isTouched(in, 1, 1) ? 1.4f : 1.f;
        for (int k = 0; k < n; ++k) {
            const float z = (zFront - 0.06f) * (float(k) + 0.6f) / float(n);
            const float s = depthScale(z);
            const float y = vy + (kWater - vy) * s - 3.f * s;
            const float x = kCX + ((k & 1) ? 18.f : -18.f) * s;
            c.beginPath();
            c.ellipse(x, y, 11.f * s * big, 4.f * s * big);
            c.fill(col);
        }
    }

    // ---- a coil of kelp in a spring cave (R2 blue: kind) ----
    const float springW = sat(kind - 2.f);
    if (springW > 0.02f) {
        const Color col = tint(in, 0, 1, shade(t.neutral, 0.4f));
        const float top = kWater - m.top + 8.f, bot = kWater - 30.f;
        const int turns = 9;
        c.beginPath();
        for (int i = 0; i <= turns * 8; ++i) {
            const float u = float(i) / float(turns * 8);
            const float y = top + (bot - top) * u * springW;
            const float x = kCX + 14.f * std::sin(u * kTau * float(turns) + kTau * motionPhase);
            if (i == 0) c.moveTo(x, y);
            else c.lineTo(x, y);
        }
        c.stroke(col, in.altRow ? lineFor(in, 0, 1) : stroke::kHair * 1.4f);
    }

    // ---- the mouth (blue: size; R2 blue: kind) ----
    {
        const Color col = mainRow ? hueColor(0) : hueDim(0);
        const bool touched = isTouched(in, 0, 0) || isTouched(in, 0, 1);
        c.beginPath();
        addArch(c, m, vy, 1.f);
        c.stroke(col, touched ? stroke::kBold : stroke::kLine + 0.5f);
        // Hatching round the rim, as on the cliff in Cove.
        c.beginPath();
        for (int i = 1; i < kProfile - 1; i += 2) {
            const float dx = m.x[i + 1] - m.x[i - 1], dy = m.y[i + 1] - m.y[i - 1];
            const float len = std::sqrt(dx * dx + dy * dy) + 1e-6f;
            const float nx = dy / len, ny = -dx / len;   // outwards
            const float x = kCX + m.x[i], y = kWater + m.y[i];
            const float h = (i & 2) ? 9.f : 15.f;
            c.moveTo(x - nx * 5.f, y - ny * 5.f);
            c.lineTo(x - nx * (5.f + h), y - ny * (5.f + h));
        }
        c.stroke(shade(col, 0.75f), touched ? stroke::kLine : stroke::kHair * 1.6f);
    }

    // ---- the open sea in front ----
    c.beginPath();
    c.rect(0.f, kWater, kW, kH - kWater);
    c.fillLinear(0.f, kWater, 0.f, kH, mix(t.background, t.body, 0.4f), t.background);
    {
        const float ph = st.shimmer.frac() * kTau;
        c.beginPath();
        for (int k = 0; k < 4; ++k) {
            const float y = kWater + 16.f + 22.f * float(k) * (1.f + 0.3f * float(k));
            for (int j = 0; j < 5; ++j) {
                const float xa = 30.f + 210.f * float(j) + 70.f * hash01(k * 5 + j + 600) +
                                 (sounding ? 6.f * act * std::sin(ph + float(j + k)) : 0.f);
                c.moveTo(xa, y);
                c.lineTo(xa + 40.f + 26.f * float(k), y);
            }
        }
        c.stroke(shade(t.neutral, 0.24f), stroke::kHair);
        c.line(0.f, kWater, kW, kWater, shade(t.neutral, 0.55f), stroke::kLine);
    }
    // Fallen rocks at the cliff foot, clear of the mouth.
    {
        static const float kRocks[5][3] = {{40.f, 34.f, 15.f}, {104.f, 22.f, 10.f}, {176.f, 16.f, 7.f},
                                           {938.f, 30.f, 13.f}, {996.f, 20.f, 9.f}};
        const Color fillCol = mix(t.panel, t.body, 0.55f);
        const float y = kWater + 3.f;
        // Domes standing out of the water (a cubic with its handles at 4/3 of the height is
        // close to half an ellipse).
        for (int i = 0; i < 5; ++i) {
            const float x = kRocks[i][0], rx = kRocks[i][1], ry = kRocks[i][2];
            c.beginPath();
            c.moveTo(x - rx, y);
            c.cubicTo(x - rx, y - ry * 1.33f, x + rx, y - ry * 1.33f, x + rx, y);
            c.closePath();
            c.fill(fillCol);
        }
        c.beginPath();
        for (int i = 0; i < 5; ++i) {
            const float x = kRocks[i][0], rx = kRocks[i][1], ry = kRocks[i][2];
            c.moveTo(x - rx, y);
            c.cubicTo(x - rx, y - ry * 1.33f, x + rx, y - ry * 1.33f, x + rx, y);
            c.moveTo(x - rx * 1.4f, y + 6.f);
            c.lineTo(x + rx * 1.4f, y + 6.f);
        }
        c.stroke(shade(t.neutral, 0.45f), stroke::kHair * 1.4f);
    }

    // ---- the rowing boat (orange: mix; R2 orange: hold) ----
    {
        // From the open sea (dry) to the mouth, then into the tunnel (wet).
        const float zIn = 0.15f + 0.45f * (zBack - 0.15f);
        const float sIn = depthScale(zIn);
        float x, y, s;
        if (mixv < 0.5f) {
            const float f = smoothstep01(mixv * 2.f);
            x = lerp(kCX + std::fabs(m.x[0]) + 150.f, kCX + 30.f, f);
            y = lerp(kWater + 70.f, kWater + 4.f, f);
            s = lerp(1.25f, 0.95f, f);
        } else {
            const float f = smoothstep01(mixv * 2.f - 1.f);
            x = kCX + 30.f * lerp(1.f, sIn, f);
            y = lerp(kWater + 4.f, vy + (kWater - vy) * sIn, f);
            s = lerp(0.95f, 0.95f * sIn, f);
        }
        const Color col = mainRow ? hueColor(3) : hueDim(3);
        const float w = lineFor(in, 3, mainRow ? 0 : 1);
        const float oar = sounding && !hold ? std::sin(st.oars.frac() * kTau) : 0.f;
        drawRowingBoat(c, x, y, s, oar, holdNow > 0.01f, holdNow, col, w);
    }

    c.restore();
}

}  // namespace nr
