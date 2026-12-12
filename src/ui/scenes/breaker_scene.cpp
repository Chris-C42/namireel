// SPDX-License-Identifier: GPL-3.0-or-later
// nami.breaker, page 0 (DRIVE): a beach at the end of the day, a sea wall of concrete blocks
// on the right, and the waves rolling in to break on it. Each wave is a cycle of the sound
// drawn through the drive's own curve: a round swell when clean, a steep wall of water with a
// flattened top as the drive bites, a square cliff for fuzz, a crest that curls and splits
// for fold.
//
//   blue    drive     the wave: how hard its top is flattened, and the spray it throws
//   green   tone      the sun: low and red on the horizon for dark, high with rays for bright
//   white   cabinet   the sea wall: how high it stands out of the water
//   orange  mix       a surfer: on the sand with the dry sound, out on the wave with the effect
// R2 row:
//   blue    kind      the wave again: its shape is the kind's curve
//   green   tight     a sandbar under the break: the higher it stands, the higher up the
//                     sound the drive begins (what lies below passes clean)
//   white   size      the sea wall's blocks: small for a small speaker, big for a big cabinet
//   orange  bias      a windsock on the wall: limp with no bias, standing out with full
// Live: the waves roll in while sound comes in, as tall as how hard the shaper is pushed
// (LiveState::v[3]); their spray, and the plume where they hit the wall, follow how much it
// squashes (v[8]); the foreground ripple is the recent output (scope).
#include <cmath>

#include "engines/fx/breaker.h"
#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kHorizon = 176.f;
const float kSea = 318.f;            // the still water line
const float kWall = 744.f;           // the sea wall's face
const float kBed = 470.f;            // the sea bed at the wall
const float kShore = 150.f;          // where the sand meets the water
const float kWave = 82.f;            // a full wave's half height

struct State {
    Phase roll, flutter;
};
State& state() {
    static State s;
    return s;
}

// The kind's curve at input x, the kinds blended as the effect glides between them, scaled so
// the biggest value over -amp..amp is 1.
struct Curve {
    float w[4] = {1.f, 0.f, 0.f, 0.f};
    float drive = 0.4f, bias = 0.f, amp = 0.5f, norm = 1.f;
    float raw(float x) const {
        float y = 0.f;
        for (int k = 0; k < 4; ++k)
            if (w[k] > 0.f) y += w[k] * Breaker::curve(k, drive, bias, x);
        return y;
    }
    void normalise() {
        float m = 1e-6f;
        for (int i = 0; i <= 64; ++i) m = std::fmax(m, std::fabs(raw(amp * std::sin(kTau * float(i) / 64.f))));
        norm = 1.f / m;
    }
    // A wave's height at phase p (turns): the sound's cycle through the curve.
    float at(float p) const { return norm * raw(amp * std::sin(kTau * p)); }
};

// How much of the wave reaches x: it laps the sand on the left.
float reach(float x) { return 0.15f + 0.85f * smoothstep01((x - kShore + 40.f) / 220.f); }

// The beach: a slope of sand from the dunes down under the water.
float sandY(float x) { return 292.f + (x / kShore) * 40.f + 60.f * smoothstep01((x - kShore) / 260.f); }

// A surfer on a board at (x, y), leaning with the water. Board, crouched legs, body, arms out.
void drawSurfer(Canvas& c, float x, float y, float lean, float crouch, Color col, float width) {
    const Theme& t = theme();
    c.save();
    c.translate(x, y);
    c.rotate(lean);
    c.beginPath();
    c.moveTo(-30.f, 0.f);
    c.quadTo(-4.f, -9.f, 30.f, -3.f);
    c.quadTo(12.f, 5.f, -30.f, 0.f);
    c.closePath();
    c.fill(mix(t.background, col, 0.3f));
    c.stroke(col, width);
    const float k = 6.f * crouch;
    c.beginPath();
    c.moveTo(-9.f, -4.f);                 // back leg
    c.lineTo(-6.f + k * 0.3f, -18.f + k);
    c.lineTo(0.f, -30.f + k);
    c.moveTo(10.f, -5.f);                 // front leg
    c.lineTo(6.f, -18.f + k);
    c.lineTo(0.f, -30.f + k);
    c.lineTo(-2.f, -46.f + k);            // body
    c.moveTo(-18.f, -40.f + k);           // arms
    c.lineTo(-2.f, -42.f + k);
    c.lineTo(16.f, -46.f + k);
    c.stroke(col, width);
    c.fillCircle(-2.f, -53.f + k, 6.f, col);
    c.restore();
}

