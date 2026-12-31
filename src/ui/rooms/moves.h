// SPDX-License-Identifier: GPL-3.0-or-later
// Moves as the rooms see them (model/automation.h, wave 11): what a parameter is given now by
// something other than the sound, and the parameters a clip's moves can be made for.
#pragma once

#include <vector>

#include "model/automation.h"
#include "ui/rooms/studio.h"

namespace nr {

// A parameter of the focused track's sound that a move can be made for, in the order of the
// SOUND room's pages: the instrument's (its amp among them), the effects', and the sources'.
struct MoveTarget {
    int slot = 0;                       // SoundSlot
    int index = 0;                      // paramIndex()
    const ModuleInfo* info = nullptr;   // the module in the slot
    const ParamInfo* param = nullptr;
    bool selector() const { return param && param->curve == ParamCurve::Stepped; }
};
// Whether a parameter can have moves: it exists, and it is not one the host keeps (a kit's pads).
bool movable(const ModuleInfo* info, int index);
void moveTargets(const Studio& s, int track, std::vector<MoveTarget>& out);
// The module in a slot of a track's sound; nullptr when it is empty or unknown.
const ModuleInfo* moduleIn(const Studio& s, int track, int slot);

// The awake move of a parameter in the clip under the playhead, or nullptr. `clip` (when given)
// receives that clip. The pointer lives as long as the arrangement.
const AutoLane* moveUnderPlayhead(const Studio& s, int track, int slot, int index, ClipHit* clip = nullptr);
// Where the clips have a parameter now: true, with its value, while the tape moves over a clip with
// a move of it (a pattern step's lock on it wins, as in the renderer).
bool clipValue(const Studio& s, int track, int slot, int index, float* value);
// The same, or where a move being recorded holds it.
bool playedValue(const Studio& s, int track, int slot, int index, float* value);
// A slot's values as they are played now: `own` itself when nothing moves them, else `scratch`
// (its parameters and depths alone).
const ModuleState& playedState(const Studio& s, int track, int slot, const ModuleState& own, ModuleState& scratch);
// F1 is recording what the sticks do to this track's sound.
bool takingMoves(const Studio& s, int track);

}  // namespace nr
