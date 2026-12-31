// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/tape_render.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "audio/machine.h"
#include "audio/snapshot.h"
#include "model/lane_part.h"

namespace nr {

namespace {

constexpr int64_t kBounceFadeFrames = 240;   // 5 ms, as a print ends
constexpr int kChunkFrames = 4096;
constexpr float kSilence = 1e-4f;            // -80 dBFS: below this nothing sounded

// Small noise source for dither, -0.5..0.5.
inline float ditherNoise(uint32_t& s) {
    s = s * 1664525u + 1013904223u;
    return (float)(s >> 8) * (1.f / 16777216.f) - 0.5f;
}

// The master's own stages set flat, field by field, so that anything else the master holds
// (the send effects above all, which belong to the tracks' sound) stays as the player set it.
void flattenMaster(Master& m) {
    m.fx.on = false;                      // no master effect
    m.eq[0] = m.eq[1] = m.eq[2] = 0.5f;   // every band at 0 dB; the bell's frequency then does not matter
    m.drive = 0.f;
    m.comp[1] = 0.f;                      // ratio 1:1: the compressor is off
    m.comp[4] = 0.f;                      // and it adds no make-up gain
    m.level = 0.8f;                       // unity (masterLevelToGain)
}

bool heard(const Project& p, int track) {
    bool anySolo = false;
    for (const Strip& s : p.strips) anySolo = anySolo || s.solo;
    const Strip& s = p.strips[(size_t)track];
    return !s.mute && (!anySolo || s.solo);
}

}  // namespace

// ---- bounce ----

Project bounceSource(const Project& project, int toTrack) {
    Project out = project;
    auto arr = std::make_shared<Arrangement>(project.arrangement ? *project.arrangement : Arrangement());
    if (toTrack >= 0 && toTrack < kTracks) {
        arr->tracks[(size_t)toTrack] = std::make_shared<TrackLane>();
        out.strips[(size_t)toTrack].solo = false;
        out.sounds[(size_t)toTrack].perform.playLane = false;   // nor its chords
    }
    arr->loop = false;
    arr->machine = machineAt(0).id;   // nami.clean: no wobble, no hiss, no loss on the way
    out.arrangement = arr;
    flattenMaster(out.master);
    return out;
}

uint32_t bounceSources(const Project& project, int toTrack, int64_t frameFrom, int64_t frameTo) {
    uint32_t bits = 0;
    if (!project.arrangement) return bits;
    // The target's solo does not count: bounceSource() takes it out.
    Project p = project;
    if (toTrack >= 0 && toTrack < kTracks) p.strips[(size_t)toTrack].solo = false;
    const Arrangement& a = *project.arrangement;
    const double bpm = a.bpm > 0.0 ? clamp(a.bpm, kMinBpm, kMaxBpm) : 120.0;
    for (int t = 0; t < kTracks; ++t) {
        if (t == toTrack || !a.tracks[(size_t)t] || !heard(p, t)) continue;
        const TrackLane& lane = *a.tracks[(size_t)t];
        bool any = false;
        for (const std::shared_ptr<const Clip>& c : lane.clips) {
            if (!c) continue;
            if (ticksToFrames(c->start, bpm) < frameTo && ticksToFrames(c->start + c->length, bpm) > frameFrom) any = true;
        }
        for (const Region& r : lane.regions)
            if (r.start < frameTo && r.start + r.length > frameFrom) any = true;
        if (playsLaneIn(p, t, framesToTicks(frameFrom, bpm), framesToTicks(frameTo, bpm))) any = true;
        if (any) bits |= 1u << t;
    }
    return bits;
}

TakeId bounceRange(const Project& project, const TakeStore& in, const ModuleRegistry& registry, int toTrack,
                   int64_t frameFrom, int64_t frameTo, TakeStore& out) {
    if (toTrack < 0 || toTrack >= kTracks || !project.arrangement) return 0;
    frameFrom = clamp<int64_t>(frameFrom, 0, kTapeFrames);
    frameTo = clamp<int64_t>(frameTo, 0, kTapeFrames);
    const int64_t frames = frameTo - frameFrom;
    if (frames <= 0) return 0;

    const Project source = bounceSource(project, toTrack);
    // Start on the block grid that playing from the top of the tape uses, so notes land where
    // they are heard to land; the few frames before the range are thrown away.
    const int64_t aligned = frameFrom - frameFrom % kBlock;
    MixPass pass(source, in, registry, aligned);
    std::vector<float> mix((size_t)kChunkFrames * 2);
    if (frameFrom > aligned) pass.render(mix.data(), frameFrom - aligned);

    const MachineSpec* machine = findMachine(project.arrangement->machine.c_str());
    TapeRecordStage record;
    record.configure(withCharacter(machine ? *machine : machineAt(0), project.arrangement->character));
    // A record stage that looks ahead hands its audio back late: it is fed that much past the
    // end, and that much of what comes out first is thrown away.
    const int64_t latency = record.latency();
    int64_t drop = latency, fed = 0;

    std::vector<int16_t> pcm((size_t)frames * 2);
    std::vector<float> l((size_t)kChunkFrames), r((size_t)kChunkFrames);
    const int64_t fade = std::min(kBounceFadeFrames, frames);
    uint32_t noise = 0x2545f491u;
    float peak = 0.f;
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
            const int64_t fromEnd = frames - (written + i);   // 1 on the last frame
            const float g = fromEnd <= fade ? ((float)fromEnd - 0.5f) / (float)fade : 1.f;
            const float v[2] = {l[(size_t)(first + i)] * g, r[(size_t)(first + i)] * g};
            peak = std::max(peak, std::max(std::fabs(v[0]), std::fabs(v[1])));
            mix[(size_t)i * 2] = v[0];
            mix[(size_t)i * 2 + 1] = v[1];
        }
        floatToPcm16(mix.data(), (int64_t)n * 2, pcm.data() + written * 2, noise);
        written += n;
    }
    if (!(peak >= kSilence)) return 0;   // nothing to keep (also when the mix was not a number)
    return out.add(std::move(pcm));
}

