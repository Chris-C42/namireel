// SPDX-License-Identifier: GPL-3.0-or-later
// What each module was set to when it last left a slot, so that swapping an engine or an
// effect away and back loses nothing.
//
// The shelf watches the open tape once a frame. Whenever the module in a slot is a different
// one from the frame before (a swap in the SOUND room, an undo, a redo), the settings the
// old one had are kept under its id, per track and slot. The SOUND room asks for them when a
// module comes back. The shelf lasts as long as the tape stays open; it is not saved.
#pragma once

#include <map>
#include <string>

#include "core/slots.h"
#include "model/project.h"

namespace nr {

class ModuleShelf {
public:
    static constexpr int kSlots = kSoundSlots;   // instrument, FX 1, FX 2, mod A, mod B (core/slots.h)

    // Forget everything (another tape was opened).
    void clear();
    // Call once per frame, and again right before and after changing a slot's module by hand.
    void watch(const Project& project);
    // The settings `id` had when it last left this slot. False when it never did.
    bool recall(int track, int slot, const std::string& id, ModuleState* out) const;
    // A library sample was renamed: what the shelf keeps names it by its new name (wave 7).
    void renameSample(const std::string& from, const std::string& to);

private:
    std::map<std::string, ModuleState> kept_[kTracks][kSlots];
    ModuleState seen_[kTracks][kSlots];
    bool primed_ = false;
};

}  // namespace nr
