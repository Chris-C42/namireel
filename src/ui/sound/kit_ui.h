// SPDX-License-Identifier: GPL-3.0-or-later
// The host's side of the samplers (wave 6): the sample kit's pads (nami.flotsam, model/kit.h),
// and the sample a Drift sound is pinned to by name. The SOUND room, the NOTES room's pad rows,
// and the app all go through here, so the rules live in one place.
//
// The kit's pad cells (Flotsam's pages "pad" and "lo-fi") show the pad the pages are on, the one
// last hit or picked with the blue cell. Its values live in the kit (ModuleState::kit); the
// parameters at those cells hold a copy of the shown pad's values (mirror()), so a patch, the
// scene, and anything else that reads parameters see the pad being edited.
#pragma once

#include <string>

#include "engines/inst/sample_library.h"
#include "model/project.h"

namespace nr {
namespace kitui {

bool isKit(const ModuleState& ms);
// An instrument that plays one sample across the keys, by name and slot: Drift, or Silt. (What
// follows says Drift; Silt keeps its sample exactly as Drift does.)
bool isSampler(const ModuleState& ms);

// The kit's pad cell (a Flotsam parameter index) that shows a kit value (KitValue), and back
// (-1 when the cell shows none).
int cellOfValue(int kitValue);
int valueOfCell(int index);

// The sound's kit, or the default kit when it has none (defaultKit()).
KitState kitOf(const ModuleState& ms);
// The same without a copy: the sound's own, or the default kit kept for drawing (rebuilt when
// the library changes). UI thread only; valid until the library or the sound changes.
const KitState& kitRef(const ModuleState& ms);
// The pad the kit's pages show, 0..15.
int shownPad(const ModuleState& ms);
// Puts `kit` into the module (a new shared copy) and mirrors the shown pad into the pad cells.
void putKit(ModuleState& ms, const KitState& kit);
// Shows another pad: the blue cell, and the pad cells' copy of its values.
void showPad(ModuleState& ms, int pad);
// The kit pages' copy of the shown pad's values, brought up to date.
void mirror(ModuleState& ms);

// The kit a Flotsam sound without one plays: the first kit folder in the library, or failing
// that its first sixteen samples (the instrument plays the same, Flotsam::defaultSamples).
KitState defaultKit();
// True when the model's pad defaults and the instrument's agree (a check for the tests).
bool sameDefaults();
// The pads of a kit folder (the library's kits()[k]): its samples in name order on pads 1, 2,
// ..., each whole and at the defaults; pads past its last sample are silent.
KitState kitFromFolder(int folder);
// `kit` with library sample `sample` cut into `slices` (8 or 16) even slices across pads 1 to
// `slices`, each at the defaults; the pads after them are kept.
KitState chopped(const KitState& kit, const std::string& sample, int slices);
// `kit` with `sample` on one pad, whole, keeping the pad's pitch, level, and pan.
KitState withSample(const KitState& kit, int pad, const std::string& sample);
// The folder the kit came from (an index into the library's kits()), or -1.
int kitFolderOf(const KitState& kit);

// What a pad is called in the NOTES room's rows and on the pad page: the sample's short name
// ("kick"), "slice 3" for a slice of a chopped sample, or "" for a silent pad.
std::string padLabel(const ModuleState& ms, int pad);

// ---- Drift ----

// The library index of the sample a Drift sound plays now: the sample it names when the library
// has it, else the slot's. -1 when it plays nothing (an empty slot, or a named sample the library
// lacks: see driftMissing()).
int driftSample(const ModuleState& ms);
// The name of a sample the sound names that this device does not have, or "".
std::string driftMissing(const ModuleState& ms);
// Pins the sound to library sample `index`: the slot control goes to that slot (the last one,
// 32, for samples past it) and the name is kept with the sound.
void pinDrift(ModuleState& ms, int index);
// Pins a sound that names no sample to the one its slot plays now, so it keeps it when the
// library's order changes. Changes nothing audible. False when there was nothing to do.
bool pinDriftToSlot(ModuleState& ms);

// ---- names (wave 7) ----

// Brings the sample names a sound keeps (Drift's, a kit's pads, a chop's source) up to the
// names the samples have now, through the library's rename records. True when one changed.
bool currentNames(ModuleState& ms);
// True when the sound plays library sample `index`: Drift's sample, or any of a kit's pads
// (the default kit's, for a kit sound without pads of its own).
bool uses(const ModuleState& ms, int index);

// The name of a sample as a person reads it ("01-tine" -> "tine").
inline const char* shortName(const std::string& name) { return sampleShortName(name.c_str()); }

}  // namespace kitui
}  // namespace nr
