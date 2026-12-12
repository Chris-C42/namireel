// SPDX-License-Identifier: GPL-3.0-or-later
// The AMP page every synth shares (engines/poly_synth.h, kAmpPage): attack, decay, sustain,
// release; R2 row: play mode, glide, velocity, volume. One drawing for all of them.
#pragma once

#include "ui/scene.h"

namespace nr {

// Draws the amp envelope as a harbour breakwater in profile. Reads the page shown in
// in.page, so it works wherever a synth puts its amp page.
void drawAmpScene(Canvas& canvas, const SceneInput& in);

// Registers drawAmpScene as "<synthId>#<page>" (synths keep their amp page on page 1).
void registerAmpScene(const char* synthId, int page = 1);

}  // namespace nr
