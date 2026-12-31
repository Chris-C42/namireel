// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/module_data.h"

#include "engines/inst/drift.h"
#include "engines/inst/flotsam.h"
#include "engines/inst/sample_library.h"
#include "engines/inst/silt.h"
#include "engines/mod/tiller.h"

namespace nr {

std::shared_ptr<const ModuleData> instrumentData(const ModuleState& state) {
    if (state.id == Flotsam::moduleInfo().id) {
        // A kit sound without pads plays the instrument's own default kit.
        if (!state.kit) return nullptr;
        std::shared_ptr<FlotsamData> d = std::make_shared<FlotsamData>();
        const KitState& kit = *state.kit;
        const SampleLibrary& lib = sampleLibrary();
        for (int p = 0; p < Flotsam::kPads; ++p) {
            const KitPad& pad = kit.pads[(size_t)p];
            const int at = lib.find(pad.sample);
            d->keep[p] = lib.at(at);   // null for a silent pad, or a sample this device lacks
            d->pads[p] = Flotsam::padFrom(d->keep[p].get(), pad.v.data());
        }
        return d;
    }
    if (state.id == Drift::moduleInfo().id && !state.sample.empty()) {
        std::shared_ptr<DriftData> d = std::make_shared<DriftData>();
        d->slot = stepOf(clamp(state.params[Drift::kSample], 0.f, 1.f), Drift::kSlots);
        d->keep = sampleLibrary().at(sampleLibrary().find(state.sample));
        d->sample = d->keep.get();
        return d;
    }
    if (state.id == Silt::moduleInfo().id && !state.sample.empty()) {
        std::shared_ptr<SiltData> d = std::make_shared<SiltData>();
        d->slot = stepOf(clamp(state.params[Silt::kSample], 0.f, 1.f), Silt::kSlots);
        d->keep = sampleLibrary().at(sampleLibrary().find(state.sample));
        d->sample = d->keep.get();
        return d;
    }
    return nullptr;
}

std::shared_ptr<const ModuleData> modulatorData(const ModuleState& state) {
    if (state.id != Tiller::moduleInfo().id || !state.motion) return nullptr;
    const MotionState& m = *state.motion;
    if (m.still() && !m.live) return nullptr;
    std::shared_ptr<TillerData> d = std::make_shared<TillerData>();
    if (!m.still()) {
        std::vector<float> x((size_t)m.points()), y((size_t)m.points());
        for (size_t i = 0; i < x.size(); ++i) {
            x[i] = (float)m.x[i] / (float)kMotionFull;
            y[i] = (float)m.y[i] / (float)kMotionFull;
        }
        d->set(x.data(), y.data(), m.points());
    }
    if (m.live) d->setLive(m.handX, m.handY);
    return d;
}

}  // namespace nr
