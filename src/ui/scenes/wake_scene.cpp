// SPDX-License-Identifier: GPL-3.0-or-later
// nami.wake, the envelope follower: a launch under way, its wake spreading out behind it. The
// wake is the follower's output over the last few seconds, newest at the stern: loud playing
// throws a wide wake, silence leaves flat water. A tide gauge by the channel reads the level.
//
//   blue    attack    the bow wave: a steep curl for a fast attack, a long low ramp for a slow
//                     one; it stands as high as the envelope is now
//   green   release   the wake's lines: how long they take to settle is the release
//   white   gain      the launch itself: a bigger boat throws a bigger wake from the same water
//   orange  floor     the floor mark on the tide gauge, the level that reads as nothing; the
//                     float beside it is the level now, after the gain
// R2 row:
//   blue    listen    the lighthouse: lit and shining on the launch when it listens after the
//                     effects, dark before them
//   green   hold      the anchor: its chain as long as the hold, let down while a peak is held
//   white   polarity  the zero mark on the gauge: at the floor when unipolar, halfway up when
//                     bipolar
//   orange  mode      a boom of floats across the channel, in gate mode: open while the level is
//                     above the floor, shut below it
// Live: the wake is the scope (the output), the bow wave and the launch's lift the envelope
// (LiveState::v[2]), the float the reading (v[1]), the anchor the hold (v[3]).
#include <cmath>

#include "engines/mod/wake.h"
#include "ui/scene.h"
#include "ui/scenes/mod_scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kHorizon = 150.f;
const float kWater = 300.f;               // the launch's waterline
const float kGaugeTop = 176.f, kGaugeBottom = 476.f;   // 0 dBFS .. -72 dBFS
const float kMinFloor = -72.f, kMaxFloor = -12.f;

float gaugeY(float db) { return kGaugeTop + (kGaugeBottom - kGaugeTop) * sat(-db / 72.f); }

}  // namespace

