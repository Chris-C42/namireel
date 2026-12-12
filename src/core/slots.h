// SPDX-License-Identifier: GPL-3.0-or-later
// The module slots of a track's sound, numbered the same everywhere: in AutoLane::slot,
// Document::setParam, and AudioEngine::setParam.
//
// A sound has two modulation sources: A in kSlotMod (the slot there always was, so older code
// and files mean A by it) and B in kSlotModB. B can move A's parameters; A cannot move B.
#pragma once

namespace nr {

enum SoundSlot : int { kSlotInstrument = 0, kSlotFx1 = 1, kSlotFx2 = 2, kSlotMod = 3, kSlotModB = 4, kSoundSlots = 5 };

// Which source a depth belongs to (ModuleState::depth is A's, ModuleState::depthB is B's).
enum ModSource : int { kModA = 0, kModB = 1, kModSources = 2 };

}  // namespace nr