// The sandbar under the break (R2 green: tight), seen through the water.
void drawSandbar(Canvas& c, const SceneInput& in, float tight) {
    const Theme& t = theme();
    const Color col = tint(in, 1, 1, shade(t.neutral, 0.28f));
    const float w = in.altRow ? lineFor(in, 1, 1) : stroke::kHair * 1.4f;
    const float top = kBed - 24.f - 110.f * tight;
    c.beginPath();
    c.moveTo(250.f, kH + 4.f);
    c.cubicTo(330.f, top + 10.f, 380.f, top, 450.f, top);
    c.cubicTo(520.f, top, 580.f, top + 20.f, 660.f, kH + 4.f);
    c.closePath();
    c.fill((in.altRow ? mix(t.background, col, 0.3f) : mix(t.background, t.body, 0.45f)).alpha(0.7f));
    c.stroke(col, w);
    // Ripples in the sand.
    c.beginPath();
    for (int k = 0; k < 4; ++k) {
        const float x = 360.f + 40.f * float(k), y = top + 16.f + 6.f * float(k & 1);
        c.moveTo(x - 12.f, y);
        c.quadTo(x, y - 5.f, x + 12.f, y);
    }
    c.stroke(shade(in.altRow ? col : t.neutral, 0.45f), stroke::kHair);
}

}  // namespace

void drawBreakerScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const int base = in.page * 8;
    const float drive = pv(in, base + Breaker::kDrive), tone = pv(in, base + Breaker::kTone);
    const float cab = pv(in, base + Breaker::kCabinet), mixv = pv(in, base + Breaker::kMix);
    const int kindStep = stepOf(pv(in, base + Breaker::kKind), 4);
    const float tight = pv(in, base + Breaker::kTight), size = pv(in, base + Breaker::kSize);
    const float bias = pv(in, base + Breaker::kBias);
    const bool mainRow = !in.altRow;
    const bool sounding = l.level > 0.f;
    const float act = activity(l);
    const float squash = sounding ? sat(l.v[Breaker::kLiveSquash]) : 0.f;
    const float push = sounding ? sat(l.v[Breaker::kLivePush]) : 0.f;

    st.roll.advance(in.dt, sounding ? 0.35f + 0.25f * push : 0.f);
    st.flutter.advance(in.dt, sounding ? 3.f : 0.4f);

    // The wave's curve: the kinds as the effect blends them, at the drive and bias set, for
    // the level coming in (a middling level at rest).
    Curve cv;
    {
        const float kind = sounding ? clamp(l.v[Breaker::kLiveKind] * 3.f, 0.f, 3.f) : float(kindStep);
        int k0 = int(kind);
        if (k0 > 2) k0 = 2;
        for (float& w : cv.w) w = 0.f;
        cv.w[k0] = 1.f - (kind - float(k0));
        cv.w[k0 + 1] = kind - float(k0);
        cv.drive = drive;
        cv.bias = bias;
        // Drawn for the level coming in, but never so quiet the curve's shape is lost.
        const float level = sounding ? std::pow(10.f, (sat(l.v[Breaker::kLiveLevel]) - 1.f) * 3.f) : 0.4f;
        cv.amp = clamp(1.5f * level, 0.3f, 1.f);
        cv.normalise();
    }
    // Waves stand taller the harder the shaper is pushed; at rest, half height.
    const float height = kWave * (sounding ? 0.45f + 0.55f * push : 0.6f);
    const float lambda = 330.f;
    const float travel = st.roll.frac();
    auto waveY = [&](float x) {
        const float p = x / lambda - travel;
        return kSea - height * reach(x) * cv.at(p - std::floor(p));
    };

    c.save();
    fitBox(c, in.area, kW, kH);

    // ---- sky ----
    c.beginPath();
    c.rect(0.f, 0.f, kW, kHorizon);
    c.fillLinear(0.f, 0.f, 0.f, kHorizon, t.background, mix(t.background, t.body, 0.5f));
    c.beginPath();
    for (int i = 0; i < 12; ++i) addDot(c, 30.f + 680.f * hash01(i + 2100), 14.f + 90.f * hash01(i + 2120));
    c.stroke(shade(t.neutral, 0.28f + 0.2f * (1.f - tone)), 2.4f);

    // ---- the sun (green: tone): sets as the tone darkens, climbs and shines as it brightens ----
    {
        const Color col = mainRow ? hueColor(1) : shade(t.neutral, 0.5f);
        const float w = mainRow ? lineFor(in, 1, 0) : stroke::kHair * 1.6f;
        const float sx = 560.f, sy = lerp(kHorizon + 8.f, 66.f, tone), r = 30.f;
        c.save();
        c.clip(0.f, 0.f, kW, kHorizon);
        glow(c, sx, sy, r * 0.5f, r + 30.f + 70.f * tone, (mainRow ? col : t.neutral).alpha(0.08f + 0.16f * tone));
        c.beginPath();
        c.circle(sx, sy, r);
        c.fill(mix(t.background, col, 0.2f + 0.25f * tone));
        c.stroke(col, w);
        const float rays = clamp((tone - 0.45f) * 2.2f, 0.f, 1.f);
        if (rays > 0.02f) {
            c.beginPath();
            for (int k = 0; k < 12; ++k) {
                const float a = kTau * (float(k) + 0.5f) / 12.f;
                const float r0 = r + 10.f, r1 = r + 10.f + 34.f * rays * (k & 1 ? 0.6f : 1.f);
                c.moveTo(sx + r0 * std::cos(a), sy + r0 * std::sin(a));
                c.lineTo(sx + r1 * std::cos(a), sy + r1 * std::sin(a));
            }
            c.stroke(col, w);
        }
        c.restore();
        // Its light on the water, longer the higher it stands.
        c.beginPath();
        for (int k = 0; k < 5; ++k) {
            const float y = kHorizon + 10.f + 16.f * float(k) * (1.f + 0.5f * tone);
            const float half = (26.f - 4.f * float(k)) * (0.4f + tone);
            c.moveTo(sx - half, y);
            c.lineTo(sx + half, y);
        }
        c.stroke(shade(mainRow ? col : t.neutral, 0.3f + 0.3f * tone), stroke::kHair * 1.4f);
    }
    // The horizon.
    c.beginPath();
    c.moveTo(0.f, kHorizon);
    c.lineTo(kW, kHorizon);
    c.stroke(shade(t.neutral, 0.35f), stroke::kHair);

    // ---- the sea body, behind the wave ----
    c.beginPath();
    c.rect(0.f, kHorizon, kW, kH - kHorizon);
    c.fillLinear(0.f, kHorizon, 0.f, kH, mix(t.background, t.body, 0.35f), mix(t.background, t.body, 0.15f));

    // ---- the waves (blue: drive; R2 blue: kind) ----
    // A wave that is squashed hard leans forward, its top thrown ahead of its foot.
    const int n = 150;
    const float lean = 0.32f * squash;
    float wx[n + 1], wy[n + 1];
    for (int i = 0; i <= n; ++i) {
        const float x = kWall * float(i) / float(n);
        wy[i] = waveY(x);
        wx[i] = std::fmin(x + lean * (kSea - wy[i]) * reach(x), kWall);
    }
    {
        // The water in front of them.
        c.beginPath();
        c.moveTo(0.f, kH);
        for (int i = 0; i <= n; ++i) c.lineTo(wx[i], wy[i]);
        c.lineTo(kWall, kH);
        c.closePath();
        c.fillLinear(0.f, kSea - kWave, 0.f, kH, mix(t.background, t.body, 0.62f).alpha(0.92f), t.background.alpha(0.95f));
        // Lines of swell inside the body, following the surface and settling with depth.
        c.beginPath();
        for (int k = 1; k <= 2; ++k) {
            for (int i = 0; i <= n; i += 3) {
                const float x = kWall * float(i) / float(n);
                const float y = kSea + 34.f * float(k) + (wy[i] - kSea) * (0.45f / float(k));
                if (i == 0) c.moveTo(x, y);
                else c.lineTo(x, y);
            }
        }
        c.stroke(mix(t.background, t.body, 0.95f), stroke::kHair);
    }
    drawSandbar(c, in, tight);
    {
        const Color col = mainRow ? hueColor(0) : hueDim(0);
        c.beginPath();
        for (int i = 0; i <= n; ++i) {
            if (i == 0) c.moveTo(wx[i], wy[i]);
            else c.lineTo(wx[i], wy[i]);
        }
        c.stroke(col, lineFor(in, 0, mainRow ? 0 : 1));
    }
    // Spray off the crests, more as the drive squashes harder.
    if (squash > 0.05f) {
        c.beginPath();
        const int drops = int(4.f + 10.f * squash);
        for (int i = 2; i < n - 2; ++i) {
            const bool crest = wy[i] <= wy[i - 1] && wy[i] < wy[i + 1] && wy[i] < kSea - 0.5f * height;
            if (!crest) continue;
            const float x = wx[i];
            for (int d = 0; d < drops; ++d) {
                const float u = hash01(d * 7 + i), v = hash01(d * 7 + i + 3);
                const float up = fract(v + st.flutter.frac() * (0.3f + 0.4f * u));
                addDot(c, x + (u - 0.6f) * 46.f * squash + 20.f * up, wy[i] - 6.f - 50.f * squash * up * (1.f - 0.5f * up));
            }
        }
        c.stroke(shade(t.neutral, 0.4f + 0.4f * squash), 3.f);
    }

    // ---- the beach ----
    {
        c.beginPath();
        c.moveTo(-10.f, kH + 10.f);
        for (int i = 0; i <= 12; ++i) {
            const float x = -10.f + (kShore + 300.f) * float(i) / 12.f;
            c.lineTo(x, sandY(x));
        }
        c.lineTo(kShore + 290.f, kH + 10.f);
        c.closePath();
        c.fillLinear(0.f, 290.f, 0.f, kH, mix(t.panel, t.body, 0.55f), mix(t.background, t.body, 0.25f));
        c.beginPath();
        for (int i = 0; i <= 12; ++i) {
            const float x = -10.f + (kShore + 300.f) * float(i) / 12.f;
            if (i == 0) c.moveTo(x, sandY(x));
            else c.lineTo(x, sandY(x));
        }
        c.stroke(shade(t.neutral, 0.55f), stroke::kHair * 1.4f);
        // Marram on the dune.
        c.beginPath();
        for (int k = 0; k < 7; ++k) {
            const float x = 14.f + 15.f * float(k) + 6.f * hash01(k + 2200);
            const float y = sandY(x);
            c.moveTo(x, y);
            c.quadTo(x - 2.f, y - 14.f, x - 8.f + 4.f * hash01(k + 2210), y - 26.f);
        }
        c.stroke(shade(t.neutral, 0.4f), stroke::kHair * 1.3f);
    }

    // ---- the sea wall (white: cabinet; R2 white: size) ----
    float wallTop;
    {
        wallTop = kSea - 14.f - 196.f * cab;
        const float bs = lerp(24.f, 66.f, size);   // block size
        const Color face = mix(t.panel, t.body, 0.75f);
        c.beginPath();
        c.rect(kWall, wallTop, kW - kWall + 4.f, kH - wallTop + 4.f);
        c.fill(face);
        // Blocks in courses, from the bed up, staggered course by course.
        const bool blockTouched = isTouched(in, 2, 1);
        const Color gridCol = in.altRow ? (blockTouched ? hueColor(2) : hueDim(2)) : shade(t.neutral, 0.4f);
        c.save();
        c.clip(kWall, wallTop, kW - kWall + 4.f, kH - wallTop + 4.f);
        c.beginPath();
        int row = 0;
        for (float y = kH + 4.f; y > wallTop - bs; y -= bs, ++row) {
            c.moveTo(kWall, y);
            c.lineTo(kW + 4.f, y);
            const float off = (row & 1) ? bs * 0.5f : 0.f;
            for (float x = kWall + off; x < kW + 4.f; x += bs) {
                c.moveTo(x, y);
                c.lineTo(x, y - bs);
            }
        }
        c.stroke(gridCol, blockTouched ? stroke::kLine : stroke::kHair * 1.3f, Cap::Butt);
        c.restore();
        // The wall's outline: its face and top.
        const Color col = mainRow ? hueColor(2) : shade(t.neutral, 0.6f);
        c.beginPath();
        c.moveTo(kWall, kH + 4.f);
        c.lineTo(kWall, wallTop);
        c.lineTo(kW + 4.f, wallTop);
        c.stroke(col, mainRow ? lineFor(in, 2, 0) : stroke::kLine, Cap::Round, Join::Miter);
        // Fallen blocks at its foot.
        c.beginPath();
        for (int k = 0; k < 3; ++k) {
            const float x = kWall - 30.f - 34.f * float(k), s = bs * (0.6f - 0.12f * float(k));
            c.rect(x - s * 0.5f, kBed + 8.f - s - 6.f * float(k), s, s);
        }
        c.stroke(shade(t.neutral, 0.35f), stroke::kHair * 1.3f);
    }

    // ---- the plume where the wave meets the wall ----
    {
        const float hit = (kSea - wy[n]) / height;   // -1 (trough) .. 1 (crest) at the wall
        const float plume = sounding ? sat(0.5f + 0.5f * hit) * (0.3f + 0.7f * squash) * act : 0.f;
        if (plume > 0.03f) {
            const float h = std::fmin(150.f * plume, wy[n] - 30.f);
            c.beginPath();
            const int drops = 10 + int(18.f * plume);
            for (int d = 0; d < drops; ++d) {
                const float u = hash01(d + 2300), v = fract(hash01(d + 2310) + st.flutter.frac() * 0.7f);
                const float x = kWall - 10.f - 70.f * u * v;
                const float y = wy[n] - h * v * (1.6f - u) * (1.f - 0.4f * v);
                addDot(c, x, y);
            }
            c.stroke(shade(t.neutral, 0.5f + 0.4f * plume), 3.4f);
            glowEllipse(c, kWall - 24.f, wy[n] - 0.4f * h, 60.f, 0.6f * h + 10.f, t.neutral.alpha(0.1f * plume));
        }
    }

    // ---- the windsock on the wall (R2 orange: bias) ----
    {
        const Color col = tint(in, 3, 1, shade(t.neutral, 0.45f));
        const float w = in.altRow ? lineFor(in, 3, 1) : stroke::kHair * 1.6f;
        const float px = 900.f, py = wallTop, top = wallTop - 74.f;
        c.beginPath();
        c.moveTo(px, py);
        c.lineTo(px, top);
        c.stroke(col, w);
        // From hanging down (no bias) to standing out to the left: a striped cone, wide at the
        // pole, its first and last bands filled.
        const float flutter = (sounding ? 0.06f : 0.02f) * std::sin(kTau * st.flutter.frac() * 2.f) * (0.3f + bias);
        const float ang = lerp(1.45f, 0.05f, bias) + flutter;   // radians below the horizontal
        const float len = 58.f, oy = top + 5.f;
        const float dx = -std::cos(ang), dy = std::sin(ang);
        const float nx = -dy, ny = dx;
        auto edge = [&](float u, float side, float& ex, float& ey) {
            const float r = lerp(10.f, 4.f, u) * side;
            ex = px + dx * len * u + nx * r;
            ey = oy + dy * len * u + ny * r;
        };
        for (int band = 0; band < 3; band += 2) {
            float ax, ay, bx, by, cx2, cy2, dx2, dy2;
            edge(float(band) / 3.f, 1.f, ax, ay);
            edge(float(band + 1) / 3.f, 1.f, bx, by);
            edge(float(band + 1) / 3.f, -1.f, cx2, cy2);
            edge(float(band) / 3.f, -1.f, dx2, dy2);
            c.beginPath();
            c.moveTo(ax, ay);
            c.lineTo(bx, by);
            c.lineTo(cx2, cy2);
            c.lineTo(dx2, dy2);
            c.closePath();
            c.fill(mix(t.background, col, 0.55f));
        }
        float ax, ay, bx, by, cx2, cy2, dx2, dy2;
        edge(0.f, 1.f, ax, ay);
        edge(1.f, 1.f, bx, by);
        edge(1.f, -1.f, cx2, cy2);
        edge(0.f, -1.f, dx2, dy2);
        c.beginPath();
        c.moveTo(ax, ay);
        c.lineTo(bx, by);
        c.lineTo(cx2, cy2);
        c.lineTo(dx2, dy2);
        c.closePath();
        c.stroke(col, w);
        c.fillCircle(px, top, 3.f, col);
    }

    // ---- the surfer (orange: mix): from the sand out onto the wave ----
    {
        const Color col = mainRow ? hueColor(3) : shade(t.neutral, 0.5f);
        const float w = mainRow ? lineFor(in, 3, 0) : stroke::kLine;
        const float x = lerp(70.f, 520.f, mixv);
        float y, lean;
        const float onWater = smoothstep01((x - kShore + 10.f) / 60.f);
        const float wyAt = waveY(x), slope = (waveY(x + 8.f) - waveY(x - 8.f)) / 16.f;
        const float sand = sandY(x) - 2.f, sandSlope = (sandY(x + 8.f) - sandY(x - 8.f)) / 16.f;
        y = lerp(sand, std::fmin(wyAt, sand) - 2.f, onWater);
        lean = std::atan(lerp(sandSlope, slope, onWater)) * 0.85f;
        drawSurfer(c, x, y, clamp(lean, -0.6f, 0.6f), onWater * (0.5f + 0.5f * act), col, w);
    }

    // ---- the ripple in the foreground: the recent output ----
    {
        const int m = 72;
        c.beginPath();
        for (int i = 0; i <= m; ++i) {
            const float u = float(i) / float(m);
            const float x = kShore + 280.f + (kWall - kShore - 300.f) * u;
            const float y = 492.f - 13.f * scopeLerp(l, u);
            if (i == 0) c.moveTo(x, y);
            else c.lineTo(x, y);
        }
        c.stroke(shade(t.neutral, sounding ? 0.35f + 0.4f * act : 0.22f), stroke::kHair * 1.4f);
    }

    c.restore();
}

}  // namespace nr
