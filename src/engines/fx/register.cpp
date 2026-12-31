// SPDX-License-Identifier: GPL-3.0-or-later
// Registers the effects in this folder. Called from registerBuiltinModules().
#include "engines/fx/barnacle.h"
#include "engines/fx/breaker.h"
#include "engines/fx/eddy.h"
#include "engines/fx/grotto.h"
#include "engines/fx/sluice.h"
#include "engines/fx/spindrift.h"
#include "engines/fx/swell.h"
#include "engines/registry.h"

namespace nr {

void registerMoreEffects(ModuleRegistry& registry) {
    registry.addEffect(&Grotto::moduleInfo(), []() -> Effect* { return new Grotto(); });
    registry.addEffect(&Sluice::moduleInfo(), []() -> Effect* { return new Sluice(); });
    registry.addEffect(&Swell::moduleInfo(), []() -> Effect* { return new Swell(); });
    registry.addEffect(&Barnacle::moduleInfo(), []() -> Effect* { return new Barnacle(); });
    // Wave 9: after the five before them, so every list keeps its old order.
    registry.addEffect(&Breaker::moduleInfo(), []() -> Effect* { return new Breaker(); });
    registry.addEffect(&Spindrift::moduleInfo(), []() -> Effect* { return new Spindrift(); });
    registry.addEffect(&Eddy::moduleInfo(), []() -> Effect* { return new Eddy(); });   // wave 12
}

}  // namespace nr
