// SPDX-License-Identifier: GPL-3.0-or-later
// The state an instrument keeps besides its parameters (engines/module.h, ModuleData), made
// from a sound's module slot when a snapshot is made: a sample kit's pads (nami.flotsam) with
// their samples resolved from the names in the sound, and the sample a Drift sound is pinned to
// by name (nami.drift, nami.silt). Control thread only (it reads the sample library by name).
// A modulation source's the same way: Tiller's recorded gesture.
#pragma once

#include <memory>

#include "engines/module.h"
#include "model/project.h"

namespace nr {

// Null for modules that keep nothing besides their parameters, and for a Drift or Silt sound that
// names no sample.
std::shared_ptr<const ModuleData> instrumentData(const ModuleState& state);
// The same for a modulation source: null for all but a Tiller with a gesture.
std::shared_ptr<const ModuleData> modulatorData(const ModuleState& state);

}  // namespace nr
