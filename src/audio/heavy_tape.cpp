// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/heavy_tape.h"

#include <cmath>
#include <memory>
#include <vector>

#include "audio/master_chain.h"

namespace nr {

namespace {

const int64_t kBar = (int64_t)kPPQ * 4;
const int32_t kSixteenth = kPPQ / 4;

ModuleState moduleAt(const ModuleRegistry& registry, const char* id) {
    ModuleState m;
    const ModuleInfo* info = registry.find(id);
    if (!info) return m;
    m.id = id;
    defaultParams(*info, m.params.data());
    return m;
}

// The module's first `count` parameters that modulation may move, as flat indices.
int movableParams(const ModuleRegistry& registry, const ModuleState& m, int* out, int count) {
    const ModuleInfo* info = registry.find(m.id.c_str());
    int n = 0;
    for (int i = 0; info && i < kParamsPerModule && n < count; ++i) {
        const ParamInfo* p = paramAt(*info, i);
        if (p && p->curve != ParamCurve::Stepped) out[n++] = i;
    }
    return n;
}

Note noteAt(int64_t start, int32_t length, int pitch, int velocity) {
    Note n;
    n.start = (int32_t)start;
    n.length = length;
    n.pitch = (uint8_t)pitch;
    n.velocity = (uint8_t)velocity;
    return n;
}

struct Builder {
    Project& p;
    std::shared_ptr<Arrangement> arr;
    std::shared_ptr<TrackLane> lanes[kTracks];

