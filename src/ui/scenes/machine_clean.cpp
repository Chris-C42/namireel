// SPDX-License-Identifier: GPL-3.0-or-later
// nami.clean: a studio open-reel deck. Two large reels whose packs trade size as the tape
// runs, the tape path over two guide rollers and the head block, a pair of needle meters on
// the master level, and the transport keys. Machines use no control colours: neutral, body,
// panel, and the record lamp.
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kBoxW = 1024.f, kBoxH = 210.f;
const float kReelR = 88.f, kHub = 24.f, kFull = 78.f;
const float kReelY = 103.f;
const float kLeftX = 200.f, kRightX = 600.f;
const float kRollerR = 8.f;
const float kRollerY = 168.f;
const float kRollerL = 318.f, kRollerRt = 482.f;
const double kTapeUnitsPerSec = 230.0;   // visible tape speed at rate 1, in box units

// One reel: the pack, a flange with three windows (so the spokes turn), and the hub.
void drawReel(Canvas& c, float cx, float cy, float pack, float angle) {
    const Theme& t = theme();
    // Tape pack (a mid tone between the dark plate and the light flange), with a sheen ring.
    c.fillCircle(cx, cy, pack, mix(t.body, t.background, 0.1f));
    c.strokeCircle(cx, cy, pack, t.neutral.alpha(0.55f), stroke::kHair * 1.4f);
    c.strokeCircle(cx, cy, pack * 0.7f + kHub * 0.3f, mix(t.body, t.neutral, 0.2f), stroke::kHair);

    // Flange with three windows.
    c.beginPath();
    c.circle(cx, cy, kReelR);
    for (int i = 0; i < 3; ++i) {
        const float a0 = angle + float(i) * (kTau / 3.f) + 0.22f;
        const float a1 = a0 + kTau / 3.f - 0.62f;
        const float ri = kHub + 12.f, ro = kReelR - 9.f;
        c.moveTo(cx + std::cos(a0) * ri, cy + std::sin(a0) * ri);
        c.arc(cx, cy, ro, a0, a1, true);
        c.arc(cx, cy, ri, a1, a0, false);
        c.closePath();
        c.hole();
    }
    c.fill(mix(t.panel, t.neutral, 0.2f).alpha(0.9f));
    c.stroke(t.neutral, stroke::kHair * 1.4f);
    c.strokeCircle(cx, cy, kReelR, t.neutral, stroke::kLine);

    // Hub with three drive keys.
    c.fillCircle(cx, cy, kHub, t.panel);
    c.strokeCircle(cx, cy, kHub, t.neutral, stroke::kLine);
    c.beginPath();
    for (int i = 0; i < 3; ++i) {
        const float a = angle + float(i) * (kTau / 3.f);
        c.moveTo(cx + std::cos(a) * 8.f, cy + std::sin(a) * 8.f);
        c.lineTo(cx + std::cos(a) * (kHub - 5.f), cy + std::sin(a) * (kHub - 5.f));
    }
    c.stroke(t.neutral, stroke::kLine);
    c.fillCircle(cx, cy, 4.f, t.neutral);
}

// Where a tape leaving a pack (centre c, radius r) towards point q touches the pack.
// side: -1 for the supply reel (tape leaves its right side going down), +1 for the take-up.
void tangentPoint(float cx, float cy, float r, float qx, float qy, int side, float& tx, float& ty) {
    const float dx = qx - cx, dy = qy - cy;
    const float d = std::sqrt(dx * dx + dy * dy);
    const float phi = std::atan2(dy, dx);
    const float beta = std::acos(clamp(r / d, -1.f, 1.f));
    const float a = phi + float(side) * beta;
    tx = cx + std::cos(a) * r;
    ty = cy + std::sin(a) * r;
}

void drawMeter(Canvas& c, float x, float y, float w, float h, float level) {
    const Theme& t = theme();
    c.fillRoundedRect(x, y, w, h, 8.f, mix(t.panel, t.neutral, 0.06f));
    c.strokeRoundedRect(x, y, w, h, 8.f, t.body, stroke::kHair * 1.4f);
    const float px = x + w * 0.5f, py = y + h + 26.f;   // the pivot hides below the window
    const float r = h + 4.f;
    const float a0 = -kPi * 0.5f - 0.62f, a1 = -kPi * 0.5f + 0.62f;
    c.save();
    c.clip(x + 2.f, y + 2.f, w - 4.f, h - 4.f);
    c.strokeArc(px, py, r - 18.f, a0, a1, t.body, stroke::kHair * 1.4f);
    // The top of the scale (above 0 dB) is drawn heavier.
    const float a0db = a0 + (a1 - a0) * (24.f / 27.f);
    c.strokeArc(px, py, r - 15.f, a0db, a1, t.neutral.alpha(0.7f), stroke::kLine * 1.3f);
    c.beginPath();
    for (int i = 0; i <= 8; ++i) {
        const float a = a0 + (a1 - a0) * float(i) / 8.f;
        const float r0 = r - ((i & 1) ? 24.f : 28.f);
        c.moveTo(px + std::cos(a) * r0, py + std::sin(a) * r0);
        c.lineTo(px + std::cos(a) * (r - 18.f), py + std::sin(a) * (r - 18.f));
    }
    c.stroke(t.neutral.alpha(0.7f), stroke::kHair);
    const float a = a0 + (a1 - a0) * meterPos(level);
    c.line(px + std::cos(a) * (r - 64.f), py + std::sin(a) * (r - 64.f), px + std::cos(a) * (r - 10.f),
           py + std::sin(a) * (r - 10.f), t.neutral, stroke::kLine * 0.8f);
    c.restore();
}

}  // namespace

