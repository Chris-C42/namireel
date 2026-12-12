// SPDX-License-Identifier: GPL-3.0-or-later
// The SOUND room's view of modulation: what a track's two sources are doing now, the values
// they give the instrument and effects (for scenes and dials), the range a parameter sweeps
// (for the parameter band's marks), the MOD pages (each source's picture beside the list of
// what it moves), and the banner shown while depths are set.
//
// The audio thread publishes only each source's latest output (LiveView::modValue and
// modValueB); everything else here is worked out from the document with the same sums the
// renderer uses (engines/module.h's modulatedValue(), audio/modulation.h's modulatedValue2()),
// so what is drawn is what the modules were told.
#pragma once

#include "core/slots.h"
#include "engines/module.h"
#include "gfx/canvas.h"
#include "model/project.h"
#include "ui/rooms/studio.h"
#include "ui/theme.h"

namespace nr {
namespace soundui {

// One of a track's modulation sources as the UI sees it.
struct ModNow {
    const ModuleInfo* info = nullptr;   // the source; nullptr when the slot is empty, switched off, or unknown
    float value = 0.f;                   // its latest output
    float lo = -1.f, hi = 1.f;           // its range: -1..1, or 0..1 for a unipolar source
    bool active() const { return info != nullptr; }
};
// Source A (kModA) or B (kModB) of a track.
ModNow modNow(const Studio& s, int track, int source = kModA);

// True when the parameter can carry a depth: it exists and is continuous.
bool modulatable(const ParamInfo* p);

// The values a slot's module is given now: its own, moved by the sources wherever the sound
// gives a depth. `out` gets kParamsPerModule values. Without a source, a copy of its own.
// For source A's own slot pass an inactive `a`: only B moves A.
void modulatedParams(const ModuleState& ms, const ModuleInfo* info, const ModNow& a, const ModNow& b, float* out);
// One source only (A).
void modulatedParams(const ModuleState& ms, const ModuleInfo* info, const ModNow& mod, float* out);

// The range a parameter is swept over by both sources together, and where it is now (all
// 0..1), and how far each source alone would sweep it from its own value.
struct Sweep {
    bool on = false;            // something moves it
    float lo = 0.f, hi = 0.f, now = 0.f;
    bool a = false, b = false;  // A moves it; B moves it
    float aLo = 0.f, aHi = 0.f, bLo = 0.f, bHi = 0.f;
};
Sweep sweepOf(const ModuleState& ms, const ParamInfo* p, int index, const ModNow& a, const ModNow& b);
// One source only (A): false when it is not modulated (no source, no depth, or a selector).
bool sweepOf(const ModuleState& ms, const ParamInfo* p, int index, const ModNow& mod, float* lo, float* hi,
             float* now);

// "+40 %", "-5 %", "0 %": a depth as the parameter band shows it.
void depthText(float depth, char* buf, int bufSize);

// ---- the MOD pages ----

// One parameter a source moves, for the list beside its picture.
struct ModTargetLine {
    const char* slot = "";     // "instrument", "fx 1", "fx 2", or "source a"
    const char* module = "";   // the module's name ("Tide")
    const char* param = "";    // the parameter's name ("cutoff")
    float depth = 0.f;
};

// Where the source's picture goes on a MOD page, and where its list goes.
constexpr Rect kModSceneArea(0.f, 48.f, 704.f, 512.f);
constexpr Rect kModListArea(704.f, 48.f, 320.f, 512.f);

struct ModList {
    int source = kModA;                 // whose list it is
    bool sourceEmpty = false;           // the slot has no source yet
    const ModTargetLine* targets = nullptr;
    int count = 0;
    bool banner = false;                // the depth banner covers the foot of the scene band
};
// The list of what the source moves, with each one's slot and depth; "and N more" when it is
// longer than fits. With nothing in it, how to give it something.
void drawModList(Canvas& c, const ModList& v);

// The banner across the foot of the scene while depths are set: which source, how to leave.
struct DepthBanner {
    int source = kModA;             // whose depths the sticks and the D-pad set now
    const char* name = nullptr;     // that source's name; nullptr when its slot is empty
    bool latched = false;           // depth mode stays on until the same click is tapped again
    bool onSourceA = false;         // the page is source A's: these are how far B moves A
    float value = 0.f, lo = -1.f, hi = 1.f;
};
void drawDepthBanner(Canvas& c, const DepthBanner& v);

}  // namespace soundui
}  // namespace nr
