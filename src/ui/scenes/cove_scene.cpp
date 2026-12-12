// SPDX-License-Identifier: GPL-3.0-or-later
// nami.cove, page 0: a cove seen from above. A boat sounds its horn at the mouth; the sound
// crosses the water, hits the cliff at the back, and comes home as rings of echo.
//
//   blue    time      the cliff: how deep the cove is, so how far the echo travels
//   green   feedback  the returning rings: how many are in flight and how slowly they fade
//   white   age       sea fog over the cove; the rings wobble and break up as it thickens
//   orange  mix       a rowing boat: rowed out under the cliff it hears the echo, tucked in
//                     by the horn it hears the horn
// R2 row:
//   blue    sync      marker buoys that measure the cove in beats (none when free)
//   green   spread    the rings come back from two sides of the cliff in turn
//   white   low cut   a fishing net across the cove: longer as more low end is kept out
//   orange  hold      the rowing boat drops anchor and the rings stop fading
// Live: rings move while there is anything in the loop (v[3]) and brighten with it; the
// cliff follows the gliding delay time (v[0]); the wobble follows the wow phase (v[2]); the
// horn sends out rings of its own while sound comes in.
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kW = 1024.f, kH = 512.f;
const float kCY = 256.f;
const float kTopShore = 80.f, kBotShore = 432.f;
const float kMouthX = 70.f;
const float kHornX = 196.f;          // the sound leaves the boat's bow here
const float kCliffNear = 450.f, kCliffFar = 950.f;

// Cove's live values (engines/cove.h, Cove::Live).
const int kLiveTime = 0, kLiveWow = 2, kLiveLoop = 3;

struct State {
    Phase echo, horn, drift;
};
State& state() {
    static State s;
    return s;
}

float bendOf(float cliffX) { return std::fmin(170.f, (cliffX - kMouthX - 70.f) * 0.5f); }

// The shoreline inside the cove, from the top headland round the back wall to the bottom one.
void addShore(Canvas& c, float cliffX, bool move) {
    const float bend = bendOf(cliffX);
    const float xa = kMouthX + 30.f, xb = cliffX - bend;
    // Each arm ends in a rounded point that turns back to the edge of the picture.
    if (move) c.moveTo(kMouthX - 46.f, 0.f);
    c.cubicTo(kMouthX - 46.f, kTopShore - 34.f, kMouthX - 30.f, kTopShore + 4.f, kMouthX, kTopShore + 2.f);
    c.quadTo(kMouthX + 14.f, kTopShore + 1.f, xa, kTopShore);
    c.quadTo((xa + xb) * 0.5f, kTopShore + 12.f, xb, kTopShore);
    c.cubicTo(cliffX - bend * 0.35f, kTopShore, cliffX, kCY - bend * 0.8f, cliffX, kCY);
    c.cubicTo(cliffX, kCY + bend * 0.8f, cliffX - bend * 0.35f, kBotShore, xb, kBotShore);
    c.quadTo((xa + xb) * 0.5f, kBotShore - 10.f, xa, kBotShore);
    c.quadTo(kMouthX + 14.f, kBotShore - 1.f, kMouthX, kBotShore - 2.f);
    c.cubicTo(kMouthX - 30.f, kBotShore - 4.f, kMouthX - 46.f, kBotShore + 34.f, kMouthX - 46.f, kH);
}

// A point on the back wall, t in 0..1 from the top corner to the bottom one, with its normal
// pointing into the land.
void wallPoint(float cliffX, float t, float& x, float& y, float& nx, float& ny) {
    const float bend = bendOf(cliffX);
    float p0x, p0y, p1x, p1y, p2x, p2y, p3x, p3y, u;
    if (t < 0.5f) {
        u = t * 2.f;
        p0x = cliffX - bend; p0y = kTopShore;
        p1x = cliffX - bend * 0.35f; p1y = kTopShore;
        p2x = cliffX; p2y = kCY - bend * 0.8f;
        p3x = cliffX; p3y = kCY;
    } else {
        u = t * 2.f - 1.f;
        p0x = cliffX; p0y = kCY;
        p1x = cliffX; p1y = kCY + bend * 0.8f;
        p2x = cliffX - bend * 0.35f; p2y = kBotShore;
        p3x = cliffX - bend; p3y = kBotShore;
    }
    const float v = 1.f - u;
    x = v * v * v * p0x + 3.f * v * v * u * p1x + 3.f * v * u * u * p2x + u * u * u * p3x;
    y = v * v * v * p0y + 3.f * v * v * u * p1y + 3.f * v * u * u * p2y + u * u * u * p3y;
    const float dx = 3.f * v * v * (p1x - p0x) + 6.f * v * u * (p2x - p1x) + 3.f * u * u * (p3x - p2x);
    const float dy = 3.f * v * v * (p1y - p0y) + 6.f * v * u * (p2y - p1y) + 3.f * u * u * (p3y - p2y);
    const float len = std::sqrt(dx * dx + dy * dy) + 1e-6f;
    // Walking top to bottom with the water on the left, the land is on the right.
    nx = -dy / len;
    ny = dx / len;
    if (nx < 0.f) { nx = -nx; ny = -ny; }
}

