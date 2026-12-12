// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/help/guide_card.h"

#include "ui/help/gull.h"
#include "ui/help/links.h"
#include "ui/kit/draw.h"
#include "ui/theme.h"

namespace nr {

namespace {

constexpr float kModule = 8.f;   // pixels a module: a version 3 code is 296 pixels with its margin

}  // namespace

void GuideCard::open() {
    open_ = true;
    if (!code_.ok()) encodeQr(links::guide(links::kHomePage), &code_);
    address_ = links::readable(links::guide(links::kHomePage));
    if (address_.empty()) address_ = "not in this build";
}

GuideCard::Did GuideCard::button(Btn b, bool down) {
    if (!open_ || !down) return Did::Nothing;
    if (b == Btn::B) {
        close();
        return Did::Back;
    }
    if (b == Btn::A) return Did::Welcome;
    return Did::Nothing;
}

void GuideCard::draw(Canvas& c) const {
    if (!open_) return;
    const Theme& t = theme();
    const Rect scene = layout::kScene;
    c.fillRect(scene.x, scene.y, scene.w, scene.h, t.background.alpha(0.86f));

    const float w = 920.f, h = 452.f;
    const float x = scene.cx() - w * 0.5f, y = scene.cy() - h * 0.5f;
    c.fillRoundedRect(x, y, w, h, 14.f, t.panel);
    c.strokeRoundedRect(x + 0.75f, y + 0.75f, w - 1.5f, h - 1.5f, 14.f, t.body, stroke::kHair);

    // The code on the left, as large as the card allows.
    float textX = x + 40.f;
    if (code_.ok()) {
        const float side = qrSide(code_, kModule);
        drawQr(c, code_, x + 40.f, y + (h - side) * 0.5f, kModule);
        textX = x + 40.f + side + 44.f;
    }
    const float right = x + w - 40.f, tw = right - textX;

    kit::caps(c, textX, y + 64.f, "the guide", 14.f, kit::dim());
    kit::fitText(c, textX, y + 112.f, address_, Font::Light, 34.f, tw, t.neutral);
    c.line(textX, y + 138.f, right, y + 138.f, t.body, stroke::kHair, Cap::Butt);
    const char* lines[3] = {"A first song in twelve steps, every button", "drawn room by room, and answers to",
                            "\"how do I...\". Point a phone's camera here."};
    float ly = y + 182.f;
    for (const char* l : lines) {
        kit::fitText(c, textX, ly, l, Font::Regular, 22.f, tw, t.neutral);
        ly += 32.f;
    }

    // The welcome again: a row, as the sheet's are, with the gull beside it.
    const float ry = y + h - 98.f;
    c.fillRoundedRect(textX - 14.f, ry, right - textX + 14.f, 56.f, 10.f, kit::raised());
    drawGull(c, "head", textX - 4.f, ry + 6.f, 44.f, 0.8f);
    c.text(textX + 52.f, ry + 36.f, "the welcome again", Font::Regular, 23.f, t.neutral);
    kit::keyCap(c, right - 34.f, ry + 28.f, "A", false);
}

void GuideCard::hints(std::vector<kit::Hint>& out) const {
    if (!open_) return;
    out.push_back(kit::capHint("A", "the welcome"));
    out.push_back(kit::capHint("B", "back"));
}

}  // namespace nr