void drawWakeScene(Canvas& c, const SceneInput& in) {
    const Theme& t = theme();
    const LiveState& l = *in.live;
    const bool mainRow = !in.altRow;
    const float attack = pv(in, Wake::kAttack), release = pv(in, Wake::kRelease), gain = pv(in, Wake::kGain);
    const float floorDb = lerp(kMinFloor, kMaxFloor, pv(in, Wake::kFloor));
    const bool post = stepOf(pv(in, Wake::kListen), 2) == 1;
    const float hold = pv(in, Wake::kHold);
    const bool uni = unipolarAt(in, Wake::kPolarity);
    const bool gate = stepOf(pv(in, Wake::kMode), 2) == 1;
    const float env = sat(l.v[Wake::kLiveEnvelope]), reading = sat(l.v[Wake::kLiveReading]);
    const bool holding = l.v[Wake::kLiveHolding] > 0.5f;

    c.save();
    const float W = fitHeight(c, in.area);
    const float bx = W * 0.58f;
    const float size = 0.85f + 0.7f * gain;
    const float len = 130.f * size;
    const float sternX = bx - 0.5f * len, bowX = bx + 0.5f * len;
    const float gx = W * 0.925f;

    // ---- sky and sea ----
    c.beginPath();
    c.rect(0.f, 0.f, W, kHorizon);
    c.fillLinear(0.f, 0.f, 0.f, kHorizon, t.background, mix(t.background, t.body, 0.4f));
    c.beginPath();
    for (int i = 0; i < 10; ++i) addDot(c, W * hash01(i + 4000), 10.f + 100.f * hash01(i + 4040));
    c.stroke(shade(t.neutral, 0.28f), 2.4f);
    c.beginPath();
    c.rect(0.f, kHorizon, W, kModH - kHorizon);
    c.fillLinear(0.f, kHorizon, 0.f, kModH, mix(t.background, t.body, 0.32f), t.background);
    c.line(0.f, kHorizon, W, kHorizon, shade(t.neutral, 0.3f), stroke::kHair);

    // ---- the lighthouse (R2 blue: listen) ----
    {
        const Color col = tint(in, 0, 1, shade(t.neutral, 0.42f));
        const float lx = W * 0.07f, base = kHorizon + 2.f, top = kHorizon - 58.f;
        c.beginPath();
        c.moveTo(lx - 9.f, base);
        c.lineTo(lx - 5.f, top);
        c.lineTo(lx + 5.f, top);
        c.lineTo(lx + 9.f, base);
        c.closePath();
        c.fill(mix(t.panel, t.body, 0.6f));
        c.stroke(shade(t.neutral, 0.35f), stroke::kHair);
        if (post) {
            // After the effects: lit, its beam laid on the launch.
            c.beginPath();
            c.moveTo(lx + 4.f, top - 6.f);
            c.lineTo(bx - 20.f, kWater - 44.f);
            c.lineTo(bx - 20.f, kWater - 14.f);
            c.closePath();
            c.fill(col.alpha(in.altRow ? 0.22f : 0.1f));
            c.fillCircle(lx, top - 6.f, 5.f, col);
        } else {
            c.strokeCircle(lx, top - 6.f, 4.f, col, stroke::kHair * 1.4f);
        }
    }

    // ---- the wake (green: release): the output over the last 2.7 s, newest at the stern ----
    {
        float up[kHistColumns * 2], down[kHistColumns * 2];
        int n = 0;
        for (int i = 0; i < kHistColumns; ++i) {
            const float x = histX(l, i, 0.f, sternX);
            if (x < -10.f) continue;
            const float v = histValue(l, i);
            const float e = uni ? sat(v) : sat(0.5f * (v + 1.f));
            const float d = sternX - x;
            const float spread = e * (16.f + 0.26f * d) * size;
            up[n * 2] = x;
            up[n * 2 + 1] = kWater - 2.f - 0.45f * spread;
            down[n * 2] = x;
            down[n * 2 + 1] = kWater + 7.f + spread;
            ++n;
        }
        const Color col = mainRow ? hueColor(1) : shade(t.neutral, 0.5f);
        // How far back a wake still shows: a dashed line astern, as long as the release.
        c.beginPath();
        addDashes(c, sternX - (30.f + (sternX - 30.f) * release), sternX - 6.f, kWater + 2.f, 6.f, 8.f);
        c.stroke(mainRow ? shade(col, 0.55f) : shade(t.neutral, 0.3f), stroke::kHair * 1.4f, Cap::Butt);
        if (n > 1) {
            const float w = mainRow ? lineFor(in, 1, 0) : stroke::kLine;
            // The churned water between the arms.
            c.beginPath();
            c.moveTo(up[0], up[1]);
            for (int i = 1; i < n; ++i) c.lineTo(up[i * 2], up[i * 2 + 1]);
            for (int i = n - 1; i >= 0; --i) c.lineTo(down[i * 2], down[i * 2 + 1]);
            c.closePath();
            c.fill(mix(t.background, t.body, 0.45f));
            c.beginPath();
            c.moveTo(up[0], up[1]);
            for (int i = 1; i < n; ++i) c.lineTo(up[i * 2], up[i * 2 + 1]);
            c.moveTo(down[0], down[1]);
            for (int i = 1; i < n; ++i) c.lineTo(down[i * 2], down[i * 2 + 1]);
            c.stroke(col, w);
            // Foam between the arms, where the wake is still wide.
            c.beginPath();
            for (int i = 1; i < n; i += 3) {
                const float gapY = down[i * 2 + 1] - up[i * 2 + 1];
                if (gapY < 14.f) continue;
                const float r = hash01(i + 4100);
                addDot(c, up[i * 2] + 4.f * r, up[i * 2 + 1] + gapY * (0.3f + 0.4f * r));
            }
            c.stroke(shade(t.neutral, 0.4f), 3.f);
        }
        // Calm water ahead of the wake's newest edge: the line it spreads from.
        c.line(sternX - 4.f, kWater + 6.f, bowX + 6.f, kWater + 6.f, shade(t.neutral, 0.3f), stroke::kHair);
    }

    // ---- the launch (white: gain), lifted at the bow by the envelope ----
    const float lift = 0.07f * env;
    {
        const Color col = mainRow ? hueColor(2) : shade(t.neutral, 0.7f);
        c.save();
        c.translate(sternX, kWater);
        c.rotate(-lift);
        c.scale(size, size);
        // The hull, stern at the origin.
        c.beginPath();
        c.moveTo(0.f, -18.f);
        c.lineTo(126.f, -26.f);
        c.quadTo(122.f, -4.f, 108.f, 5.f);
        c.lineTo(8.f, 6.f);
        c.closePath();
        c.fill(mix(t.background, t.body, 0.6f));
        c.stroke(col, mainRow ? lineFor(in, 2, 0) / size : stroke::kLine / size);
        // The wheelhouse and a short mast.
        c.beginPath();
        c.moveTo(34.f, -20.f);
        c.lineTo(38.f, -44.f);
        c.lineTo(72.f, -44.f);
        c.lineTo(78.f, -22.f);
        c.moveTo(52.f, -44.f);
        c.lineTo(52.f, -62.f);
        c.stroke(shade(t.neutral, 0.75f), stroke::kHair * 1.5f / size);
        c.restore();
    }

    // ---- the bow wave (blue: attack): as high as the envelope now, as steep as the attack is quick ----
    {
        const Color col = mainRow ? hueColor(0) : shade(t.neutral, 0.55f);
        const float h = (6.f + 40.f * env) * size;
        const float reach = 14.f + 92.f * attack;
        const float x = bowX + 2.f, y = kWater + 4.f;
        c.beginPath();
        c.moveTo(x - 10.f, y - h * 0.3f);
        c.quadTo(x + reach * 0.15f, y - h * 1.1f, x + reach * 0.35f + 4.f, y - h * 0.75f);
        c.quadTo(x + reach * 0.7f, y - h * 0.25f, x + reach + 6.f, y);
        c.stroke(col, mainRow ? lineFor(in, 0, 0) : stroke::kLine);
    }

    // ---- the anchor (R2 green: hold) ----
    {
        const Color col = tint(in, 1, 1, shade(t.neutral, 0.45f));
        const float w = in.altRow ? lineFor(in, 1, 1) * 0.6f : stroke::kHair * 1.5f;
        const float ax = sternX + 10.f;
        if (hold > 0.005f) {
            // Let down while a peak is held; hauled up to a third otherwise.
            const float depth = (30.f + 150.f * hold) * (holding ? 1.f : 0.3f);
            const float ay = kWater + 6.f + depth;
            c.beginPath();
            c.moveTo(ax, kWater - 10.f * size);
            c.lineTo(ax - 6.f, ay - 10.f);
            // The anchor: a shank, a stock, and the flukes.
            c.moveTo(ax - 6.f, ay - 10.f);
            c.lineTo(ax - 6.f, ay + 8.f);
            c.moveTo(ax - 12.f, ay - 6.f);
            c.lineTo(ax, ay - 6.f);
            c.moveTo(ax - 15.f, ay + 2.f);
            c.quadTo(ax - 6.f, ay + 13.f, ax + 3.f, ay + 2.f);
            c.stroke(col, w);
        } else {
            c.beginPath();   // stowed at the stern
            c.moveTo(ax - 4.f, kWater - 12.f * size - 10.f);
            c.lineTo(ax - 4.f, kWater - 12.f * size);
            c.stroke(col, w);
        }
    }

    // ---- the tide gauge (orange: floor), the level now, and the zero mark (R2 white) ----
    {
        // The pole with a mark every 12 dB.
        c.beginPath();
        c.moveTo(gx, kGaugeTop - 10.f);
        c.lineTo(gx, kGaugeBottom + 10.f);
        for (int db = 0; db >= -72; db -= 12) {
            const float y = gaugeY(float(db));
            c.moveTo(gx - 7.f, y);
            c.lineTo(gx + 7.f, y);
        }
        c.stroke(shade(t.neutral, 0.38f), stroke::kHair * 1.4f, Cap::Butt);
        // The zero of the output: the floor when unipolar, halfway up from it when bipolar.
        const float zeroY = gaugeY(uni ? floorDb : 0.5f * floorDb);
        c.beginPath();
        addDashes(c, gx - 70.f, gx + 22.f, zeroY, 7.f, 6.f);
        c.stroke(tint(in, 2, 1, shade(t.neutral, 0.32f)), in.altRow ? lineFor(in, 2, 1) : stroke::kHair, Cap::Butt);
        // The floor.
        const Color col = mainRow ? hueColor(3) : shade(t.neutral, 0.55f);
        const float fy = gaugeY(floorDb);
        c.beginPath();
        c.moveTo(gx - 18.f, fy);
        c.lineTo(gx + 18.f, fy);
        c.moveTo(gx + 18.f, fy);
        c.lineTo(gx + 30.f, fy - 6.f);
        c.lineTo(gx + 30.f, fy + 6.f);
        c.closePath();
        c.stroke(col, mainRow ? lineFor(in, 3, 0) : stroke::kLine);
        // The level now, after the gain, as a float on the pole.
        const float ly = reading > 0.f ? gaugeY(floorDb * (1.f - reading)) : fy;
        c.fillCircle(gx, ly, 6.f, t.neutral);
    }

    // ---- the boom (R2 orange: gate mode) ----
    if (gate) {
        // Across the channel below the gauge.
        const Color col = tint(in, 3, 1, shade(t.neutral, 0.45f));
        const float x0 = gx - 140.f, x1 = gx - 20.f, y = kGaugeBottom - 40.f;
        {
            const bool open = reading > 0.5f;
            const float mid = 0.5f * (x0 + x1), gapHalf = open ? 0.18f * (x1 - x0) : 0.f;
            c.beginPath();
            c.moveTo(x0, y);
            c.lineTo(mid - gapHalf, y);
            c.moveTo(mid + gapHalf, y);
            c.lineTo(x1, y);
            c.stroke(col, in.altRow ? lineFor(in, 3, 1) * 0.6f : stroke::kHair * 1.5f, Cap::Butt);
            c.beginPath();   // the floats
            for (float x = x0; x <= x1; x += 16.f) {
                if (open && std::fabs(x - mid) < gapHalf) continue;
                addDot(c, x, y);
            }
            c.stroke(col, in.altRow ? 9.f : 7.f);
        }
    }

    c.restore();
}

}  // namespace nr
