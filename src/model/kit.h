// SPDX-License-Identifier: GPL-3.0-or-later
// A sample kit's pads, kept with the sound (ModuleState::kit): which sample each of the sixteen
// pads plays, and its settings. A module has only 32 parameters, too few for sixteen pads, so
// the kit module (nami.flotsam) shows the pad being edited in its pad cells and the host keeps
// all sixteen here (engines/module.h, ModuleInfo::hostCells).
//
// Immutable once shared: an edit copies the KitState, changes the copy, and puts the new
// pointer in the sound. Undo of a sound step brings the old pointer back.
//
// Each pad's values are normalised 0..1 in the order of KitValue, and that order is part of
// the file format: new values go on the end, and a file with fewer takes the defaults for the
// rest (kitDefaults()). What each value means is the kit module's (engines/inst/flotsam.h).
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace nr {

constexpr int kKitPads = 16;

enum KitValue : int {
    kPadStart = 0,    // where the pad's stretch begins, 0..1 of the sample
    kPadEnd = 1,      // where it ends
    kPadTune = 2,     // pitch: 0.5 is none
    kPadLevel = 3,
    kPadPan = 4,      // 0.5 is the centre
    kPadReverse = 5,  // 0 off, 1 on
    kPadDecay = 6,    // 1: plays to the end of its stretch; lower: dies away sooner
    kPadRate = 7,     // lo-fi sample rate: 0 is off
    kPadBits = 8,     // lo-fi bit depth: 0 is off
    kKitValues = 9
};

struct KitPad {
    std::string sample;                    // the sample's name; empty: the pad is silent
    std::array<float, kKitValues> v{};
};

struct KitState {
    std::array<KitPad, kKitPads> pads;
    // Where the pads came from, for the kit page to show: a kit folder's name, or a sample's
    // name when it was chopped. Empty when the pads were filled one by one.
    std::string source;
    uint8_t chop = 0;                      // 8 or 16 when `source` was chopped across the pads; else 0
};

using KitPtr = std::shared_ptr<const KitState>;

// The values a pad starts with: the whole sample, untuned, at unity, centred, forwards, to its
// end, with no lo-fi.
const std::array<float, kKitValues>& kitDefaults();
// Sixteen silent pads at the defaults.
KitState emptyKit();

bool equal(const KitPad& a, const KitPad& b);
bool equal(const KitState& a, const KitState& b);
// Two kit pointers hold the same pads (both null counts as the same).
bool sameKit(const KitPtr& a, const KitPtr& b);

}  // namespace nr
