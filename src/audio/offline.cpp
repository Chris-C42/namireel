// SPDX-License-Identifier: GPL-3.0-or-later
// Print and mixdown. Both drive the same Renderer as the realtime engine, block by block.
#include <algorithm>
#include <memory>

#include "audio/engine.h"
#include "audio/machine.h"

namespace nr {

namespace {

constexpr int64_t kPrintFadeFrames = 240;   // 5 ms

// Small noise source for dither, -0.5..0.5.
inline float ditherNoise(uint32_t& s) {
    s = s * 1664525u + 1013904223u;
    return (float)(s >> 8) * (1.f / 16777216.f) - 0.5f;
}

inline int16_t toPcm(float v, uint32_t& noise) {
    // Triangular dither of one step, then round and clip.
    float x = v * 32768.f + ditherNoise(noise) + ditherNoise(noise);
    x = x < -32768.f ? -32768.f : (x > 32767.f ? 32767.f : x);
    return (int16_t)(x < 0.f ? x - 0.5f : x + 0.5f);
}

}  // namespace

TakeId printRange(const Project& project, const TakeStore& in, const ModuleRegistry& registry,
                  int track, int64_t tickFrom, int64_t tickTo, TakeStore& out) {
    if (track < 0 || track >= kTracks || tickTo <= tickFrom) return 0;
    const SnapshotPtr snap = makeSnapshot(project, in);
    const TrackSnap& ts = snap->tracks[(size_t)track];
    if (!ts.instrument.on) return 0;

    bool anything = false;
    for (const std::shared_ptr<const Clip>& c : ts.lane->clips)
        if (c->start < tickTo && c->start + c->length > tickFrom && !c->notes.empty()) anything = true;
    // ... or the chords of a track that plays the lane.
    for (const std::shared_ptr<const Clip>& c : ts.laneClip)
        if (c->start < tickTo && c->start + c->length > tickFrom) anything = true;
    if (!anything) return 0;

    const int64_t frameFrom = clamp<int64_t>(ticksToFrames(tickFrom, snap->bpm), 0, kTapeFrames);
    const int64_t frameTo = clamp<int64_t>(ticksToFrames(tickTo, snap->bpm), 0, kTapeFrames);
    const int64_t frames = frameTo - frameFrom;
    if (frames <= 0) return 0;

    Instrument* inst = makePreparedInstrument(registry, ts.instrument);
    if (!inst) return 0;

    SnapshotPacket packet;
    packet.snapshot = snap;
    packet.swapInstrument[track] = true;
    packet.modules.instrument[track] = inst;
    // The track's modulation source moves the instrument in the print as it does when played.
    packet.swapMod[track] = true;
    packet.modules.mod[track] = makePreparedModulator(registry, ts.mod);
    packet.swapModB[track] = true;
    packet.modules.modB[track] = makePreparedModulator(registry, ts.modB);

    std::unique_ptr<Renderer> renderer(new Renderer);
    renderer->applySnapshot(packet);
    // Start on the block grid that playing from the top of the tape uses, so the print lines up
    // with what was heard. Notes before the range stay silent; the lead-in is thrown away.
    const int64_t aligned = frameFrom - frameFrom % kBlock;
    renderer->setPrintMode(track, frameFrom, frameTo);
    renderer->locate(aligned);
    renderer->play();

    TapeRecordStage record;
    record.configure(snap->machine);
    // A record stage that looks ahead hands its audio back late: it is fed that much past the
    // end, and that much of what comes out first is thrown away.
    const int64_t latency = record.latency();
    int64_t drop = latency, fed = 0;

    std::vector<int16_t> pcm((size_t)frames * 2);
    const int64_t fade = std::min(kPrintFadeFrames, frames);
    float l[kBlock], r[kBlock];
    uint32_t noise = 0x2545f491u;
    int skip = (int)(frameFrom - aligned);
    int64_t written = 0;
    while (written < frames) {
        renderer->renderBlock(l, r);
        renderer->clearEvents();
        int first = skip;
        skip = 0;
        const int fresh = (int)std::min<int64_t>(kBlock - first, frames + latency - fed);
        record.process(l + first, r + first, fresh);
        fed += fresh;
        int n = fresh;
        if (drop > 0) {
            const int d = (int)std::min<int64_t>(drop, n);
            first += d;
            n -= d;
            drop -= d;
        }
        for (int i = 0; i < n; ++i) {
            const int64_t fromEnd = frames - (written + i);   // 1 on the last frame
            const float g = fromEnd <= fade ? ((float)fromEnd - 0.5f) / (float)fade : 1.f;
            pcm[(size_t)(written + i) * 2] = toPcm(l[first + i] * g, noise);
            pcm[(size_t)(written + i) * 2 + 1] = toPcm(r[first + i] * g, noise);
        }
        written += n;
    }
    const bool played = renderer->clipNotesStarted() > 0;
    renderer->modules().destroy();
    return played ? out.add(std::move(pcm)) : 0;   // no note started in the range: nothing to keep
}

void renderMix(const Project& project, const TakeStore& takes, const ModuleRegistry& registry,
               int64_t frameFrom, int64_t frameTo, std::vector<float>& outInterleaved) {
    outInterleaved.clear();
    if (frameTo <= frameFrom) return;
    const int64_t frames = frameTo - frameFrom;

    const SnapshotPtr snap = makeSnapshot(project, takes);
    SlotIds ids;
    SnapshotPacket* packet = makePacket(snap, registry, ids);
    std::unique_ptr<Renderer> renderer(new Renderer);
    renderer->applySnapshot(*packet);
    destroyPacket(packet);
    renderer->locate(frameFrom);
    renderer->play();

    outInterleaved.resize((size_t)frames * 2);
    float l[kBlock], r[kBlock];
    int64_t written = 0;
    while (written < frames) {
        renderer->renderBlock(l, r);
        renderer->clearEvents();
        const int n = (int)std::min<int64_t>(kBlock, frames - written);
        float* o = outInterleaved.data() + written * 2;
        for (int i = 0; i < n; ++i) {
            o[2 * i] = l[i];
            o[2 * i + 1] = r[i];
        }
        written += n;
    }
    renderer->modules().destroy();
}

}  // namespace nr
