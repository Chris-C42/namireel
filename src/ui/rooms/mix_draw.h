// SPDX-License-Identifier: GPL-3.0-or-later
// The MIX room's pictures, drawn in the scene area (layout::kScene):
//   - the console: eight strips, the two send returns, and the master, on the levels, sends,
//     and out pages;
//   - the EQ's curve and the compressor's curve and envelope, on the eq and comp pages;
//   - over a bus's effect scene, the bus's own meter; an empty bus's socket; the pick list.
//
// Colour means control: a mark is in a control colour only when that colour moves it on the
// page showing. Strokes of one colour and width go out as one path, so the console costs about
// as many draw calls as the old eight strips did.
#pragma once

#include <string>

#include "gfx/canvas.h"
#include "ui/rooms/mix_pages.h"

namespace nr {
namespace mixui {

void drawConsole(Canvas& c, const Studio& s, const MixPage& page, int touched);

// The EQ's response, worked out again only when its settings change.
struct EqCurve {
    static constexpr int kPoints = 96;
    float key[4] = {-1.f, -1.f, -1.f, -1.f};   // the eq values it was made for
    float db[kPoints] = {};
};
void drawEqView(Canvas& c, const Studio& s, int touched, EqCurve& curve);
void drawCompView(Canvas& c, const Studio& s, int touched);

// A bus page: the bus's return meter and its return level, at the right edge.
void drawBusMeter(Canvas& c, const Studio& s, int bus);
void drawEmptyBus(Canvas& c, int bus);

struct PickList {
    const char* title = "";
    const ModuleInfo* const* choices = nullptr;   // nullptr entries: the empty bus
    int count = 0;
    int current = -1;
    float alpha = 1.f;
};
void drawPickList(Canvas& c, const PickList& v);

// The caption at the top left: "mix", a title, the page's name, and a mark per page, with a
// gap between sections.
void drawCaption(Canvas& c, const std::string& title, const std::string& pageName, const MixPage* pages, int count,
                 int page);

}  // namespace mixui
}  // namespace nr
