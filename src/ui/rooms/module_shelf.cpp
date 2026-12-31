// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/module_shelf.h"

#include "model/document.h"

namespace nr {

namespace {

const ModuleState& slotOf(const Sound& sound, int slot) { return moduleSlot(sound, slot); }

}  // namespace

void ModuleShelf::clear() {
    for (int t = 0; t < kTracks; ++t) {
        for (int k = 0; k < kSlots; ++k) {
            kept_[t][k].clear();
            seen_[t][k] = ModuleState();
        }
    }
    primed_ = false;
}

void ModuleShelf::watch(const Project& project) {
    for (int t = 0; t < kTracks; ++t) {
        for (int k = 0; k < kSlots; ++k) {
            const ModuleState& now = slotOf(project.sounds[size_t(t)], k);
            ModuleState& seen = seen_[t][k];
            if (now.id != seen.id) {
                if (primed_ && !seen.id.empty()) kept_[t][k][seen.id] = seen;
                seen = now;
            } else {
                // The same module: follow its settings without touching the string.
                seen.params = now.params;
                seen.on = now.on;
                seen.depth = now.depth;
                seen.depthB = now.depthB;
                // ... and what it keeps by name or pointer, only when it is another.
                if (seen.sample != now.sample) seen.sample = now.sample;
                if (seen.kit != now.kit) seen.kit = now.kit;
                if (seen.motion != now.motion) seen.motion = now.motion;
            }
        }
    }
    primed_ = true;
}

void ModuleShelf::renameSample(const std::string& from, const std::string& to) {
    for (int t = 0; t < kTracks; ++t) {
        for (int k = 0; k < kSlots; ++k) {
            for (std::map<std::string, ModuleState>::value_type& kept : kept_[t][k]) renameSampleIn(kept.second, from, to);
            renameSampleIn(seen_[t][k], from, to);
        }
    }
}

bool ModuleShelf::recall(int track, int slot, const std::string& id, ModuleState* out) const {
    if (track < 0 || track >= kTracks || slot < 0 || slot >= kSlots || id.empty()) return false;
    const std::map<std::string, ModuleState>& shelf = kept_[track][slot];
    const std::map<std::string, ModuleState>::const_iterator it = shelf.find(id);
    if (it == shelf.end()) return false;
    if (out) *out = it->second;
    return true;
}

}  // namespace nr
