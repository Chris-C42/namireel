// SPDX-License-Identifier: GPL-3.0-or-later
// The modules built into the app. The first synth and effect are added here; further
// instruments register in engines/inst/register.cpp, further effects in
// engines/fx/register.cpp, and the modulation sources in engines/mod/register.cpp, so the
// families can grow without touching the same file.
#include "engines/cove.h"
#include "engines/registry.h"
#include "engines/tide.h"

namespace nr {

void registerMoreInstruments(ModuleRegistry& registry);   // engines/inst/register.cpp
void registerMoreEffects(ModuleRegistry& registry);       // engines/fx/register.cpp
void registerModulators(ModuleRegistry& registry);        // engines/mod/register.cpp

void registerBuiltinModules(ModuleRegistry& registry) {
    registry.addInstrument(&Tide::moduleInfo(), []() -> Instrument* { return new Tide(); });
    registerMoreInstruments(registry);
    registry.addEffect(&Cove::moduleInfo(), []() -> Effect* { return new Cove(); });
    registerMoreEffects(registry);
    registerModulators(registry);
}

}  // namespace nr
