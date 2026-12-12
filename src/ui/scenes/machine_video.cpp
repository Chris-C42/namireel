// SPDX-License-Identifier: GPL-3.0-or-later
// nami.video: a video recorder seen from above with its lid off. A video cassette (front edge
// to the right) with both packs turning behind its window; the tape drawn out of it round two
// guide posts and half way round the tilted head drum, whose two heads spin with the tape; the
// erase and audio heads, the capstan, and the pinch roller. On the right, the front panel's
// display (the transport's state, the tape's place, two level bars, and a tracking marker that
// wanders as the tape plays) over the transport keys. Machines use no control colours:
// neutral, body, panel, and the record lamp.
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kBoxW = 1024.f, kBoxH = 210.f;
const float kCasX = 96.f, kCasY = 14.f, kCasW = 140.f, kCasH = 182.f;
const float kSupplyX = 160.f, kSupplyY = 64.f, kTakeY = 146.f;   // the two hubs
const float kHub = 12.f, kFull = 39.f;
const double kTapeUnitsPerSec = 60.0;
const float kDrumX = 478.f, kDrumY = 105.f, kDrumRX = 84.f, kDrumRY = 72.f;
const float kWrapFrom = -2.15f, kWrapTo = 2.15f;   // the tape touches the drum between these angles
const float kWrapOut = 5.f;                        // drawn this far outside the rim, so it shows
const float kPostX = 372.f, kPostTopY = 38.f, kPostBottomY = 172.f;
const float kDispX = 640.f, kDispY = 22.f, kDispW = 316.f, kDispH = 94.f;

// A row of `n` segments from x0 to x1 at y, the first `lit` of them into `on`, the rest into `off`.
void addSegments(Canvas& c, float x0, float x1, float y, int n, int lit, bool on) {
    const float step = (x1 - x0) / float(n);
    for (int i = 0; i < n; ++i) {
        if ((i < lit) != on) continue;
        c.moveTo(x0 + step * float(i), y);
        c.lineTo(x0 + step * (float(i) + 0.62f), y);
    }
}

}  // namespace