void drawHornBoat(Canvas& c, float act) {
    const Theme& t = theme();
    c.save();
    c.translate(kHornX - 44.f, kCY);
    c.beginPath();
    c.moveTo(-40.f, -14.f);
    c.lineTo(14.f, -14.f);
    c.quadTo(36.f, -12.f, 46.f, 0.f);
    c.quadTo(36.f, 12.f, 14.f, 14.f);
    c.lineTo(-40.f, 14.f);
    c.quadTo(-45.f, 0.f, -40.f, -14.f);
    c.closePath();
    c.fill(t.panel);
    c.stroke(t.neutral, stroke::kLine);
    c.strokeRoundedRect(-30.f, -9.f, 30.f, 18.f, 3.f, t.neutral, stroke::kHair * 1.4f);
    // The horn.
    if (act > 0.f) glow(c, 14.f, 0.f, 2.f, 20.f, t.neutral.alpha(0.45f * act));
    c.fillCircle(14.f, 0.f, 4.5f, act > 0.f ? t.neutral : t.body);
    c.strokeCircle(14.f, 0.f, 4.5f, t.neutral, stroke::kHair * 1.4f);
    c.restore();
}

void drawDinghy(Canvas& c, float x, float y, bool anchored, Color col, float width) {
    const Theme& t = theme();
    c.save();
    c.translate(x, y);
    if (anchored) {
        // Rode and anchor, off the stern.
        c.beginPath();
        c.moveTo(-18.f, 2.f);
        c.quadTo(-30.f, 16.f, -34.f, 30.f);
        c.stroke(col, stroke::kHair * 1.6f);
        c.beginPath();
        c.moveTo(-34.f, 30.f);
        c.lineTo(-34.f, 44.f);
        c.moveTo(-40.f, 34.f);
        c.lineTo(-28.f, 34.f);
        c.moveTo(-41.f, 40.f);
        c.quadTo(-34.f, 50.f, -27.f, 40.f);
        c.stroke(col, stroke::kHair * 1.8f);
    } else {
        // Oars out.
        c.line(-4.f, -8.f, -12.f, -30.f, col, stroke::kHair * 1.8f);
        c.line(-4.f, 8.f, -12.f, 30.f, col, stroke::kHair * 1.8f);
        c.fillCircle(-12.5f, -31.f, 3.f, col);
        c.fillCircle(-12.5f, 31.f, 3.f, col);
    }
    c.beginPath();
    c.moveTo(-18.f, -8.f);
    c.lineTo(8.f, -8.f);
    c.quadTo(19.f, -7.f, 22.f, 0.f);
    c.quadTo(19.f, 7.f, 8.f, 8.f);
    c.lineTo(-18.f, 8.f);
    c.quadTo(-21.f, 0.f, -18.f, -8.f);
    c.closePath();
    c.fill(t.background);
    c.stroke(col, width);
    c.fillCircle(-4.f, 0.f, 4.f, col);   // the rower
    c.restore();
}

}  // namespace

void drawCoveScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    State& st = state();
    const int base = in.page * 8;
    const float time = pv(in, base + 0), feedback = pv(in, base + 1), age = pv(in, base + 2), mixv = pv(in, base + 3);
    const int sync = stepOf(pv(in, base + 4), 7);
    const float spread = pv(in, base + 5), lowcut = pv(in, base + 6);
    const bool hold = stepOf(pv(in, base + 7), 2) == 1;
    const bool mainRow = !in.altRow;

    const float loop = sat(l.v[kLiveLoop]);
    const bool live = l.level > 0.f || loop > 0.f;
    const float act = activity(l);
    const float wow = live ? l.v[kLiveWow] : 0.f;
    const float delay = live ? sat(l.v[kLiveTime]) : time;

    st.echo.advance(in.dt, live ? 0.55f + 0.9f * loop : 0.f);
    st.horn.advance(in.dt, act > 0.f ? 1.6f : 0.f);
    st.drift.advance(in.dt, 0.02f);

    const float cliffX = lerp(kCliffNear, kCliffFar, delay);
    const float bend = bendOf(cliffX);
    const float dist = cliffX - kHornX;

    c.save();
    fitBox(c, in.area, kW, kH);

    // Open water: faintly lighter towards the mouth.
    c.beginPath();
    c.rect(0.f, 0.f, kW, kH);
    c.fillLinear(0.f, 0.f, kW, 0.f, mix(t.background, t.body, 0.2f), t.background);

    // Returning rings (green): thrown back by the cliff and travelling home across the cove.
    // Feedback sets how slowly they fade, so how many are in flight. Age wobbles and wears
    // them; spread (R2) sends alternate rings back from the upper and lower cliff in turn.
    {
        const Color col = mainRow ? hueColor(1) : hueDim(1);
        const float w = lineFor(in, 1, mainRow ? 0 : 1);
        const float cx = cliffX + 36.f;                                     // behind the wall
        const float reach = cx - kHornX - 34.f;                             // they die at the horn
        const float sp = std::fmax(30.f, (reach - 50.f) / 11.f);
        const float fade = hold ? 1.f : 0.2f + 0.74f * feedback;            // per ring
        const float bright = live ? 0.55f + 0.45f * loop : 0.55f;
        const float halfH = (kBotShore - kTopShore) * 0.5f - 4.f;
        const float ph = st.echo.frac();
        float a = bright;
        for (int k = 0; k < 12; ++k) {
            const float rho = 50.f + sp * (float(k) + ph);
            if (rho > reach) break;
            float ak = a * (k == 0 ? sat(ph * 4.f + (live ? 0.f : 1.f)) : 1.f);
            ak *= sat((reach - rho) / sp);                                  // fade at the horn
            a *= fade;
            if (ak < 0.03f) continue;
            const float cy = kCY + (k & 1 ? 1.f : -1.f) * spread * 80.f;
            const float span = std::fmin(1.5f, std::asin(std::fmin(0.99f, (halfH + std::fabs(cy - kCY)) / rho)));
            // Points by arc length, so big rings stay round; the wobble has a fixed wavelength.
            const int n = clamp(int(2.f * span * rho / 20.f), 10, 28);
            const float wob = age * 6.f;
            c.beginPath();
            bool pen = false;
            for (int i = 0; i <= n; ++i) {
                const float th = kPi - span + 2.f * span * float(i) / float(n);
                const float r = rho + wob * std::sin(th * rho / 26.f + kTau * wow + float(k) * 1.3f);
                const float x = cx + r * std::cos(th), y = cy + r * std::sin(th);
                // Weathering: older tape wears gaps into the older rings.
                const float hash = fract(std::sin(float(i * 7 + k * 13) * 12.9898f) * 43758.5453f);
                const bool gapHere = i > 0 && hash < (age - 0.3f) * 0.3f * (0.5f + 0.1f * float(k));
                if (gapHere) { pen = false; continue; }
                if (!pen) c.moveTo(x, y);
                else c.lineTo(x, y);
                pen = true;
            }
            // Age also dulls each repeat a little more than the last.
            c.stroke(col.alpha(ak * (1.f - 0.5f * age * float(k) / 11.f)), w * (1.f - 0.03f * float(k)));
        }
    }

    // The horn's own rings while sound comes in.
    if (act > 0.f) {
        const float ph = st.horn.frac();
        for (int k = 0; k < 4; ++k) {
            const float r = 18.f + 32.f * (float(k) + ph);
            const float a = act * (1.f - r / 150.f);
            if (a <= 0.02f) continue;
            c.strokeArc(kHornX, kCY, r, -0.85f, 0.85f, t.neutral.alpha(a), stroke::kLine);
        }
    }

    // The fishing net (R2 white: low cut), hung from the top shore.
    {
        const float len = lowcut * (kBotShore - kTopShore - 40.f);
        if (in.altRow || lowcut > 0.02f) {
            const Color col = tint(in, 2, 1, t.body);
            const float nx = kHornX + dist * 0.43f;
            const float y0 = kTopShore + 4.f;
            if (len > 1.f) c.line(nx, y0, nx, y0 + len, col, stroke::kHair * 1.4f);
            for (float d = 0.f; d <= len; d += 22.f) c.fillCircle(nx, y0 + d, 4.f, col);
            if (in.altRow) c.fillCircle(nx, y0, 6.f, col);   // the post
        }
    }

    // Marker buoys (R2 blue: sync): the cove measured in beats; none when free.
    {
        static const int kMarks[7] = {0, 1, 2, 3, 4, 6, 8};
        const int n = kMarks[sync];
        const Color col = tint(in, 0, 1, t.body);
        for (int i = 1; i <= n; ++i) {
            const float x = kHornX + dist * float(i) / float(n + 1);
            c.fillCircle(x, kCY, 5.f, col);
            c.strokeCircle(x, kCY, 9.f, col.alpha(0.6f), stroke::kHair);
        }
    }

    // Land: both arms of the cove and the cliff at the back.
    c.beginPath();
    c.moveTo(kMouthX - 46.f, 0.f);
    addShore(c, cliffX, false);
    c.lineTo(kW, kH);
    c.lineTo(kW, 0.f);
    c.closePath();
    c.fill(mix(t.panel, t.body, 0.36f));
    // Contour lines inland, following the shore.
    for (int i = 1; i <= 2; ++i) {
        const float o = 26.f * float(i);
        c.beginPath();
        c.moveTo(kMouthX - 20.f + o, kTopShore - o);
        c.lineTo(cliffX - bend, kTopShore - o);
        c.cubicTo(cliffX - bend * 0.35f + o * 0.6f, kTopShore - o, cliffX + o, kCY - bend * 0.8f, cliffX + o, kCY);
        c.cubicTo(cliffX + o, kCY + bend * 0.8f, cliffX - bend * 0.35f + o * 0.6f, kBotShore + o, cliffX - bend, kBotShore + o);
        c.lineTo(kMouthX - 20.f + o, kBotShore + o);
        c.stroke(t.body.alpha(1.f - 0.3f * float(i)), stroke::kHair);
    }
    c.beginPath();
    addShore(c, cliffX, true);
    c.stroke(t.neutral, stroke::kLine);

    // The cliff (blue): the back wall with its hachures.
    {
        const Color col = mainRow ? hueColor(0) : hueDim(0);
        const bool touched = isTouched(in, 0, 0) || isTouched(in, 0, 1);
        c.beginPath();
        const int n = 15;
        for (int i = 0; i <= n; ++i) {
            float x, y, nx, ny;
            wallPoint(cliffX, 0.06f + 0.88f * float(i) / float(n), x, y, nx, ny);
            const float len = (i & 1) ? 9.f : 15.f;
            c.moveTo(x + nx * 4.f, y + ny * 4.f);
            c.lineTo(x + nx * (4.f + len), y + ny * (4.f + len));
        }
        c.stroke(col.alpha(0.75f), touched ? stroke::kLine : stroke::kHair * 1.6f);
        c.beginPath();
        float x0, y0, nx, ny;
        wallPoint(cliffX, 0.f, x0, y0, nx, ny);
        c.moveTo(x0, y0);
        c.cubicTo(cliffX - bend * 0.35f, kTopShore, cliffX, kCY - bend * 0.8f, cliffX, kCY);
        c.cubicTo(cliffX, kCY + bend * 0.8f, cliffX - bend * 0.35f, kBotShore, cliffX - bend, kBotShore);
        c.stroke(col, touched ? stroke::kBold : stroke::kLine + 0.5f);
    }

    drawHornBoat(c, act);

    // The rowing boat (orange: mix; R2: hold).
    {
        const float x = lerp(kHornX + 40.f, cliffX - bend * 0.62f - 26.f, mixv);
        const float y = kCY + 112.f + 2.f * std::sin(float(st.drift.v) * kTau * 3.f);
        const Color col = mainRow ? hueColor(3) : hueDim(3);
        drawDinghy(c, x, y, hold, col, lineFor(in, 3, mainRow ? 0 : 1));
    }

    // Sea fog (white: age), drifting with the tape's wow.
    if (age > 0.005f) {
        const Color col = mainRow ? hueColor(2) : t.neutral;
        const bool touched = isTouched(in, 2, 0);
        static const float kBank[3][3] = {{0.32f, -92.f, 1.0f}, {0.62f, 70.f, 1.25f}, {0.9f, -18.f, 0.9f}};
        for (int i = 0; i < 3; ++i) {
            const float x = kHornX + dist * kBank[i][0] + 18.f * std::sin(kTau * wow + float(i) * 2.1f) +
                            10.f * std::sin(float(st.drift.v) * kTau + float(i));
            const float y = kCY + kBank[i][1];
            const float rx = (60.f + 95.f * age) * kBank[i][2];
            glowEllipse(c, x, y, rx, rx * 0.34f, col.alpha((touched ? 0.3f : 0.17f) * age + 0.03f));
            if (touched) {
                c.beginPath();
                c.ellipse(x, y, rx * 0.8f, rx * 0.27f);
                c.stroke(col.alpha(0.5f), stroke::kHair);
            }
        }
    }

    c.restore();
}

}  // namespace nr
