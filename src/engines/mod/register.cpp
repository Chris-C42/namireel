// SPDX-License-Identifier: GPL-3.0-or-later
// Registers the modulation sources in this folder. Called from registerBuiltinModules(). The
// order here is the order of the MOD page's pick list.
#include "engines/mod/buoy.h"
#include "engines/mod/gull.h"
#include "engines/mod/tiller.h"
#include "engines/mod/wake.h"
#include "engines/registry.h"

namespace nr {

void registerModulators(ModuleRegistry& registry) {
    registry.addModulator(&Buoy::moduleInfo(), []() -> Modulator* { return new Buoy(); });
    registry.addModulator(&Gull::moduleInfo(), []() -> Modulator* { return new Gull(); });
    registry.addModulator(&Wake::moduleInfo(), []() -> Modulator* { return new Wake(); });
    registry.addModulator(&Tiller::moduleInfo(), []() -> Modulator* { return new Tiller(); });   // wave 11
}

}  // namespace nr
