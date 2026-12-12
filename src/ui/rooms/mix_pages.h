// SPDX-License-Identifier: GPL-3.0-or-later
// The MIX room's pages, in the order of the signal (docs/controls.md, MIX):
//
//   section     pages                     main row (blue green white orange)    R2 row
//   levels      1-4, 5-8                  the four tracks' levels               their pans
//   sends       sends 1-4, sends 5-8      the four tracks' send A               their send B
//   send a      one per page of its effect the effect's own parameters          its R2 row
//   send b      the same
//   master fx   the same
//   master      eq                        low, mid, mid frequency, high
//               comp                      threshold, ratio, attack, release     make-up
//               out                       return a, return b, master level
//
// L1 / R1 step through the pages, D-pad up / down jumps a section. A page whose bus is empty
// (or holds a module this build lacks) has no cells.
#pragma once

#include <string>
#include <vector>

#include "ui/rooms/page_model.h"

namespace nr {

enum class MixKind : uint8_t { Levels = 0, Sends = 1, Bus = 2, Eq = 3, Comp = 4, Out = 5 };

// The three buses as the MIX room counts them.
enum MixBus : int { kBusA = 0, kBusB = 1, kBusMaster = 2 };

struct MixPage {
    MixKind kind = MixKind::Levels;
    int group = 0;                      // Levels, Sends: 0 for tracks 1-4, 1 for 5-8. Bus: a MixBus.
    int modPage = 0;                    // Bus: the page within the module
    const ModuleInfo* info = nullptr;   // Bus: the module, or nullptr (empty, or not in this build)
    // 0 levels, 1 sends, 2 send a, 3 send b, 4 master fx, 5 master
    int section() const;
    bool same(const MixPage& o) const { return kind == o.kind && group == o.group && modPage == o.modPage; }
};

constexpr int kMixSections = 6;
constexpr int kMaxMixPages = 4 + 3 * kPagesPerModule + 3;

// The pages as the tape stands now.
int mixPages(const Studio& s, MixPage* out);

// A bus's module in the master, and the Document slot it lives in (0 master effect, 1 send A,
// 2 send B).
const ModuleState& busModule(const Master& m, int bus);
ModuleState& busModule(Master& m, int bus);
int busSlot(int bus);
const char* busLabel(int bus);   // "send a", "send b", "master fx"

// The modules a bus can hold, in the order Select + D-pad steps through them: nothing, then
// every effect.
void busChoices(const Studio& s, std::vector<const ModuleInfo*>& out);
int busChoiceOf(const std::vector<const ModuleInfo*>& choices, const std::string& id);   // -1: not listed

// Values as the cells show them.
std::string mixDbText(float gain);   // "-6.0 db", "off"
std::string mixPanText(float pan);   // "20 l", "0 c"

class MixPages : public PageModel {
public:
    MixPage at(const Studio& s, int page) const;

    int pageCount(const Studio& s) const override;
    std::string pageName(const Studio& s, int page) const override;
    CellInfo cell(const Studio& s, int page, int row, int hue) const override;
    float norm(const Studio& s, int page, int row, int hue) const override;
    std::string text(const Studio& s, int page, int row, int hue) const override;
    bool nudge(Studio& s, int page, int row, int hue, float delta) override;
    bool step(Studio& s, int page, int row, int hue, int steps) override;
    bool reset(Studio& s, int page, int row, int hue) override;

    // The track a colour's cell belongs to on a levels or sends page, or -1.
    static int trackOf(const MixPage& p, int hue);

private:
    // The module parameter behind a bus page's cell, with its flat index.
    const ParamInfo* param(const MixPage& p, int row, int hue, int* index) const;
    float get(const Studio& s, const MixPage& p, int row, int hue) const;
    bool put(Studio& s, const MixPage& p, int row, int hue, float v);
};

}  // namespace nr
