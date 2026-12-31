// SPDX-License-Identifier: GPL-3.0-or-later
// Registers every built-in scene and tape-machine drawing.
#include "ui/scene.h"
#include "ui/scenes/amp_scene.h"

namespace nr {

// Defined one per file in this folder.
void drawTideScene(Canvas& canvas, const SceneInput& in);
void drawHalyardScene(Canvas& canvas, const SceneInput& in);
void drawDriftScene(Canvas& canvas, const SceneInput& in);
void drawDriftSampleScene(Canvas& canvas, const SceneInput& in);
void drawShingleScene(Canvas& canvas, const SceneInput& in);
void drawFlotsamScene(Canvas& canvas, const SceneInput& in);
void drawCoveScene(Canvas& canvas, const SceneInput& in);
void drawGrottoScene(Canvas& canvas, const SceneInput& in);
void drawSluiceScene(Canvas& canvas, const SceneInput& in);
void drawSwellScene(Canvas& canvas, const SceneInput& in);
void drawBarnacleScene(Canvas& canvas, const SceneInput& in);
void drawBreakerScene(Canvas& canvas, const SceneInput& in);
void drawSpindriftScene(Canvas& canvas, const SceneInput& in);
void drawEddyScene(Canvas& canvas, const SceneInput& in);
void drawBuoyScene(Canvas& canvas, const SceneInput& in);
void drawGullScene(Canvas& canvas, const SceneInput& in);
void drawWakeScene(Canvas& canvas, const SceneInput& in);
void drawBeaconScene(Canvas& canvas, const SceneInput& in);
void drawArcadeScene(Canvas& canvas, const SceneInput& in);
void drawSiltScene(Canvas& canvas, const SceneInput& in);
void drawTillerScene(Canvas& canvas, const SceneInput& in);
void drawCleanMachine(Canvas& canvas, const TapeMachineView& view);
void drawPocketMachine(Canvas& canvas, const TapeMachineView& view);
void registerMoreTapeMachines();   // machines_more.cpp: the machines after the first two

void registerBuiltinScenes() {
    // Synths: the engine page, then the shared amp page.
    registerScene("nami.tide", drawTideScene);
    registerAmpScene("nami.tide");
    registerScene("nami.halyard", drawHalyardScene);
    registerAmpScene("nami.halyard");
    registerScene("nami.drift", drawDriftScene);
    registerAmpScene("nami.drift");
    registerScene("nami.drift#2", drawDriftSampleScene);   // wave 6: the SAMPLE page
    registerScene("nami.beacon", drawBeaconScene);         // wave 8: ENGINE and TONE, one lighthouse
    registerAmpScene("nami.beacon");
    registerScene("nami.arcade", drawArcadeScene);         // ENGINE and VIBRATO: the arcade on the pier
    registerAmpScene("nami.arcade");
    registerScene("nami.silt", drawSiltScene);             // wave 11: ENGINE and GRAINS, the sea floor by lamplight
    registerAmpScene("nami.silt");
    // Drums: one page of their own.
    registerScene("nami.shingle", drawShingleScene);
    registerScene("nami.flotsam", drawFlotsamScene);   // every page: the strand after the tide
    // Effects.
    registerScene("nami.cove", drawCoveScene);
    registerScene("nami.grotto", drawGrottoScene);
    registerScene("nami.sluice", drawSluiceScene);
    registerScene("nami.swell", drawSwellScene);
    registerScene("nami.barnacle", drawBarnacleScene);
    registerScene("nami.breaker", drawBreakerScene);       // wave 9: the sea wall
    registerScene("nami.spindrift", drawSpindriftScene);   // the kite over the spray
    registerScene("nami.eddy", drawEddyScene);             // wave 12: ECHO and GRAINS, the eddy behind the rock
    // Modulation sources: drawn beside their list on the MOD pages (ui/sound/mod_view.h).
    registerScene("nami.buoy", drawBuoyScene);
    registerScene("nami.gull", drawGullScene);
    registerScene("nami.wake", drawWakeScene);
    registerScene("nami.tiller", drawTillerScene);         // wave 11: stick motion
    // Tape machines.
    registerTapeMachine("nami.clean", drawCleanMachine);
    registerTapeMachine("nami.pocket", drawPocketMachine);
    registerMoreTapeMachines();
}

}  // namespace nr