// ---- a mix, a piece at a time ----

MixPass::MixPass(const Project& project, const TakeStore& takes, const ModuleRegistry& registry, int64_t frameFrom)
    : MixPass(makeSnapshot(project, takes), registry, frameFrom) {}

MixPass::MixPass(const SnapshotPtr& snap, const ModuleRegistry& registry, int64_t frameFrom) {
    SlotIds ids;
    SnapshotPacket* packet = makePacket(snap, registry, ids);
    renderer_.reset(new Renderer);
    renderer_->applySnapshot(*packet);
    destroyPacket(packet);
    renderer_->locate(frameFrom);
    renderer_->play();
}

MixPass::~MixPass() { renderer_->modules().destroy(); }

void MixPass::render(float* out, int64_t frames) {
    int64_t done = 0;
    while (done < frames) {
        if (at_ >= kBlock) {
            renderer_->renderBlock(l_, r_);
            renderer_->clearEvents();
            at_ = 0;
        }
        const int n = (int)std::min<int64_t>(kBlock - at_, frames - done);
        float* o = out + done * 2;
        for (int i = 0; i < n; ++i) {
            o[2 * i] = l_[at_ + i];
            o[2 * i + 1] = r_[at_ + i];
        }
        at_ += n;
        done += n;
    }
}

void floatToPcm16(const float* in, int64_t samples, int16_t* out, uint32_t& noise) {
    for (int64_t i = 0; i < samples; ++i) {
        // Triangular dither of one step, then round and clip.
        float x = in[i] * 32768.f + ditherNoise(noise) + ditherNoise(noise);
        if (!(x == x)) x = 0.f;   // not a number in, silence out
        x = x < -32768.f ? -32768.f : (x > 32767.f ? 32767.f : x);
        out[i] = (int16_t)(x < 0.f ? x - 0.5f : x + 0.5f);
    }
}

Project soloedProject(const Project& project, int track) {
    Project out = project;
    for (int t = 0; t < kTracks; ++t) {
        out.strips[(size_t)t].solo = false;
        out.strips[(size_t)t].mute = t != track;
    }
    return out;
}

uint32_t heardTracks(const Project& project) {
    uint32_t bits = 0;
    if (!project.arrangement) return bits;
    for (int t = 0; t < kTracks; ++t) {
        const std::shared_ptr<const TrackLane>& lane = project.arrangement->tracks[(size_t)t];
        if (!lane || (lane->clips.empty() && lane->regions.empty())) continue;
        if (heard(project, t)) bits |= 1u << t;
    }
    return bits;
}

}  // namespace nr
