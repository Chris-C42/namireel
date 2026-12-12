// SPDX-License-Identifier: GPL-3.0-or-later
// Registers the drawings of the machines added after the first two, one file each in this
// folder (machine_worn.cpp and the rest). Called from registerBuiltinScenes().
#include "ui/scene.h"

namespace nr {

void drawWornMachine(Canvas& canvas, const TapeMachineView& view);
void drawMemoMachine(Canvas& canvas, const TapeMachineView& view);
void drawVideoMachine(Canvas& canvas, const TapeMachineView& view);
void drawTwelveMachine(Canvas& canvas, const TapeMachineView& view);
void drawDiscMachine(Canvas& canvas, const TapeMachineView& view);

void registerMoreTapeMachines() {
    registerTapeMachine("nami.worn", drawWornMachine);
    registerTapeMachine("nami.memo", drawMemoMachine);
    registerTapeMachine("nami.video", drawVideoMachine);
    registerTapeMachine("nami.twelve", drawTwelveMachine);
    registerTapeMachine("nami.disc", drawDiscMachine);
}

}  // namespace nr
