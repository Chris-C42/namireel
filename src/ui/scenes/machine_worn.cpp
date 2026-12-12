// SPDX-License-Identifier: GPL-3.0-or-later
// nami.worn: a tired consumer open-reel deck. Two reels with six round holes, one of them a
// little warped so its rim wobbles as it turns, and a splice on each pack that goes round
// with it; a tension arm that twitches as the tape runs; a sagging tape path over two heads;
// one big level meter with a cracked glass; and an old rotary function knob instead of keys,
// pointing at rewind, stop, play, or wind. Scuffs on the plate. Machines use no control
// colours: neutral, body, panel, and the record lamp.
//
// Everything that moves follows the view: the reels and splices turn with the tape position,
// the arm twitches with it (so it is still when the tape is), the needle shows the master
// level, and the knob shows what the transport is doing.
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kBoxW = 1024.f, kBoxH = 210.f;
const float kReelR = 84.f, kHub = 20.f, kFull = 74.f;
const float kReelY = 102.f;
const float kLeftX = 226.f, kRightX = 562.f;
const double kTapeUnitsPerSec = 210.0;   // visible tape speed at rate 1, in box units
const float kRollerR = 7.f, kRollerY = 170.f;
const float kTapeY = kRollerY + kRollerR;
// The tension arm: pivoted low on the plate, under the left reel, reaching up to its roller.
const float kArmX = 268.f, kArmY = 194.f, kArmLen = 58.f, kArmAngle = -0.42f;
const float kRightRollerX = 470.f;
const float kWarp[2] = {2.2f, 0.9f};     // how far each reel's rim runs out of true

// Where a tape leaving a pack (centre c, radius r) towards point q touches the pack.
// side: -1 for the supply reel, +1 for the take-up reel.
void tangentPoint(float cx, float cy, float r, float qx, float qy, int side, float& tx, float& ty) {
    const float dx = qx - cx, dy = qy - cy;
    const float d = std::sqrt(dx * dx + dy * dy);
    const float a = std::atan2(dy, dx) + float(side) * std::acos(clamp(r / d, -1.f, 1.f));
    tx = cx + std::cos(a) * r;
    ty = cy + std::sin(a) * r;
}

// The rim, hub, and holes of a reel, added to the current path. The rim is drawn off centre
// by `warp` in the direction the reel has turned to, so a warped reel wobbles as it goes.
void addRim(Canvas& c, float cx, float cy, float angle, float warp) {
    const float ex = cx + warp * std::cos(angle), ey = cy + warp * std::sin(angle);
    c.circle(ex, ey, kReelR);
    c.circle(cx, cy, kHub);
}

void addHoles(Canvas& c, float cx, float cy, float angle, float warp) {
    const float ex = cx + warp * std::cos(angle), ey = cy + warp * std::sin(angle);
    c.circle(ex, ey, kReelR - 6.f);
    for (int i = 0; i < 6; ++i) {
        const float a = angle + float(i) * (kTau / 6.f);
        c.circle(cx + std::cos(a) * kReelR * 0.6f, cy + std::sin(a) * kReelR * 0.6f, kReelR * 0.16f);
    }
}

}  // namespace

