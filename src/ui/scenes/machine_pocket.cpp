// SPDX-License-Identifier: GPL-3.0-or-later
// nami.pocket: a cassette multitracker. A cassette in its well, with the two hubs and their
// tape packs turning behind the window; LED ladders for the master level, the record lamp,
// transport keys, and four trim knobs. It is a smaller machine than the studio deck and a
// little loose: the shell rocks and the tape flutters as it runs (from the position, so it is
// still when the tape is), and the hubs sit slightly off centre.
#include <cmath>

#include "ui/scene.h"
#include "ui/scenes/scene_util.h"

namespace nr {

namespace {

using namespace scenes;

const float kBoxW = 1024.f, kBoxH = 210.f;
const float kCasX = 336.f, kCasY = 105.f;   // cassette centre
const float kHub = 12.f, kFull = 38.f;
const float kHubDX = 40.f, kHubY = -13.f;   // hub centres relative to the cassette centre
const double kTapeUnitsPerSec = 95.0;

void drawHub(Canvas& c, float cx, float cy, float angle) {
    const Theme& t = theme();
    // Slightly eccentric, as cheap hubs are.
    const float ex = cx + 0.9f * std::cos(angle), ey = cy + 0.9f * std::sin(angle);
    c.fillCircle(ex, ey, kHub, t.panel);
    c.strokeCircle(ex, ey, kHub, t.neutral, stroke::kLine);
    c.beginPath();
    for (int i = 0; i < 6; ++i) {
        const float a = angle + float(i) * (kTau / 6.f);
        c.moveTo(ex + std::cos(a) * 5.f, ey + std::sin(a) * 5.f);
        c.lineTo(ex + std::cos(a) * (kHub - 1.5f), ey + std::sin(a) * (kHub - 1.5f));
    }
    c.stroke(t.neutral, stroke::kHair * 1.6f);
}

}  // namespace

void drawPocketMachine(Canvas& c, const TapeMachineView& v) {
    const Theme& t = theme();
    c.save();
    fitBox(c, v.area, kBoxW, kBoxH);

    // The machine's body: narrower than the studio deck.
    c.fillRoundedRect(172.f, 6.f, 680.f, 198.f, 24.f, t.panel);
    c.strokeRoundedRect(172.f, 6.f, 680.f, 198.f, 24.f, t.body, stroke::kHair * 1.4f);
    c.fillRoundedRect(186.f, 12.f, 300.f, 186.f, 14.f, t.background);
    c.strokeRoundedRect(186.f, 12.f, 300.f, 186.f, 14.f, t.body, stroke::kHair);

    const ReelPair rp = reelPair(v.positionFrames, v.lengthFrames, kHub, kFull, kTapeUnitsPerSec);

    // Wow and flutter, as a phase of the tape position: still when the tape is still.
    const float sec = float(std::fmod(v.positionFrames / double(kSampleRate), 1000.0));
    const float moving = sat(std::fabs(v.rate) * 3.f);
    const float tilt = moving * (0.007f * std::sin(sec * kTau * 0.55f) + 0.003f * std::sin(sec * kTau * 3.3f));
    const float bob = moving * 1.2f * std::sin(sec * kTau * 1.1f);

    // The cassette.
    c.save();
    c.translate(kCasX, kCasY + bob);
    c.rotate(tilt);
    c.fillRoundedRect(-140.f, -86.f, 280.f, 172.f, 10.f, mix(t.panel, t.body, 0.5f));
    c.strokeRoundedRect(-140.f, -86.f, 280.f, 172.f, 10.f, t.neutral, stroke::kLine);
    // Label with two blank lines to write on.
    c.fillRoundedRect(-124.f, -76.f, 248.f, 104.f, 8.f, mix(t.panel, t.neutral, 0.12f));
    c.strokeRoundedRect(-124.f, -76.f, 248.f, 104.f, 8.f, t.body, stroke::kHair);
    c.line(-108.f, -60.f, 108.f, -60.f, t.body, stroke::kHair);
    c.line(-108.f, -48.f, 40.f, -48.f, t.body, stroke::kHair);
    // Window, with the packs behind it.
    // Clear plastic, with the dark tape packs behind it.
    c.fillRoundedRect(-80.f, -38.f, 160.f, 50.f, 10.f, mix(t.panel, t.neutral, 0.17f));
    c.save();
    c.clip(-80.f, -38.f, 160.f, 50.f);
    const float packs[2] = {rp.packL, rp.packR};
    for (int i = 0; i < 2; ++i) {
        const float hx = i == 0 ? -kHubDX : kHubDX;
        c.fillCircle(hx, kHubY, packs[i], mix(t.background, t.body, 0.3f));
        c.strokeCircle(hx, kHubY, packs[i], t.neutral.alpha(0.3f), stroke::kHair);
    }
    c.restore();
    c.strokeRoundedRect(-80.f, -38.f, 160.f, 50.f, 10.f, t.neutral, stroke::kHair * 1.4f);
    drawHub(c, -kHubDX, kHubY, rp.angleL);
    drawHub(c, kHubDX, kHubY, rp.angleR);
    // Screws.
    const float sx[5] = {-126.f, 126.f, -126.f, 126.f, 0.f}, sy[5] = {-72.f, -72.f, 72.f, 72.f, 40.f};
    for (int i = 0; i < 5; ++i) c.strokeCircle(sx[i], sy[i], 3.5f, t.neutral.alpha(0.6f), stroke::kHair);
    // The head opening, and the tape across it.
    c.beginPath();
    c.moveTo(-90.f, 86.f);
    c.lineTo(-70.f, 50.f);
    c.lineTo(70.f, 50.f);
    c.lineTo(90.f, 86.f);
    c.stroke(t.neutral, stroke::kHair * 1.4f);
    c.strokeCircle(-50.f, 66.f, 6.f, t.neutral.alpha(0.6f), stroke::kHair * 1.4f);
    c.strokeCircle(50.f, 66.f, 6.f, t.neutral.alpha(0.6f), stroke::kHair * 1.4f);
    c.fillRoundedRect(-12.f, 60.f, 24.f, 10.f, 2.f, t.body);
    {
        const int n = 21;
        float xy[n * 2];
        for (int i = 0; i < n; ++i) {
            const float x = -86.f + 172.f * float(i) / float(n - 1);
            const float edge = std::sin(kPi * float(i) / float(n - 1));
            xy[i * 2] = x;
            xy[i * 2 + 1] = 81.f + moving * 1.2f * edge * std::sin(x * 0.15f + sec * kTau * 7.f);
        }
        c.polyline(xy, n, mix(t.neutral, t.body, 0.3f), stroke::kLine);
    }
    c.restore();

    // Level ladders.
    for (int ch = 0; ch < 2; ++ch) {
        const float y = 30.f + 26.f * float(ch);
        const int lit = int(meterPos(v.level[ch]) * 14.f + 0.5f);
        for (int i = 0; i < 14; ++i) {
            const float x = 516.f + 19.f * float(i);
            if (i < lit) c.fillRoundedRect(x, y, 14.f, 14.f, 3.f, i >= 11 ? t.neutral : mix(t.neutral, t.body, 0.3f));
            else c.strokeRoundedRect(x, y, 14.f, 14.f, 3.f, t.body, stroke::kHair * 1.4f);
        }
    }
    // Record lamp.
    if (v.recording) glow(c, 806.f, 50.f, 4.f, 22.f, t.record.alpha(0.55f));
    c.fillCircle(806.f, 50.f, 8.f, v.recording ? t.record : t.body);
    c.strokeCircle(806.f, 50.f, 8.f, t.neutral.alpha(0.5f), stroke::kHair);

    // Transport keys.
    {
        const bool fwd = v.playing && v.rate > 0.f, back = v.playing && v.rate < 0.f;
        transportKey(c, 516.f, 92.f, 50.f, 38.f, 0, back);
        transportKey(c, 574.f, 92.f, 50.f, 38.f, 1, fwd);
        transportKey(c, 632.f, 92.f, 50.f, 38.f, 2, !v.playing);
        transportKey(c, 690.f, 92.f, 50.f, 38.f, 3, false);
        transportKey(c, 748.f, 92.f, 50.f, 38.f, 4, v.recording);
    }
    // Four trim knobs.
    for (int i = 0; i < 4; ++i) {
        const float x = 541.f + 62.f * float(i), y = 168.f;
        const float a = -kPi * 0.5f + (float(i) - 1.5f) * 0.6f;
        c.fillCircle(x, y, 13.f, mix(t.panel, t.body, 0.5f));
        c.strokeCircle(x, y, 13.f, t.body, stroke::kHair * 1.4f);
        c.line(x, y, x + std::cos(a) * 10.f, y + std::sin(a) * 10.f, t.neutral, stroke::kHair * 1.6f);
    }

    c.restore();
}

}  // namespace nr