void drawVideoMachine(Canvas& c, const TapeMachineView& v) {
    const Theme& t = theme();
    c.save();
    fitBox(c, v.area, kBoxW, kBoxH);

    const Color dimLine = shade(t.neutral, 0.55f);
    const Color tape = mix(t.neutral, t.body, 0.35f);
    const ReelPair rp = reelPair(v.positionFrames, v.lengthFrames, kHub, kFull, kTapeUnitsPerSec);
    const float sec = float(std::fmod(v.positionFrames / double(kSampleRate), 1000.0));

    // The chassis.
    c.fillRoundedRect(40.f, 6.f, 944.f, 198.f, 18.f, t.panel);
    c.strokeRoundedRect(40.f, 6.f, 944.f, 198.f, 18.f, t.body, stroke::kHair * 1.4f);

    // The cassette: its shell, the window, the packs, and the hubs.
    c.fillRoundedRect(kCasX, kCasY, kCasW, kCasH, 10.f, mix(t.panel, t.body, 0.55f));
    c.strokeRoundedRect(kCasX, kCasY, kCasW, kCasH, 10.f, t.neutral, stroke::kLine);
    c.fillRoundedRect(kCasX + 14.f, kCasY + 14.f, kCasW - 36.f, kCasH - 28.f, 8.f, mix(t.panel, t.neutral, 0.12f));
    c.save();
    c.clip(kCasX + 14.f, kCasY + 14.f, kCasW - 36.f, kCasH - 28.f);
    c.fillCircle(kSupplyX, kSupplyY, rp.packL, mix(t.background, t.body, 0.3f));
    c.fillCircle(kSupplyX, kTakeY, rp.packR, mix(t.background, t.body, 0.3f));
    c.restore();
    c.fillCircle(kSupplyX, kSupplyY, kHub, t.panel);
    c.fillCircle(kSupplyX, kTakeY, kHub, t.panel);
    c.beginPath();
    c.roundedRect(kCasX + 14.f, kCasY + 14.f, kCasW - 36.f, kCasH - 28.f, 8.f);
    const float hubY[2] = {kSupplyY, kTakeY}, angles[2] = {rp.angleL, rp.angleR};
    for (int i = 0; i < 2; ++i) {
        c.circle(kSupplyX, hubY[i], kHub);
        for (int k = 0; k < 6; ++k) {
            const float a = angles[i] + float(k) * (kTau / 6.f);
            c.moveTo(kSupplyX + std::cos(a) * 5.f, hubY[i] + std::sin(a) * 5.f);
            c.lineTo(kSupplyX + std::cos(a) * (kHub - 1.5f), hubY[i] + std::sin(a) * (kHub - 1.5f));
        }
    }
    c.stroke(t.neutral, stroke::kHair * 1.6f);

    // The head drum: tilted, so seen as an ellipse; the upper drum's two heads go round with
    // the tape (a phase of its position, so they stand when it does).
    {
        c.beginPath();
        c.ellipse(kDrumX, kDrumY, kDrumRX, kDrumRY);
        c.fill(mix(t.panel, t.neutral, 0.16f));
        const float a = float(std::fmod(double(sec) * 1.3, 1.0)) * kTau;
        const float ca = std::cos(a), sa = std::sin(a);
        c.beginPath();
        c.ellipse(kDrumX, kDrumY, kDrumRX * 0.74f, kDrumRY * 0.74f);
        c.ellipse(kDrumX, kDrumY, 10.f, 9.f);
        c.moveTo(kDrumX - ca * kDrumRX * 0.74f, kDrumY - sa * kDrumRY * 0.74f);
        c.lineTo(kDrumX + ca * kDrumRX * 0.74f, kDrumY + sa * kDrumRY * 0.74f);
        c.stroke(dimLine, stroke::kHair * 1.6f);
        c.beginPath();
        c.ellipse(kDrumX, kDrumY, kDrumRX, kDrumRY);
        // The guide posts and the pinch roller share the rim's stroke.
        c.circle(kPostX, kPostTopY, 6.f);
        c.circle(kPostX, kPostBottomY, 6.f);
        c.circle(264.f, 185.f, 7.f);
        c.stroke(t.neutral, stroke::kLine);
        // The heads: short bright marks on the rim at either end of the bar.
        c.beginPath();
        for (int k = -1; k <= 1; k += 2) {
            const float hx = kDrumX + float(k) * ca * kDrumRX, hy = kDrumY + float(k) * sa * kDrumRY;
            c.moveTo(hx - float(k) * ca * 7.f, hy - float(k) * sa * 7.f);
            c.lineTo(hx, hy);
        }
        c.stroke(t.neutral, stroke::kBold);
    }

    // The erase head, the audio head, and the capstan.
    // They touch the tape from inside its loop; the pinch roller presses from outside.
    c.fillRoundedRect(288.f, 36.f, 22.f, 15.f, 4.f, mix(t.panel, t.body, 0.8f));
    c.fillRoundedRect(300.f, 160.f, 22.f, 15.f, 4.f, v.recording ? t.record : mix(t.panel, t.body, 0.8f));
    c.fillCircle(264.f, 172.f, 4.f, t.neutral);

    // The tape, over everything it runs past: out of the cassette's front, past the erase head,
    // round the first post, half way round the far side of the drum, round the second post, past
    // the audio head, and back in.
    {
        c.beginPath();
        float lx, ly;
        {
            // Off the supply pack towards its opening in the front edge.
            const float qx = kCasX + kCasW, qy = kCasY + 18.f;
            const float dx = qx - kSupplyX, dy = qy - kSupplyY, d = std::sqrt(dx * dx + dy * dy);
            const float a = std::atan2(dy, dx) - std::acos(clamp(rp.packL / d, -1.f, 1.f));
            lx = kSupplyX + std::cos(a) * rp.packL;
            ly = kSupplyY + std::sin(a) * rp.packL;
        }
        c.moveTo(lx, ly);
        c.lineTo(kCasX + kCasW, kCasY + 18.f);
        c.lineTo(kPostX, kPostTopY);
        for (int i = 0; i <= 24; ++i) {
            const float a = kWrapFrom + (kWrapTo - kWrapFrom) * float(i) / 24.f;
            c.lineTo(kDrumX + std::cos(a) * (kDrumRX + kWrapOut), kDrumY + std::sin(a) * (kDrumRY + kWrapOut));
        }
        c.lineTo(kPostX, kPostBottomY);
        c.lineTo(kCasX + kCasW, kCasY + kCasH - 18.f);
        {
            const float qx = kCasX + kCasW, qy = kCasY + kCasH - 18.f;
            const float dx = qx - kSupplyX, dy = qy - kTakeY, d = std::sqrt(dx * dx + dy * dy);
            const float a = std::atan2(dy, dx) + std::acos(clamp(rp.packR / d, -1.f, 1.f));
            c.lineTo(kSupplyX + std::cos(a) * rp.packR, kTakeY + std::sin(a) * rp.packR);
        }
        c.stroke(tape, stroke::kLine);
    }

    // The display: the transport's state, the tape's place, the levels, and the tracking.
    c.fillRoundedRect(kDispX, kDispY, kDispW, kDispH, 10.f, mix(t.background, t.body, 0.3f));
    c.strokeRoundedRect(kDispX, kDispY, kDispW, kDispH, 10.f, dimLine, stroke::kHair * 1.4f);
    {
        const float sx = kDispX + 26.f, sy = kDispY + 26.f;
        c.beginPath();
        if (v.playing && v.rate > 0.f) {
            c.moveTo(sx - 8.f, sy - 10.f);
            c.lineTo(sx + 10.f, sy);
            c.lineTo(sx - 8.f, sy + 10.f);
        } else if (v.playing) {
            c.moveTo(sx + 8.f, sy - 10.f);
            c.lineTo(sx - 10.f, sy);
            c.lineTo(sx + 8.f, sy + 10.f);
        } else {
            c.rect(sx - 8.f, sy - 8.f, 16.f, 16.f);
        }
        c.closePath();
        c.fill(t.neutral);

        const float frac = v.lengthFrames > 0.0 ? float(v.positionFrames / v.lengthFrames) : 0.f;
        const int litPos = int(sat(frac) * 30.f + 0.5f);
        const int litL = int(meterPos(v.level[0]) * 20.f + 0.5f), litR = int(meterPos(v.level[1]) * 20.f + 0.5f);
        // The tracking marker: a slow wander of the tape's place, centred while it stands.
        const float moving = sat(std::fabs(v.rate) * 3.f);
        const float track = moving * (0.6f * std::sin(sec * kTau * 0.11f) + 0.3f * std::sin(sec * kTau * 0.37f));
        const float trackX = kDispX + 228.f + 50.f * track;
        for (int on = 0; on < 2; ++on) {
            c.beginPath();
            addSegments(c, sx + 30.f, kDispX + kDispW - 20.f, sy, 30, litPos, on == 1);
            addSegments(c, sx - 8.f, kDispX + 170.f, kDispY + 56.f, 20, litL, on == 1);
            addSegments(c, sx - 8.f, kDispX + 170.f, kDispY + 72.f, 20, litR, on == 1);
            if (on == 0) {
                c.moveTo(kDispX + 178.f, kDispY + 64.f);
                c.lineTo(kDispX + 278.f, kDispY + 64.f);
            } else {
                c.moveTo(trackX, kDispY + 54.f);
                c.lineTo(trackX, kDispY + 74.f);
            }
            c.stroke(on == 1 ? t.neutral : shade(t.neutral, 0.28f), 6.f, Cap::Butt);
        }
    }

    // The keys and the record lamp.
    {
        const bool fwd = v.playing && v.rate > 0.f, back = v.playing && v.rate < 0.f;
        transportKey(c, 660.f, 140.f, 52.f, 34.f, 0, back);
        transportKey(c, 720.f, 140.f, 52.f, 34.f, 1, fwd);
        transportKey(c, 780.f, 140.f, 52.f, 34.f, 2, !v.playing);
        transportKey(c, 840.f, 140.f, 52.f, 34.f, 3, false);
        if (v.recording) glow(c, 924.f, 157.f, 4.f, 24.f, t.record.alpha(0.55f));
        c.fillCircle(924.f, 157.f, 8.f, v.recording ? t.record : t.body);
        c.strokeCircle(924.f, 157.f, 8.f, dimLine, stroke::kHair * 1.4f);
    }

    c.restore();
}

}  // namespace nr