void drawWornMachine(Canvas& c, const TapeMachineView& v) {
    const Theme& t = theme();
    c.save();
    fitBox(c, v.area, kBoxW, kBoxH);

    const Color rim = t.neutral;
    const Color dimLine = shade(t.neutral, 0.55f);
    const Color scuff = shade(t.neutral, 0.22f);

    // The deck plate, with its scuffs and screws.
    c.fillRoundedRect(84.f, 6.f, 856.f, 198.f, 20.f, t.panel);
    c.strokeRoundedRect(84.f, 6.f, 856.f, 198.f, 20.f, t.body, stroke::kHair * 1.4f);
    c.beginPath();
    c.moveTo(112.f, 44.f);
    c.lineTo(138.f, 33.f);
    c.moveTo(118.f, 52.f);
    c.lineTo(131.f, 47.f);
    c.moveTo(624.f, 186.f);
    c.lineTo(655.f, 191.f);
    c.moveTo(680.f, 20.f);
    c.lineTo(680.f, 190.f);   // the line between the tape and the controls
    c.stroke(scuff, stroke::kHair * 1.4f);

    const ReelPair rp = reelPair(v.positionFrames, v.lengthFrames, kHub, kFull, kTapeUnitsPerSec);

    // The tension arm twitches with the tape: a phase of the position, so it rests when the
    // tape does.
    const float sec = float(std::fmod(v.positionFrames / double(kSampleRate), 1000.0));
    const float moving = sat(std::fabs(v.rate) * 3.f);
    const float twitch = moving * (0.05f * std::sin(sec * kTau * 2.3f) + 0.025f * std::sin(sec * kTau * 7.1f));
    const float armA = kArmAngle + twitch;
    const float rollX = kArmX + std::cos(armA) * kArmLen, rollY = kArmY + std::sin(armA) * kArmLen;
    const float sag = 4.f + 2.f * moving * std::sin(sec * kTau * 0.9f);

    // The tape: off the left pack, round the arm's roller, across the heads, round the right
    // roller, up to the right pack. The free spans sag.
    {
        float lx, ly, rx, ry;
        tangentPoint(kLeftX, kReelY, rp.packL, rollX - kRollerR, rollY, -1, lx, ly);
        tangentPoint(kRightX, kReelY, rp.packR, kRightRollerX + kRollerR, kRollerY, +1, rx, ry);
        c.beginPath();
        c.moveTo(lx, ly);
        c.quadTo((lx + rollX - kRollerR) * 0.5f + sag, (ly + rollY) * 0.5f + sag, rollX - kRollerR, rollY);
        c.arc(rollX, rollY, kRollerR, kPi, kPi * 0.5f, false);
        c.lineTo(kRightRollerX, kTapeY);
        c.arc(kRightRollerX, kRollerY, kRollerR, kPi * 0.5f, 0.f, false);
        c.quadTo((rx + kRightRollerX + kRollerR) * 0.5f - sag, (ry + kRollerY) * 0.5f + sag, rx, ry);
        c.stroke(mix(t.neutral, t.body, 0.35f), stroke::kLine);
    }

    // The packs, each with a splice that goes round with it.
    c.fillCircle(kLeftX, kReelY, rp.packL, mix(t.body, t.background, 0.15f));
    c.fillCircle(kRightX, kReelY, rp.packR, mix(t.body, t.background, 0.15f));
    c.beginPath();
    const float packs[2] = {rp.packL, rp.packR}, angles[2] = {rp.angleL, rp.angleR}, xs[2] = {kLeftX, kRightX};
    for (int i = 0; i < 2; ++i) {
        const float a = angles[i] + 1.1f;
        c.moveTo(xs[i] + std::cos(a) * (packs[i] - 10.f), kReelY + std::sin(a) * (packs[i] - 10.f));
        c.lineTo(xs[i] + std::cos(a) * (packs[i] - 2.f), kReelY + std::sin(a) * (packs[i] - 2.f));
    }
    c.stroke(shade(t.neutral, 0.8f), stroke::kBold);

    // The reels: rims and hubs in one stroke, the holes in another.
    c.beginPath();
    for (int i = 0; i < 2; ++i) addRim(c, xs[i], kReelY, angles[i], kWarp[i]);
    c.stroke(rim, stroke::kLine);
    c.beginPath();
    for (int i = 0; i < 2; ++i) addHoles(c, xs[i], kReelY, angles[i], kWarp[i]);
    c.stroke(dimLine, stroke::kHair * 1.6f);
    // Hub keys, both reels.
    c.beginPath();
    for (int i = 0; i < 2; ++i)
        for (int k = 0; k < 3; ++k) {
            const float a = angles[i] + float(k) * (kTau / 3.f);
            c.moveTo(xs[i] + std::cos(a) * 7.f, kReelY + std::sin(a) * 7.f);
            c.lineTo(xs[i] + std::cos(a) * (kHub - 5.f), kReelY + std::sin(a) * (kHub - 5.f));
        }
    c.stroke(rim, stroke::kLine);

    // The tension arm and its roller, and the right-hand roller; marks on both turn with the tape.
    {
        const double turns = v.positionFrames / double(kSampleRate) * kTapeUnitsPerSec / double(kRollerR);
        const float a = float(std::fmod(turns, 2.0 * 3.14159265358979));
        c.fillCircle(rollX, rollY, kRollerR, t.panel);
        c.fillCircle(kRightRollerX, kRollerY, kRollerR, t.panel);
        c.beginPath();
        c.moveTo(kArmX, kArmY);
        c.lineTo(rollX - std::cos(armA) * kRollerR, rollY - std::sin(armA) * kRollerR);
        c.circle(rollX, rollY, kRollerR);
        c.circle(kRightRollerX, kRollerY, kRollerR);
        c.moveTo(rollX, rollY);
        c.lineTo(rollX + std::cos(a) * (kRollerR - 2.f), rollY + std::sin(a) * (kRollerR - 2.f));
        c.moveTo(kRightRollerX, kRollerY);
        c.lineTo(kRightRollerX + std::cos(a) * (kRollerR - 2.f), kRollerY + std::sin(a) * (kRollerR - 2.f));
        c.stroke(rim, stroke::kLine * 0.8f);
        c.fillCircle(kArmX, kArmY, 5.f, t.neutral);
    }

    // The head block: erase and record/play heads under the tape, the capstan and pinch roller.
    {
        c.fillRoundedRect(358.f, kTapeY + 1.f, 86.f, 20.f, 5.f, mix(t.panel, t.body, 0.6f));
        c.strokeRoundedRect(358.f, kTapeY + 1.f, 86.f, 20.f, 5.f, dimLine, stroke::kHair * 1.4f);
        c.fillRoundedRect(374.f, kTapeY - 1.f, 14.f, 9.f, 3.f, t.neutral);
        c.fillRoundedRect(414.f, kTapeY - 1.f, 14.f, 9.f, 3.f, v.recording ? t.record : t.neutral);
        c.fillCircle(455.f, kTapeY + 4.f, 3.5f, t.neutral);
        c.strokeCircle(455.f, kTapeY - 6.f, 5.f, rim, stroke::kHair * 1.4f);
    }

    // The meter: one big needle on the louder side, behind a cracked glass.
    {
        const float x = 700.f, y = 22.f, w = 216.f, h = 98.f;
        const float level = v.level[0] > v.level[1] ? v.level[0] : v.level[1];
        c.fillRoundedRect(x, y, w, h, 9.f, mix(t.panel, t.neutral, 0.07f));
        c.strokeRoundedRect(x, y, w, h, 9.f, dimLine, stroke::kHair * 1.4f);
        const float px = x + w * 0.5f, py = y + h + 30.f, r = h + 8.f;
        const float a0 = -kPi * 0.5f - 0.66f, a1 = -kPi * 0.5f + 0.66f;
        c.save();
        c.clip(x + 2.f, y + 2.f, w - 4.f, h - 4.f);
        c.strokeArc(px, py, r - 22.f, a0, a1, dimLine, stroke::kHair * 1.4f);
        c.strokeArc(px, py, r - 19.f, a0 + (a1 - a0) * (24.f / 27.f), a1, t.neutral, stroke::kLine * 1.3f);
        c.beginPath();
        for (int i = 0; i <= 10; ++i) {
            const float a = a0 + (a1 - a0) * float(i) / 10.f;
            const float r0 = r - ((i & 1) ? 28.f : 33.f);
            c.moveTo(px + std::cos(a) * r0, py + std::sin(a) * r0);
            c.lineTo(px + std::cos(a) * (r - 22.f), py + std::sin(a) * (r - 22.f));
        }
        // The crack across the glass.
        c.moveTo(x + 150.f, y + 4.f);
        c.lineTo(x + 162.f, y + 30.f);
        c.lineTo(x + 155.f, y + 44.f);
        c.lineTo(x + 176.f, y + 74.f);
        c.moveTo(x + 162.f, y + 30.f);
        c.lineTo(x + 186.f, y + 36.f);
        c.stroke(dimLine, stroke::kHair * 1.4f);
        const float a = a0 + (a1 - a0) * meterPos(level);
        c.line(px + std::cos(a) * (r - 70.f), py + std::sin(a) * (r - 70.f), px + std::cos(a) * (r - 12.f),
               py + std::sin(a) * (r - 12.f), t.neutral, stroke::kLine * 0.9f);
        c.restore();
    }

    // The function knob: a chicken-head pointer on one of four marks.
    {
        const float kx = 752.f, ky = 164.f, kr = 22.f;
        const float marks[4] = {-kPi * 0.5f - 0.95f, -kPi * 0.5f - 0.32f, -kPi * 0.5f + 0.32f, -kPi * 0.5f + 0.95f};
        int mode = 1;                                      // stop
        if (v.playing && v.rate < 0.f) mode = 0;           // rewind
        else if (v.playing && v.rate > 1.3f) mode = 3;     // wind on
        else if (v.playing) mode = 2;                      // play
        c.beginPath();
        for (int i = 0; i < 4; ++i) {
            c.moveTo(kx + std::cos(marks[i]) * (kr + 8.f), ky + std::sin(marks[i]) * (kr + 8.f));
            c.lineTo(kx + std::cos(marks[i]) * (kr + 15.f), ky + std::sin(marks[i]) * (kr + 15.f));
        }
        c.stroke(dimLine, stroke::kLine);
        c.fillCircle(kx, ky, kr, mix(t.panel, t.body, 0.55f));
        c.strokeCircle(kx, ky, kr, dimLine, stroke::kHair * 1.4f);
        const float a = marks[mode], ca = std::cos(a), sa = std::sin(a);
        c.beginPath();
        c.moveTo(kx + ca * (kr + 4.f), ky + sa * (kr + 4.f));
        c.lineTo(kx - sa * 8.f - ca * 10.f, ky + ca * 8.f - sa * 10.f);
        c.lineTo(kx + sa * 8.f - ca * 10.f, ky - ca * 8.f - sa * 10.f);
        c.closePath();
        c.fill(t.neutral);
    }

    // The record lamp and the speed toggle.
    if (v.recording) glow(c, 846.f, 164.f, 4.f, 24.f, t.record.alpha(0.55f));
    c.fillCircle(846.f, 164.f, 8.f, v.recording ? t.record : t.body);
    c.beginPath();
    c.circle(846.f, 164.f, 8.f);
    c.roundedRect(886.f, 150.f, 18.f, 28.f, 6.f);
    c.moveTo(895.f, 164.f);
    c.lineTo(901.f, 151.f);
    c.stroke(dimLine, stroke::kHair * 1.4f);

    c.restore();
}

}  // namespace nr
