// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/kit.h"

namespace nr {

const std::array<float, kKitValues>& kitDefaults() {
    // start, end, tune (0 st), level (0 dB on -24..+6), pan, reverse, decay (off), rate (off), bits (off)
    static const std::array<float, kKitValues> kDefaults = {0.f, 1.f, 0.5f, 0.8f, 0.5f, 0.f, 1.f, 0.f, 0.f};
    return kDefaults;
}

KitState emptyKit() {
    KitState k;
    for (KitPad& p : k.pads) p.v = kitDefaults();
    return k;
}

bool equal(const KitPad& a, const KitPad& b) { return a.sample == b.sample && a.v == b.v; }

bool equal(const KitState& a, const KitState& b) {
    if (a.source != b.source || a.chop != b.chop) return false;
    for (int i = 0; i < kKitPads; ++i)
        if (!equal(a.pads[(size_t)i], b.pads[(size_t)i])) return false;
    return true;
}

bool sameKit(const KitPtr& a, const KitPtr& b) {
    if (a == b) return true;
    if (!a || !b) return false;
    return equal(*a, *b);
}

}  // namespace nr
