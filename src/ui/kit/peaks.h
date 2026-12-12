// SPDX-License-Identifier: GPL-3.0-or-later
// Peak outlines of takes for drawing regions. Takes never change after they are written, so
// each take's peaks are worked out once, the first time it is drawn, and kept.
#pragma once

#include <cstdint>
#include <map>
#include <vector>

#include "model/takes.h"

namespace nr {

class PeakCache {
public:
    static constexpr int kBinFrames = 512;   // one value per 512 frames (10.7 ms)

    // One value per bin, 0..255 for 0..full scale (the louder channel). Empty when the take is
    // not in the store.
    const std::vector<uint8_t>& peaks(const TakeStore& takes, TakeId id);
    void clear() { cache_.clear(); }
    int size() const { return int(cache_.size()); }

private:
    std::map<TakeId, std::vector<uint8_t>> cache_;
};

}  // namespace nr