    explicit Builder(Project& project) : p(project), arr(std::make_shared<Arrangement>()) {
        for (int t = 0; t < kTracks; ++t) lanes[t] = std::make_shared<TrackLane>();
    }
    Clip& clip(int track, int64_t start, int64_t length) {
        auto c = std::make_shared<Clip>();
        c->id = p.nextId++;
        c->start = start;
        c->length = length;
        Clip* raw = c.get();
        lanes[track]->clips.push_back(c);
        return *raw;
    }
    void finish() {
        for (int t = 0; t < kTracks; ++t) arr->tracks[(size_t)t] = lanes[t];
        p.arrangement = arr;
    }
};

// Four bars of something tape-like to play back: two detuned decaying tones a beat, in stereo.
TakeId printedTake(TakeStore& takes, int64_t frames, double bpm) {
    std::vector<int16_t> pcm((size_t)frames * 2);
    const double beat = 60.0 / bpm * (double)kSampleRate;
    const double hz[4] = {220.0, 277.18, 329.63, 246.94};
    for (int64_t i = 0; i < frames; ++i) {
        const int64_t b = (int64_t)((double)i / beat);
        const double t = ((double)i - (double)b * beat) / (double)kSampleRate;
        const double env = std::exp(-t * 5.0) * 0.35;
        const double f = hz[b & 3];
        const double l = env * std::sin(6.283185307179586 * f * t);
        const double r = env * std::sin(6.283185307179586 * f * 1.004 * t + 0.3);
        pcm[(size_t)i * 2] = (int16_t)std::lround(l * 32767.0);
        pcm[(size_t)i * 2 + 1] = (int16_t)std::lround(r * 32767.0);
    }
    return takes.add(std::move(pcm));
}

}  // namespace

Project makeHeavyTape(const ModuleRegistry& registry, TakeStore& takes, const char* machine) {
    Project p;
    p.name = "heavy";
    Builder b(p);
    Arrangement& a = *b.arr;
    a.bpm = kHeavyTapeBpm;
    a.machine = machine ? machine : "nami.clean";
    a.loop = true;
    a.loopIn = 0;
    a.loopOut = kBar * kHeavyTapeBars;

    // 1: Halyard, six-note chords, one a bar.
    {
        Sound& s = p.sounds[0];
        s.name = "chords";
        s.instrument = moduleAt(registry, "nami.halyard");
        s.fx[0] = moduleAt(registry, "nami.cove");
        s.fx[1] = moduleAt(registry, "nami.grotto");
        static const int kChords[4][6] = {
            {45, 52, 57, 60, 64, 69}, {41, 48, 53, 57, 60, 65}, {36, 43, 48, 52, 55, 64}, {43, 50, 55, 59, 62, 67}};
        for (int bar = 0; bar < kHeavyTapeBars; ++bar) {
            Clip& c = b.clip(0, bar * kBar, kBar);
            for (int k = 0; k < 6; ++k) c.notes.push_back(noteAt(0, (int32_t)kBar - 60, kChords[bar & 3][k], 84 + 3 * k));
        }
    }
    // 2: Halyard, seven-note chords, two a bar, with a Buoy on the instrument.
    {
        Sound& s = p.sounds[1];
        s.name = "sevens";
        s.surface = PlaySurface::Chords;
        s.instrument = moduleAt(registry, "nami.halyard");
        s.fx[0] = moduleAt(registry, "nami.swell");
        s.fx[1] = moduleAt(registry, "nami.grotto");
        s.mod = moduleAt(registry, "nami.buoy");
        int idx[2];
        const int n = movableParams(registry, s.instrument, idx, 2);
        if (n > 0) s.instrument.depth[(size_t)idx[0]] = 0.3f;
        if (n > 1) s.instrument.depth[(size_t)idx[1]] = -0.2f;
        static const int kSevens[4][7] = {{57, 60, 64, 67, 71, 74, 76},
                                          {53, 57, 60, 64, 67, 69, 72},
                                          {48, 52, 55, 59, 62, 64, 67},
                                          {55, 59, 62, 65, 69, 71, 74}};
        for (int bar = 0; bar < kHeavyTapeBars; ++bar) {
            Clip& c = b.clip(1, bar * kBar, kBar);
            for (int half = 0; half < 2; ++half)
                for (int k = 0; k < 7; ++k)
                    c.notes.push_back(noteAt(half * (kBar / 2), (int32_t)(kBar / 2) - 40, kSevens[(bar + half) & 3][k], 78 + 4 * k));
        }
    }
    // 3: Tide, a line in eighths with glides.
    {
        Sound& s = p.sounds[2];
        s.name = "line";
        s.instrument = moduleAt(registry, "nami.tide");
        s.fx[0] = moduleAt(registry, "nami.grotto");
        s.fx[1] = moduleAt(registry, "nami.swell");
        static const int kLine[8] = {69, 72, 76, 74, 72, 67, 64, 67};
        for (int half = 0; half < 2; ++half) {
            Clip& c = b.clip(2, half * 4 * kBar, 4 * kBar);
            for (int i = 0; i < 32; ++i) {
                Note n = noteAt(i * (kPPQ / 2), kPPQ / 2 - 20, kLine[i & 7] + (i & 8 ? 12 : 0), 96);
                n.glide = (i % 4) == 3;
                c.notes.push_back(n);
            }
        }
    }
    // 4: Shingle, a full pattern: kick, snare, hats in sixteenths, a few more pads.
    {
        Sound& s = p.sounds[3];
        s.name = "drums";
        s.surface = PlaySurface::Pads;
        s.instrument = moduleAt(registry, "nami.shingle");
        s.fx[0] = moduleAt(registry, "nami.sluice");
        s.fx[1] = moduleAt(registry, "nami.grotto");
        Clip& c = b.clip(3, 0, kBar * kHeavyTapeBars);
        c.drum = true;
        for (int step = 0; step < 16 * kHeavyTapeBars; ++step) {
            const int32_t at = step * kSixteenth;
            const int in = step & 15;
            if (in % 4 == 0) c.notes.push_back(noteAt(at, kSixteenth, 36, 118));
            if (in == 4 || in == 12) c.notes.push_back(noteAt(at, kSixteenth, 38, 110));
            c.notes.push_back(noteAt(at, kSixteenth / 2, 42, in % 2 ? 70 : 96));
            if (in == 10) c.notes.push_back(noteAt(at, kSixteenth, 46, 90));
            if (in == 15) c.notes.push_back(noteAt(at, kSixteenth, 45, 84));
        }
    }
    // 5: Tide, a sixteen-step pattern with locks under two Buoys, then four bars of tape.
    {
        Sound& s = p.sounds[4];
        s.name = "steps";
        s.instrument = moduleAt(registry, "nami.tide");
        s.mod = moduleAt(registry, "nami.buoy");
        s.modB = moduleAt(registry, "nami.buoy");
        int idx[3];
        const int n = movableParams(registry, s.instrument, idx, 3);
        if (n > 0) s.instrument.depth[(size_t)idx[0]] = 0.25f;
        if (n > 1) s.instrument.depthB[(size_t)idx[1]] = 0.2f;
        int own[1];
        if (movableParams(registry, s.mod, own, 1) > 0) s.mod.depthB[(size_t)own[0]] = 0.3f;   // B moves A's rate
        Clip& c = b.clip(4, 0, 4 * kBar);
        c.steps = 16;
        c.loopLength = 16 * kSixteenth;
        static const int kSteps[16] = {45, -1, 57, 45, -1, 52, 57, -1, 45, 60, -1, 57, 52, -1, 64, 57};
        for (int i = 0; i < 16; ++i)
            if (kSteps[i] >= 0) c.notes.push_back(noteAt(i * kSixteenth, kSixteenth - 10, kSteps[i], 100));
        if (n > 2) {
            AutoLane lane;
            lane.slot = 0;
            lane.param = (uint8_t)idx[2];
            lane.points = {{0, 0.2f}, {4 * kSixteenth, 0.7f}, {8 * kSixteenth, kNoLock}, {12 * kSixteenth, 0.5f}};
            c.lanes.push_back(lane);
        }
        const int64_t barFrames = ticksToFrames(kBar, a.bpm);
        Region r;
        r.id = p.nextId++;
        r.take = printedTake(takes, 4 * barFrames, a.bpm);
        r.start = 4 * barFrames;
        r.offset = 0;
        r.length = 4 * barFrames;
        b.lanes[4]->regions.push_back(r);
    }
    // 6: Shingle, sparse.
    {
        Sound& s = p.sounds[5];
        s.name = "kit two";
        s.surface = PlaySurface::Pads;
        s.instrument = moduleAt(registry, "nami.shingle");
        Clip& c = b.clip(5, 0, kBar * kHeavyTapeBars);
        c.drum = true;
        for (int beat = 0; beat < 4 * kHeavyTapeBars; ++beat) {
            c.notes.push_back(noteAt(beat * kPPQ + kPPQ / 2, kSixteenth, 39 + (beat % 3), 92));
            if (beat % 4 == 3) c.notes.push_back(noteAt(beat * kPPQ + 3 * kSixteenth, kSixteenth, 49, 100));
        }
    }
    // 7: Tide, a held pad.
    {
        Sound& s = p.sounds[6];
        s.name = "pad";
        s.instrument = moduleAt(registry, "nami.tide");
        for (int half = 0; half < 2; ++half) {
            Clip& c = b.clip(6, half * 4 * kBar, 4 * kBar);
            static const int kPad[2][3] = {{57, 64, 72}, {53, 60, 69}};
            for (int k = 0; k < 3; ++k) c.notes.push_back(noteAt(0, (int32_t)(4 * kBar) - 120, kPad[half][k], 80));
        }
    }
    // 8: Tide, a run of sixteenths.
    {
        Sound& s = p.sounds[7];
        s.name = "run";
        s.instrument = moduleAt(registry, "nami.tide");
        Clip& c = b.clip(7, 0, kBar * kHeavyTapeBars);
        static const int kRun[8] = {81, 84, 88, 84, 79, 84, 88, 91};
        for (int i = 0; i < 16 * kHeavyTapeBars; ++i) c.notes.push_back(noteAt(i * kSixteenth, kSixteenth - 20, kRun[i & 7], 88));
    }
    b.finish();

    // The mixer: four tracks into both sends, a little EQ, the compressor working.
    const float levels[kTracks] = {0.62f, 0.6f, 0.5f, 0.66f, 0.6f, 0.55f, 0.5f, 0.45f};
    const float pans[kTracks] = {0.42f, 0.58f, 0.5f, 0.5f, 0.35f, 0.65f, 0.5f, 0.7f};
    for (int t = 0; t < kTracks; ++t) {
        p.strips[(size_t)t].level = levels[t];
        p.strips[(size_t)t].pan = pans[t];
        if (t < 4) {
            p.strips[(size_t)t].send[0] = 0.45f;
            p.strips[(size_t)t].send[1] = 0.3f;
        }
    }
    setNewTapeSends(p.master, registry);
    p.master.eq[0] = 0.58f;
    p.master.eq[2] = 0.56f;
    p.master.comp[0] = 0.6f;
    p.master.comp[1] = 0.45f;
    return p;
}

}  // namespace nr
