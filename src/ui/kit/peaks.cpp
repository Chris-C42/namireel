// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/kit/peaks.h"

#include <cmath>
#include <cstdlib>

namespace nr {

const std::vector<uint8_t>& PeakCache::peaks(const TakeStore& takes, TakeId id) {
    std::map<TakeId, std::vector<uint8_t>>::iterator it = cache_.find(id);
    if (it != cache_.end()) return it->second;
    std::vector<uint8_t>& out = cache_[id];
    const TakePtr take = takes.get(id);
    if (!take) return out;
    const int64_t frames = take->frames();
    const int64_t bins = (frames + kBinFrames - 1) / kBinFrames;
    out.resize((size_t)bins, 0);
    const int16_t* pcm = take->pcm.data();
    for (int64_t b = 0; b < bins; ++b) {
        const int64_t f0 = b * kBinFrames;
        const int64_t f1 = f0 + kBinFrames < frames ? f0 + kBinFrames : frames;
        int peak = 0;
        for (int64_t f = f0; f < f1; ++f) {
            const int l = std::abs((int)pcm[f * 2]), r = std::abs((int)pcm[f * 2 + 1]);
            if (l > peak) peak = l;
            if (r > peak) peak = r;
        }
        // A gentle square-root curve, so quiet passages still show a shape.
        const float v = std::sqrt((float)peak / 32768.f);
        out[(size_t)b] = (uint8_t)(v >= 1.f ? 255 : (int)(v * 255.f + 0.5f));
    }
    return out;
}

}  // namespace nr
