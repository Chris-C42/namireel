// SPDX-License-Identifier: GPL-3.0-or-later
// nami.memo: a pocket voice recorder, lying on its side. A round speaker grille whose holes
// breathe out with the level, a cassette door with a window onto a microcassette (two small
// hubs close together, shaken by the heavy wobble while the tape runs), the four-way slide
// switch that every dictaphone has (rewind, stop, play, cue), the record button, and a level
// light. Machines use no control colours: neutral, body, panel, and the record lamp.
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kBoxW = 1024.f, kBoxH = 210.f;
const float kGrilleX = 352.f, kGrilleY = 105.f;
const float kWinX = 448.f, kWinY = 50.f, kWinW = 180.f, kWinH = 78.f;   // the cassette window
const float kHub = 7.f, kFull = 25.f, kHubDX = 30.f;
const double kTapeUnitsPerSec = 40.0;    // the tape crawls: 2.4 cm/s at most
const float kSwitchX = 694.f, kSwitchTop = 40.f, kSwitchH = 130.f;
const float kDetent[4] = {54.f, 86.f, 118.f, 150.f};   // rewind, stop, play, cue

}  // namespace

void drawMemoMachine(Canvas& c, const TapeMachineView& v) {
    const Theme& t = theme();
    c.save();
    fitBox(c, v.area, kBoxW, kBoxH);

    const Color dimLine = shade(t.neutral, 0.55f);
    const float level = v.level[0] > v.level[1] ? v.level[0] : v.level[1];
    const float loud = meterPos(level);

    // The body: a smooth pebble of a thing.
    c.fillRoundedRect(262.f, 14.f, 500.f, 182.f, 52.f, mix(t.panel, t.body, 0.35f));
    c.strokeRoundedRect(262.f, 14.f, 500.f, 182.f, 52.f, t.neutral, stroke::kLine);
    c.fillRoundedRect(432.f, 34.f, 212.f, 140.f, 14.f, mix(t.panel, t.body, 0.15f));

    // Structure that never moves, in one stroke: the inner edge, the grille's ring, the cassette
    // door and its label lines, the switch's slot and its detents, and the wrist strap's loop.
    c.beginPath();
    c.roundedRect(272.f, 24.f, 480.f, 162.f, 44.f);
    c.circle(kGrilleX, kGrilleY, 62.f);
    c.roundedRect(432.f, 34.f, 212.f, 140.f, 14.f);
    c.moveTo(462.f, 146.f);
    c.lineTo(614.f, 146.f);
    c.moveTo(462.f, 158.f);
    c.lineTo(560.f, 158.f);
    c.roundedRect(kSwitchX - 11.f, kSwitchTop, 22.f, kSwitchH, 11.f);
    for (float y : kDetent) {
        c.moveTo(kSwitchX - 24.f, y);
        c.lineTo(kSwitchX - 17.f, y);
    }
    c.roundedRect(236.f, 34.f, 34.f, 28.f, 10.f);
    c.stroke(dimLine, stroke::kHair * 1.6f);

    // The speaker grille: rings of holes that swell a little with the sound, and the
    // microphone's three holes at the far end.
    {
        const float swell = 1.f + 0.06f * loud;
        c.beginPath();
        addDot(c, kGrilleX, kGrilleY);
        const int counts[4] = {6, 12, 18, 24};
        for (int ring = 0; ring < 4; ++ring) {
            const float r = 13.f * float(ring + 1) * swell;
            for (int k = 0; k < counts[ring]; ++k) {
                const float a = kTau * (float(k) + 0.5f * float(ring & 1)) / float(counts[ring]);
                addDot(c, kGrilleX + std::cos(a) * r, kGrilleY + std::sin(a) * r);
            }
        }
        for (int k = 0; k < 3; ++k) addDot(c, 742.f, 92.f + 13.f * float(k));
        c.stroke(shade(t.neutral, 0.75f), 5.5f);
    }

    // The window in the cassette door.
    c.fillRoundedRect(kWinX, kWinY, kWinW, kWinH, 10.f, mix(t.panel, t.neutral, 0.14f));

    // The microcassette behind it, shaken by the wow and flutter: a phase of the tape position,
    // so it is still when the tape is.
    const ReelPair rp = reelPair(v.positionFrames, v.lengthFrames, kHub, kFull, kTapeUnitsPerSec);
    const float sec = float(std::fmod(v.positionFrames / double(kSampleRate), 1000.0));
    const float moving = sat(std::fabs(v.rate) * 3.f);
    const float tilt = moving * (0.02f * std::sin(sec * kTau * 1.2f) + 0.008f * std::sin(sec * kTau * 10.5f));
    const float bob = moving * 1.6f * std::sin(sec * kTau * 2.4f);
    {
        const float cx = kWinX + kWinW * 0.5f, cy = kWinY + kWinH * 0.5f - 2.f;
        c.save();
        c.clip(kWinX, kWinY, kWinW, kWinH);
        c.translate(cx, cy + bob);
        c.rotate(tilt);
        const float packs[2] = {rp.packL, rp.packR}, angles[2] = {rp.angleL, rp.angleR};
        for (int i = 0; i < 2; ++i) c.fillCircle(i == 0 ? -kHubDX : kHubDX, 0.f, packs[i], mix(t.background, t.body, 0.35f));
        c.beginPath();
        // The shell's edges, and the tape from one pack along the front edge to the other.
        c.roundedRect(-80.f, -30.f, 160.f, 70.f, 6.f);
        c.moveTo(-kHubDX - rp.packL * 0.707f, rp.packL * 0.707f);
        c.lineTo(-62.f, 30.f);
        c.lineTo(62.f, 30.f);
        c.lineTo(kHubDX + rp.packR * 0.707f, rp.packR * 0.707f);
        for (int i = 0; i < 2; ++i) c.circle(i == 0 ? -kHubDX : kHubDX, 0.f, packs[i]);
        c.stroke(shade(t.neutral, 0.4f), stroke::kHair * 1.4f);
        for (int i = 0; i < 2; ++i) c.fillCircle(i == 0 ? -kHubDX : kHubDX, 0.f, kHub, t.panel);
        // Small hubs with six teeth each, slightly out of true.
        c.beginPath();
        for (int i = 0; i < 2; ++i) {
            const float hx = (i == 0 ? -kHubDX : kHubDX) + 0.8f * std::cos(angles[i]);
            const float hy = 0.8f * std::sin(angles[i]);
            c.circle(hx, hy, kHub);
            for (int k = 0; k < 6; ++k) {
                const float a = angles[i] + float(k) * (kTau / 6.f);
                c.moveTo(hx + std::cos(a) * 2.5f, hy + std::sin(a) * 2.5f);
                c.lineTo(hx + std::cos(a) * (kHub - 1.f), hy + std::sin(a) * (kHub - 1.f));
            }
        }
        c.stroke(t.neutral, stroke::kHair * 1.6f);
        c.restore();
    }
    c.strokeRoundedRect(kWinX, kWinY, kWinW, kWinH, 10.f, t.neutral, stroke::kHair * 1.6f);

    // The slide switch: up to rewind, then stop, play, and cue.
    {
        int mode = 1;
        if (v.playing && v.rate < 0.f) mode = 0;
        else if (v.playing && v.rate > 1.3f) mode = 3;
        else if (v.playing) mode = 2;
        const float y = kDetent[mode];
        c.fillRoundedRect(kSwitchX - 16.f, y - 11.f, 32.f, 22.f, 6.f, mix(t.neutral, t.panel, 0.2f));
        c.beginPath();
        for (int k = -1; k <= 1; ++k) {
            c.moveTo(kSwitchX - 8.f, y + 5.f * float(k));
            c.lineTo(kSwitchX + 8.f, y + 5.f * float(k));
        }
        c.stroke(mix(t.panel, t.body, 0.5f), stroke::kHair * 1.4f);
    }

    // The record button and the level light.
    if (v.recording) glow(c, 738.f, 58.f, 4.f, 24.f, t.record.alpha(0.55f));
    c.fillCircle(738.f, 58.f, 10.f, v.recording ? t.record : t.body);
    c.strokeCircle(738.f, 58.f, 10.f, t.neutral, stroke::kHair * 1.6f);
    c.fillCircle(738.f, 140.f, 6.f, mix(t.body, t.neutral, loud));
    c.strokeCircle(738.f, 140.f, 6.f, dimLine, stroke::kHair * 1.4f);

    c.restore();
}

}  // namespace nr
