// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/registry.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace nr {

// Ids are unique: registering an id a second time is ignored, so calling
// registerBuiltinModules() twice does no harm and the first module to claim an id keeps it.
void ModuleRegistry::addInstrument(const ModuleInfo* info, InstrumentFactory make) {
    if (!info || !info->id || !make || find(info->id)) return;
    entries_.push_back({info, make, nullptr, nullptr});
}

void ModuleRegistry::addEffect(const ModuleInfo* info, EffectFactory make) {
    if (!info || !info->id || !make || find(info->id)) return;
    entries_.push_back({info, nullptr, make, nullptr});
}

void ModuleRegistry::addModulator(const ModuleInfo* info, ModulatorFactory make) {
    if (!info || !info->id || !make || find(info->id)) return;
    entries_.push_back({info, nullptr, nullptr, make});
}

const ModuleInfo* ModuleRegistry::find(const char* id) const {
    if (!id) return nullptr;
    for (const Entry& e : entries_)
        if (std::strcmp(e.info->id, id) == 0) return e.info;
    return nullptr;
}

Instrument* ModuleRegistry::makeInstrument(const char* id) const {
    if (!id) return nullptr;
    for (const Entry& e : entries_)
        if (e.makeInstrument && std::strcmp(e.info->id, id) == 0) return e.makeInstrument();
    return nullptr;
}

Effect* ModuleRegistry::makeEffect(const char* id) const {
    if (!id) return nullptr;
    for (const Entry& e : entries_)
        if (e.makeEffect && std::strcmp(e.info->id, id) == 0) return e.makeEffect();
    return nullptr;
}

Modulator* ModuleRegistry::makeModulator(const char* id) const {
    if (!id) return nullptr;
    for (const Entry& e : entries_)
        if (e.makeModulator && std::strcmp(e.info->id, id) == 0) return e.makeModulator();
    return nullptr;
}

int ModuleRegistry::count(ModuleKind kind) const {
    int n = 0;
    for (const Entry& e : entries_)
        if (e.info->kind == kind) ++n;
    return n;
}

const ModuleInfo* ModuleRegistry::at(ModuleKind kind, int index) const {
    for (const Entry& e : entries_) {
        if (e.info->kind != kind) continue;
        if (index-- == 0) return e.info;
    }
    return nullptr;
}

void defaultParams(const ModuleInfo& info, float* out) {
    for (int i = 0; i < kParamsPerModule; ++i) {
        const ParamInfo* p = paramAt(info, i);
        out[i] = p ? p->def : 0.f;
    }
}

void formatParam(const ParamInfo& p, float value, char* buf, int bufSize) {
    if (!buf || bufSize <= 0) return;
    if (!(value >= 0.f)) value = 0.f;  // also catches NaN
    if (value > 1.f) value = 1.f;
    if (p.curve == ParamCurve::Stepped) {
        const int s = stepOf(value, p.steps);
        if (p.labels && p.labels[s]) std::snprintf(buf, (size_t)bufSize, "%s", p.labels[s]);
        else std::snprintf(buf, (size_t)bufSize, "%d", s + 1);
        return;
    }
    double shown;
    if (p.curve == ParamCurve::Exp && p.lo > 0.f && p.hi > 0.f)
        shown = (double)p.lo * std::pow((double)p.hi / (double)p.lo, (double)value);
    else
        shown = (double)p.lo + ((double)p.hi - (double)p.lo) * (double)value;

    const double mag = std::fabs(shown);
    const char* fmt = mag >= 100.0 ? "%.0f" : (mag >= 10.0 ? "%.1f" : "%.2f");
    // A wide linear range reads better as whole numbers (0..100 %).
    if (p.curve == ParamCurve::Linear && std::fabs((double)p.hi - (double)p.lo) >= 50.0) fmt = "%.0f";

    char num[32];
    std::snprintf(num, sizeof num, fmt, shown);
    // A small negative value that rounds to nothing would print as "-0".
    bool allZero = num[0] == '-';
    for (const char* c = num + 1; allZero && *c; ++c)
        if (*c != '0' && *c != '.') allZero = false;
    if (allZero) std::memmove(num, num + 1, std::strlen(num));
    if (p.unit && p.unit[0]) std::snprintf(buf, (size_t)bufSize, "%s %s", num, p.unit);
    else std::snprintf(buf, (size_t)bufSize, "%s", num);
}

}  // namespace nr
