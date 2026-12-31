// SPDX-License-Identifier: GPL-3.0-or-later
// Registers the instruments in this folder. Called from registerBuiltinModules().
#include "engines/inst/arcade.h"
#include "engines/inst/beacon.h"
#include "engines/inst/drift.h"
#include "engines/inst/flotsam.h"
#include "engines/inst/halyard.h"
#include "engines/inst/shingle.h"
#include "engines/inst/silt.h"
#include "engines/registry.h"

namespace nr {

void registerMoreInstruments(ModuleRegistry& registry) {
    registry.addInstrument(&Halyard::moduleInfo(), []() -> Instrument* { return new Halyard(); });
    registry.addInstrument(&Drift::moduleInfo(), []() -> Instrument* { return new Drift(); });
    registry.addInstrument(&Shingle::moduleInfo(), []() -> Instrument* { return new Shingle(); });
    // Wave 6: the sample kit, after Shingle so the drum list keeps its order.
    registry.addInstrument(&Flotsam::moduleInfo(), []() -> Instrument* { return new Flotsam(); });
    // Wave 8: FM and the chip voices. The synth list comes in registration order, so they
    // follow Drift; the drum list is unchanged.
    registry.addInstrument(&Beacon::moduleInfo(), []() -> Instrument* { return new Beacon(); });
    registry.addInstrument(&Arcade::moduleInfo(), []() -> Instrument* { return new Arcade(); });
    // Wave 11: grains, last of the synths for the same reason.
    registry.addInstrument(&Silt::moduleInfo(), []() -> Instrument* { return new Silt(); });
}

}  // namespace nr
