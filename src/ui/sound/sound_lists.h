// SPDX-License-Identifier: GPL-3.0-or-later
// The SOUND room's pop-up lists, drawn over the scene (layout::kScene) and never over the
// parameter band or the hint bar:
//   - the pick list: the modules that can go in the page's slot, while Select is held;
//   - the sample list: Drift's samples while its SAMPLE cell is being changed.
// Pure drawing from plain structs, so a test can draw them without the app.
#pragma once

#include "engines/module.h"
#include "gfx/canvas.h"

namespace nr {
namespace soundui {

// The choices are drawn upwards, the first at the bottom, because Select + D-pad up steps to
// the next one: the highlight moves the way the thumb pushes.
struct PickList {
    const char* title = "";                      // "instrument", "fx 1"
    const ModuleInfo* const* choices = nullptr;  // nullptr: the empty slot
    int count = 0;
    int current = -1;                            // the slot's module, or -1 (a missing one)
    int divider = -1;                            // a hairline between this choice and the one before (the drums)
    const char* patch = "";                      // the track's patch, "" when it has none
    float alpha = 1.f;                           // fades in
    const char* empty = "Nothing here. The sound passes straight on.";   // the empty choice's line
};
void drawPickList(Canvas& c, const PickList& v);

// The library's samples, any number of them (wave 6: every sample, not the first 32), the
// highlighted one with its outline beside the list. Wave 7: the highlight is the sample being
// chosen, which the sound takes only when A chooses it; the sound's own is marked with a dot.
struct SampleList {
    const int* rows = nullptr; // the library indices listed, in order (gone samples are not);
    int rowCount = 0;          // the "record" row comes after them
    int current = -1;          // the highlighted sample's library index, or -1
    int own = -1;              // the sound's own sample, or -1
    const char* missing = "";  // the name of a sample the sound names that is not here, or ""
    const char* title = "samples";
    bool record = false;       // the row past the last sample, "record", is highlighted
    bool choosing = false;     // the highlight is not the sound's own yet
    float hearing = -1.f;      // how far the highlighted sample has been heard, 0..1; < 0 when it is not
    float alpha = 1.f;
    int hue = 0;               // the colour of the cell that moves it
};
// Reads the samples from sampleLibrary().
void drawSampleList(Canvas& c, const SampleList& v);

// The kit folders in the library (Flotsam's kit cell), the selected one highlighted, with the
// samples it puts on the pads beside the list.
struct KitList {
    int current = -1;          // index into sampleLibrary().kits(), or -1 (pads filled by hand)
    float alpha = 1.f;
};
void drawKitList(Canvas& c, const KitList& v);

// "01-tine" -> "tine", "dusty/03-hat" -> "hat": the kit folder and the ordering number at the
// front of a file name are not part of the name a person reads. Returns a pointer into `name`
// (nothing is copied).
const char* sampleDisplayName(const char* name);

}  // namespace soundui
}  // namespace nr
