// SPDX-License-Identifier: GPL-3.0-or-later
// The list of modules the app knows about, looked up by text id.
#pragma once

#include <vector>

#include "engines/module.h"

namespace nr {

using InstrumentFactory = Instrument* (*)();
using EffectFactory = Effect* (*)();
using ModulatorFactory = Modulator* (*)();

class ModuleRegistry {
public:
    void addInstrument(const ModuleInfo* info, InstrumentFactory make);
    void addEffect(const ModuleInfo* info, EffectFactory make);
    void addModulator(const ModuleInfo* info, ModulatorFactory make);

    // nullptr when no module has this id. Callers keep the saved values and use a stand-in.
    const ModuleInfo* find(const char* id) const;

    // New instances, owned by the caller. nullptr when the id is unknown or of the wrong kind.
    // Call from a non-realtime thread only.
    Instrument* makeInstrument(const char* id) const;
    Effect* makeEffect(const char* id) const;
    Modulator* makeModulator(const char* id) const;

    // Browsing: modules of one kind in registration order.
    int count(ModuleKind kind) const;
    const ModuleInfo* at(ModuleKind kind, int index) const;

private:
    struct Entry {
        const ModuleInfo* info;
        InstrumentFactory makeInstrument;
        EffectFactory makeEffect;
        ModulatorFactory makeModulator;
    };
    std::vector<Entry> entries_;
};

// Registers every module built into the app. Defined in engines/builtin.cpp.
void registerBuiltinModules(ModuleRegistry& registry);

// Fills `out` (kParamsPerModule floats) with a module's defaults; unused cells get 0.
void defaultParams(const ModuleInfo& info, float* out);

// Writes the user-facing text for a parameter value ("440 hz", "saw", "-12 st") into buf.
void formatParam(const ParamInfo& p, float value, char* buf, int bufSize);

}  // namespace nr