void drawCleanMachine(Canvas& c, const TapeMachineView& v) {
    const Theme& t = theme();
    c.save();
    fitBox(c, v.area, kBoxW, kBoxH);

    // The deck plate.
    c.fillRoundedRect(6.f, 4.f, 1012.f, 202.f, 16.f, t.panel);
    c.strokeRoundedRect(6.f, 4.f, 1012.f, 202.f, 16.f, t.body, stroke::kHair * 1.4f);
    c.line(680.f, 20.f, 680.f, 190.f, t.body, stroke::kHair);

    const ReelPair rp = reelPair(v.positionFrames, v.lengthFrames, kHub, kFull, kTapeUnitsPerSec);

    // Tape path: off the left pack, round the guide, across the heads, round the other guide,
    // onto the right pack.
    {
        float lx, ly, rx, ry;
        tangentPoint(kLeftX, kReelY, rp.packL, kRollerL - kRollerR, kRollerY, -1, lx, ly);
        tangentPoint(kRightX, kReelY, rp.packR, kRollerRt + kRollerR, kRollerY, +1, rx, ry);
        const float tapeY = kRollerY + kRollerR;
        c.beginPath();
        c.moveTo(lx, ly);
        c.lineTo(kRollerL - kRollerR, kRollerY);
        c.arc(kRollerL, kRollerY, kRollerR, kPi, kPi * 0.5f, false);
        c.lineTo(kRollerRt, tapeY);
        c.arc(kRollerRt, kRollerY, kRollerR, kPi * 0.5f, 0.f, false);
        c.lineTo(rx, ry);
        c.stroke(mix(t.neutral, t.body, 0.35f), stroke::kLine);
    }

    drawReel(c, kLeftX, kReelY, rp.packL, rp.angleL);
    drawReel(c, kRightX, kReelY, rp.packR, rp.angleR);

    // Guide rollers: their marks turn with the tape.
    for (int i = 0; i < 2; ++i) {
        const float x = i == 0 ? kRollerL : kRollerRt;
        c.fillCircle(x, kRollerY, kRollerR, t.panel);
        c.strokeCircle(x, kRollerY, kRollerR, t.neutral, stroke::kLine);
        const double turns = v.positionFrames / double(kSampleRate) * kTapeUnitsPerSec / double(kRollerR);
        const float a = float(std::fmod(turns, 2.0 * 3.14159265358979));
        c.line(x, kRollerY, x + std::cos(a) * (kRollerR - 3.f), kRollerY + std::sin(a) * (kRollerR - 3.f),
               t.neutral, stroke::kHair * 1.4f);
    }

    // Head block: erase, record, and play heads under the tape, and the capstan.
    {
        const float tapeY = kRollerY + kRollerR;
        c.fillRoundedRect(350.f, tapeY + 1.f, 100.f, 20.f, 5.f, mix(t.panel, t.body, 0.6f));
        c.strokeRoundedRect(350.f, tapeY + 1.f, 100.f, 20.f, 5.f, t.neutral, stroke::kHair * 1.4f);
        for (int i = 0; i < 3; ++i) {
            const float hx = 366.f + 30.f * float(i);
            const bool rec = v.recording && i == 1;
            c.fillRoundedRect(hx - 6.f, tapeY - 1.f, 12.f, 9.f, 3.f, rec ? t.record : t.neutral);
        }
        // Capstan under the tape, pinch roller pressing from above.
        c.fillCircle(461.f, tapeY + 4.f, 3.5f, t.neutral);
        c.fillCircle(461.f, tapeY - 6.f, 5.f, t.panel);
        c.strokeCircle(461.f, tapeY - 6.f, 5.f, t.neutral, stroke::kHair * 1.4f);
    }

    // Meters and keys.
    drawMeter(c, 704.f, 22.f, 140.f, 94.f, v.level[0]);
    drawMeter(c, 860.f, 22.f, 140.f, 94.f, v.level[1]);
    {
        const bool fwd = v.playing && v.rate > 0.f, back = v.playing && v.rate < 0.f;
        transportKey(c, 742.f, 140.f, 40.f, 30.f, 0, back);
        transportKey(c, 790.f, 140.f, 40.f, 30.f, 1, fwd);
        transportKey(c, 838.f, 140.f, 40.f, 30.f, 2, !v.playing);
        transportKey(c, 886.f, 140.f, 40.f, 30.f, 3, false);
        transportKey(c, 934.f, 140.f, 40.f, 30.f, 4, v.recording);
        // The record lamp.
        if (v.recording) glow(c, 716.f, 155.f, 4.f, 22.f, t.record.alpha(0.55f));
        c.fillCircle(716.f, 155.f, 7.f, v.recording ? t.record : t.body);
        c.strokeCircle(716.f, 155.f, 7.f, t.neutral.alpha(0.5f), stroke::kHair);
    }

    c.restore();
}

}  // namespace nr
