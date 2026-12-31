// SPDX-License-Identifier: GPL-3.0-or-later
// Rolling a page's parameters (wave 11). In the SOUND room Select + R1 gives every parameter of
// the page (both rows) a new value; Select + L1 goes back, one roll at a time, to the values
// before the first. The host owns this, as DESIGN.md says: modules only declare their pages.
//
// A roll stays within limits kept here, by module and parameter:
//   - what sets how loud a sound is, its tuning, or which sample it plays is left alone (volume,
//     velocity, tune, slide, sample, hold), so a roll never jumps in level or key;
//   - an amount is drawn evenly from the part of its range that gives a usable sound (a filter
//     is not closed, an echo does not run away, an attack is seldom long);
//   - a selector changes on some rolls only, to a choice from a list of good ones.
// A module with no limits of its own gets the general ones, by parameter id.
//
// A run of rolls on a page is one undo step (Document::setSoundInRun): F2 goes back to the sound
// before the first roll whatever has been rolled since. The way back lasts until another page is
// rolled, or the track's sound is replaced some other way (a patch, a module, a slot, undo).
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "engines/module.h"
#include "ui/rooms/studio.h"

namespace nr {

constexpr int kParamsPerPage = 8;

// Gives the page's parameters new values in `params` (the module's 32). Returns how many of them a
// roll may move: 0 means there is nothing to roll on this page. The same `seed` gives the same roll.
int rollPage(const ModuleInfo& info, int page, uint32_t seed, float* params);

class Roller {
public:
    static constexpr int kMaxBack = 32;   // rolls that can be stepped back through

    void roll(Studio& s, int slot, int page, const ModuleInfo& info);
    void back(Studio& s, int slot, int page);
    // Rolls that back() can undo on this page now.
    int depth(const Studio& s, int slot, int page) const;

private:
    using Values = std::array<float, kParamsPerPage>;
    bool here(const Studio& s, int slot, int page) const;
    void put(Studio& s, const float* pageValues, const char* label);

    int track_ = -1, slot_ = -1, page_ = -1;
    uint32_t run_ = 0, swaps_ = 0, count_ = 0;
    std::vector<Values> back_;   // the page before each roll, oldest first
};

}  // namespace nr
