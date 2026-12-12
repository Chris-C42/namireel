// SPDX-License-Identifier: GPL-3.0-or-later
// Scenes: the illustrations. A scene is a pure drawing function of a module's parameters and
// live signal, so it can be rendered in a screenshot test with no app around it.
//
// Rules for a scene (DESIGN.md section 8):
// - Each control colour drives one moving element, and nothing else uses that colour.
// - It shows the real signal: read `params` (already modulated) and `live`, not a canned loop.
// - No words. Names and values are the parameter band's job.
// - Stay inside `area`.
#pragma once

#include "engines/module.h"
#include "gfx/canvas.h"
#include "ui/theme.h"

namespace nr {

struct SceneInput {
    Rect area;                       // where to draw; normally layout::kScene
    const ModuleInfo* info = nullptr;
    const float* params = nullptr;   // kParamsPerModule normalised values, after modulation; never null
    const LiveState* live = nullptr; // never null; all zeros when nothing is sounding
    int page = 0;                    // which of the module's pages is showing
    bool altRow = false;             // the R2 row is showing
    int touched = -1;                // colour being moved right now (0..3), or -1
    double time = 0.0;               // seconds since the app started
    float dt = 1.f / 60.f;
    double beat = 0.0;               // quarter notes since the tape's start
    bool playing = false;
};

using SceneFn = void (*)(Canvas&, const SceneInput&);

// Scenes are registered under a module id ("nami.tide"). A page-specific scene can be
// registered as "<id>#<page>" (for example "nami.tide#1" for its amp page) and wins over
// the module's own scene on that page.
void registerScene(const char* key, SceneFn fn);
SceneFn findScene(const char* moduleId, int page);   // nullptr when none is registered

// Draws the module's scene, or the generic one (four dials and a scope) when it has none.
void drawScene(Canvas& canvas, const char* moduleId, const SceneInput& in);
void drawGenericScene(Canvas& canvas, const SceneInput& in);

// The tape machine in the TAPE room.
struct TapeMachineView {
    Rect area;
    const char* machineId = "";
    double positionFrames = 0.0;     // tape position
    double lengthFrames = 1.0;       // whole tape
    float rate = 0.f;                // effective signed tape rate right now, wobble included; 0 = stopped
    bool playing = false;
    bool recording = false;
    float level[2] = {0.f, 0.f};     // master peaks, 0..1
    double time = 0.0;
    float dt = 1.f / 60.f;
};

using TapeMachineFn = void (*)(Canvas&, const TapeMachineView&);
void registerTapeMachine(const char* machineId, TapeMachineFn fn);
// Draws the machine's own drawing, or plain reels when it has none.
void drawTapeMachine(Canvas& canvas, const TapeMachineView& view);

// Registers every scene built into the app. Defined in ui/scenes/builtin.cpp.
void registerBuiltinScenes();

}  // namespace nr
