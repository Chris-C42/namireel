// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/sound/kit_ui.h"

#include <cstdio>

#include "engines/inst/drift.h"
#include "engines/inst/flotsam.h"
#include "engines/inst/silt.h"

namespace nr {
namespace kitui {

namespace {

// The pad cells that show each kit value, in KitValue order.
constexpr int kValueCells[kKitValues] = {Flotsam::kStart, Flotsam::kEnd, Flotsam::kTune,  Flotsam::kLevel, Flotsam::kPan,
                                         Flotsam::kReverse, Flotsam::kDecay, Flotsam::kRate, Flotsam::kBits};
static_assert(kPadStart == 0 && kPadEnd == 1 && kPadTune == 2 && kPadLevel == 3 && kPadPan == 4 && kPadReverse == 5 &&
                  kPadDecay == 6 && kPadRate == 7 && kPadBits == 8 && kKitValues == 9,
              "the kit's values and Flotsam's pad cells must agree");

}  // namespace

bool isKit(const ModuleState& ms) { return ms.id == Flotsam::moduleInfo().id; }
static_assert((int)Drift::kSample == (int)Silt::kSample && Drift::kSlots == Silt::kSlots, "Silt keeps its sample as Drift does");
bool isSampler(const ModuleState& ms) { return ms.id == Drift::moduleInfo().id || ms.id == Silt::moduleInfo().id; }

int cellOfValue(int kitValue) { return kitValue >= 0 && kitValue < kKitValues ? kValueCells[kitValue] : -1; }

int valueOfCell(int index) {
    for (int v = 0; v < kKitValues; ++v)
        if (kValueCells[v] == index) return v;
    return -1;
}

KitState kitOf(const ModuleState& ms) { return ms.kit ? *ms.kit : defaultKit(); }

const KitState& kitRef(const ModuleState& ms) {
    if (ms.kit) return *ms.kit;
    static KitState cached;
    static uint32_t seen = 0xFFFFFFFFu;
    static const SampleLibrary* seenLib = nullptr;
    const SampleLibrary& lib = sampleLibrary();
    if (seen != lib.revision() || seenLib != &lib) {
        cached = defaultKit();
        seen = lib.revision();
        seenLib = &lib;
    }
    return cached;
}

int shownPad(const ModuleState& ms) { return stepOf(clamp(ms.params[Flotsam::kPad], 0.f, 1.f), Flotsam::kPads); }

void mirror(ModuleState& ms) {
    const int pad = shownPad(ms);
    const std::array<float, kKitValues>& v = ms.kit ? ms.kit->pads[(size_t)pad].v : kitDefaults();
    for (int k = 0; k < kKitValues; ++k) ms.params[(size_t)kValueCells[k]] = v[(size_t)k];
    // The chop cell too, so the scene can draw the cuts.
    const int chop = ms.kit ? ms.kit->chop : 0;
    ms.params[Flotsam::kChop] = chop >= 16 ? 1.f : (chop >= 8 ? 0.5f : 0.f);
}

bool sameDefaults() {
    const float* e = Flotsam::padDefaults();
    for (int k = 0; k < kKitValues; ++k)
        if (e[k] != kitDefaults()[(size_t)k]) return false;
    return true;
}

void putKit(ModuleState& ms, const KitState& kit) {
    ms.kit = std::make_shared<const KitState>(kit);
    mirror(ms);
}

void showPad(ModuleState& ms, int pad) {
    ms.params[Flotsam::kPad] = float(clamp(pad, 0, Flotsam::kPads - 1)) / float(Flotsam::kPads - 1);
    mirror(ms);
}

KitState kitFromFolder(int folder) {
    KitState k = emptyKit();
    const SampleLibrary& lib = sampleLibrary();
    if (folder < 0 || folder >= (int)lib.kits().size()) return k;
    const KitFolder& f = lib.kits()[(size_t)folder];
    for (int p = 0; p < f.count && p < kKitPads; ++p)
        if (lib.raw(f.members[p])) k.pads[(size_t)p].sample = lib.name(f.members[p]);
    k.source = f.name;
    return k;
}

KitState defaultKit() {
    // The same pads the instrument plays for a sound without a kit (Flotsam::defaultSamples).
    if (!sampleLibrary().kits().empty()) return kitFromFolder(0);
    KitState k = emptyKit();
    int samples[Flotsam::kPads];
    Flotsam::defaultSamples(samples);
    const SampleLibrary& lib = sampleLibrary();
    for (int p = 0; p < Flotsam::kPads; ++p)
        if (lib.raw(samples[p])) k.pads[(size_t)p].sample = lib.name(samples[p]);
    return k;
}

KitState chopped(const KitState& kit, const std::string& sample, int slices) {
    KitState k = kit;
    slices = slices >= 16 ? 16 : 8;
    for (int p = 0; p < slices; ++p) {
        KitPad& pad = k.pads[(size_t)p];
        pad.sample = sample;
        pad.v = kitDefaults();
        pad.v[kPadStart] = float(p) / float(slices);
        pad.v[kPadEnd] = float(p + 1) / float(slices);
    }
    k.source = sample;
    k.chop = uint8_t(slices);
    return k;
}

KitState withSample(const KitState& kit, int pad, const std::string& sample) {
    KitState k = kit;
    if (pad < 0 || pad >= kKitPads) return k;
    KitPad& p = k.pads[(size_t)pad];
    p.sample = sample;
    p.v[kPadStart] = 0.f;
    p.v[kPadEnd] = 1.f;
    p.v[kPadReverse] = 0.f;
    // One pad changed by hand: the pads no longer are a folder's or a chop's as they came.
    if (k.chop == 0) k.source.clear();
    return k;
}

int kitFolderOf(const KitState& kit) {
    if (kit.source.empty() || kit.chop != 0) return -1;
    const std::vector<KitFolder>& kits = sampleLibrary().kits();
    for (size_t i = 0; i < kits.size(); ++i)
        if (kits[i].name == kit.source) return (int)i;
    return -1;
}

std::string padLabel(const ModuleState& ms, int pad) {
    if (pad < 0 || pad >= kKitPads) return "";
    if (!ms.kit) {
        // The default kit, without making it.
        int samples[Flotsam::kPads];
        Flotsam::defaultSamples(samples);
        return sampleLibrary().raw(samples[pad]) ? shortName(sampleLibrary().name(samples[pad])) : "";
    }
    const KitState& k = *ms.kit;
    const KitPad& p = k.pads[(size_t)pad];
    if (p.sample.empty()) return "";
    if (k.chop > 0 && pad < k.chop && p.sample == k.source) {
        char buf[16];
        std::snprintf(buf, sizeof buf, "slice %d", pad + 1);
        return buf;
    }
    return shortName(p.sample);
}

// ---- Drift ----

int driftSample(const ModuleState& ms) {
    const SampleLibrary& lib = sampleLibrary();
    if (!ms.sample.empty()) return lib.find(ms.sample);
    return lib.looseAt(stepOf(clamp(ms.params[Drift::kSample], 0.f, 1.f), Drift::kSlots));
}

std::string driftMissing(const ModuleState& ms) {
    return !ms.sample.empty() && sampleLibrary().find(ms.sample) < 0 ? ms.sample : std::string();
}

void pinDrift(ModuleState& ms, int index) {
    const SampleLibrary& lib = sampleLibrary();
    if (!lib.raw(index)) return;
    // The sample's own slot when it has one among the first 32, so a build without names finds
    // it too; otherwise the last slot, which the name then stands in for.
    int slot = lib.slotOf(index);
    if (slot < 0 || slot >= Drift::kSlots) slot = Drift::kSlots - 1;
    ms.params[Drift::kSample] = float(slot) / float(Drift::kSlots - 1);
    ms.sample = lib.name(index);
}

bool pinDriftToSlot(ModuleState& ms) {
    if (!isSampler(ms) || !ms.sample.empty()) return false;
    const int slot = stepOf(clamp(ms.params[Drift::kSample], 0.f, 1.f), Drift::kSlots);
    const SampleLibrary& lib = sampleLibrary();
    const int index = lib.looseAt(slot);
    if (!lib.raw(index)) return false;
    ms.sample = lib.name(index);
    return true;
}

// ---- names (wave 7) ----

namespace {
// The name a sample goes by now, for a name a sound keeps: itself when the library has it (or
// has nothing for it), the renamed sample's name when a rename record leads there.
bool currentName(std::string& name) {
    if (name.empty()) return false;
    const SampleLibrary& lib = sampleLibrary();
    const int k = lib.find(name);
    if (k < 0 || lib.name(k) == name) return false;
    name = lib.name(k);
    return true;
}
}  // namespace

bool currentNames(ModuleState& ms) {
    bool changed = currentName(ms.sample);
    if (ms.kit) {
        KitState k = *ms.kit;
        bool kitChanged = false;
        for (KitPad& p : k.pads) kitChanged = currentName(p.sample) || kitChanged;
        if (k.chop > 0) kitChanged = currentName(k.source) || kitChanged;
        if (kitChanged) {
            ms.kit = std::make_shared<const KitState>(k);
            changed = true;
        }
    }
    return changed;
}

bool uses(const ModuleState& ms, int index) {
    if (index < 0) return false;
    if (isSampler(ms)) return driftSample(ms) == index;
    if (!isKit(ms)) return false;
    const SampleLibrary& lib = sampleLibrary();
    if (!ms.kit) {
        int samples[Flotsam::kPads];
        Flotsam::defaultSamples(samples);
        for (int p = 0; p < Flotsam::kPads; ++p)
            if (samples[p] == index) return true;
        return false;
    }
    const std::string& name = lib.name(index);
    for (const KitPad& p : ms.kit->pads)
        if (!p.sample.empty() && (p.sample == name || lib.find(p.sample) == index)) return true;
    return false;
}

}  // namespace kitui
}  // namespace nr
