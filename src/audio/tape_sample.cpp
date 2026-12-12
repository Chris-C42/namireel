// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/tape_sample.h"

#include <algorithm>
#include <cmath>

#include "audio/machine.h"
#include "audio/tape_render.h"

namespace nr {

namespace {

constexpr int64_t kFadeFrames = 240;   // 5 ms, as a bounce ends
constexpr int kChunkFrames = 4096;
constexpr float kSilence = 1e-4f;      // -80 dBFS: below this nothing sounded

}  // namespace

Project sampleSource(const Project& project, uint32_t tracks) {
    Project p = project;
    for (int t = 0; t < kTracks; ++t) {
        Strip& s = p.strips[(size_t)t];
        s.solo = false;
        if (!((tracks >> t) & 1u)) s.mute = true;
    }
    return bounceSource(p, -1);
}

bool sampleRange(const Project& project, const TakeStore& takes, const ModuleRegistry& registry, uint32_t tracks,
                 int64_t frameFrom, int64_t frameTo, std::vector<int16_t>& pcm, bool* mono) {
    pcm.clear();
    if (mono) *mono = false;
    if (!project.arrangement || tracks == 0) return false;
    frameFrom = clamp<int64_t>(frameFrom, 0, kTapeFrames);
    frameTo = clamp<int64_t>(frameTo, 0, kTapeFrames);
    const int64_t frames = frameTo - frameFrom;
    if (frames <= 0) return false;

    // From here on, the same steps as bounceRange(), so the two agree to the bit.
    const Project source = sampleSource(project, tracks);
    const int64_t aligned = frameFrom - frameFrom % kBlock;
    MixPass pass(source, takes, registry, aligned);
    std::vector<float> mix((size_t)kChunkFrames * 2);
    if (frameFrom > aligned) pass.render(mix.data(), frameFrom - aligned);

    const MachineSpec* machine = findMachine(project.arrangement->machine.c_str());
    TapeRecordStage record;
    record.configure(machine ? *machine : machineAt(0));
    const int64_t latency = record.latency();
    int64_t drop = latency, fed = 0;

    pcm.assign((size_t)frames * 2, 0);
    std::vector<float> l((size_t)kChunkFrames), r((size_t)kChunkFrames);
    const int64_t fade = std::min(kFadeFrames, frames);
    uint32_t noise = 0x2545f491u;
    float peak = 0.f;
    bool same = true;   // both sides equal before the dither
    int64_t written = 0;
    while (written < frames) {
        const int fresh = (int)std::min<int64_t>(kChunkFrames, frames + latency - fed);
        pass.render(mix.data(), fresh);
        for (int i = 0; i < fresh; ++i) {
            l[(size_t)i] = mix[(size_t)i * 2];
            r[(size_t)i] = mix[(size_t)i * 2 + 1];
        }
        record.process(l.data(), r.data(), fresh);
        fed += fresh;
        int first = 0, n = fresh;
        if (drop > 0) {
            first = (int)std::min<int64_t>(drop, n);
            n -= first;
            drop -= first;
        }
        for (int i = 0; i < n; ++i) {
            const int64_t fromEnd = frames - (written + i);
            const float g = fromEnd <= fade ? ((float)fromEnd - 0.5f) / (float)fade : 1.f;
            const float v[2] = {l[(size_t)(first + i)] * g, r[(size_t)(first + i)] * g};
            peak = std::max(peak, std::max(std::fabs(v[0]), std::fabs(v[1])));
            same = same && v[0] == v[1];
            mix[(size_t)i * 2] = v[0];
            mix[(size_t)i * 2 + 1] = v[1];
        }
        floatToPcm16(mix.data(), (int64_t)n * 2, pcm.data() + written * 2, noise);
        written += n;
    }
    if (!(peak >= kSilence)) {
        pcm.clear();
        return false;
    }
    if (mono) *mono = same;
    return true;
}

std::vector<int16_t> leftOf(const std::vector<int16_t>& stereo) {
    std::vector<int16_t> out(stereo.size() / 2);
    for (size_t i = 0; i < out.size(); ++i) out[i] = stereo[i * 2];
    return out;
}

}  // namespace nr
