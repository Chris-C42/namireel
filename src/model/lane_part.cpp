// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/lane_part.h"

#include <algorithm>
#include <cmath>

#include "model/chord_play.h"
#include "model/edit.h"
#include "model/music.h"

namespace nr {

namespace {

constexpr int kVelocity = 102;      // the play surfaces' 0.8
constexpr int kSlopVelocity = 25;   // LivePerformer::kSlopVelocity, of 127
constexpr int kSlopMs = 25;         // LivePerformer::kSlopMs

enum Choice : uint32_t { kLate = 1, kLoud = 2, kPick = 3 };

// 0 .. 65535, fixed for a track, a place, a note's number there, and what is chosen.
uint32_t roll(int track, int64_t tick, int index, Choice what) {
    uint64_t x = uint64_t(tick) * 0x9E3779B97F4A7C15ull + (uint64_t(uint32_t(track)) + 1u) * 0xD1B54A32D192ED03ull +
                 (uint64_t(uint32_t(index)) << 8 | uint64_t(what)) * 0xA24BAED4963EE407ull;
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 31;
    return uint32_t(x & 0xffffu);
}

struct Writer {
    Clip& clip;
    int track, slop;
    int64_t slopTicks;   // the latest a note may be

    // A note at `place`, `late` ticks after it by the strum, for `gate` ticks (0: no limit) but
    // no longer than until `end`.
    void add(int64_t place, int index, int64_t late, int64_t gate, int64_t end, int pitch) {
        if ((int)clip.notes.size() >= kMaxLanePartNotes) return;
        int velocity = kVelocity;
        if (slop > 0) {
            late += int64_t(roll(track, place, index, kLate)) * slopTicks / 65536;
            const int swing = int(roll(track, place, index, kLoud)) - 32768;
            velocity += swing * kSlopVelocity * slop / (32768 * 100);
        }
        const int64_t start = place + late;
        if (start >= end) return;   // the chord is over before the strum reaches it
        if (gate > 0) end = std::min(end, start + gate);
        Note n;
        n.start = int32_t(start);
        n.length = int32_t(end - start);
        n.pitch = uint8_t(pitch);
        n.velocity = uint8_t(clamp(velocity, 1, 127));
        clip.notes.push_back(n);
    }
};

// The place in the sequence (length len) of an arpeggio's step k, as LivePerformer::nextArpNote.
int arpPlace(ArpMode mode, int len, int k, int track, int64_t tick, int* last) {
    if (len <= 1) return 0;
    switch (mode) {
    case ArpMode::Down: return len - 1 - k % len;
    case ArpMode::UpDown: {
        const int period = 2 * len - 2, at = k % period;
        return at < len ? at : period - at;
    }
    case ArpMode::Random: {
        const uint32_t r = roll(track, tick, 0, kPick);
        int at;
        if (*last < 0) {
            at = int(r % uint32_t(len));
        } else {
            at = int(r % uint32_t(len - 1));   // any note but the last one
            if (at >= *last) ++at;
        }
        *last = at;
        return at;
    }
    default: return k % len;
    }
}

}  // namespace

std::shared_ptr<const Clip> lanePart(const Arrangement& a, const PerformSettings& settings, int octave, int track) {
    if (!settings.playLane || a.chords.empty()) return nullptr;
    const PerformSettings p = sanitized(settings);
    auto out = std::make_shared<Clip>();
    const double bpm = a.bpm > 0.0 ? clamp(a.bpm, kMinBpm, kMaxBpm) : 120.0;
    const int64_t tape = tapeLengthTicks(bpm);
    const int64_t milliBpm = int64_t(std::llround(bpm * 1000.0));
    // Milliseconds to ticks, in whole numbers.
    auto ticksOf = [&](int64_t ms) { return ms * milliBpm * kPPQ / (60000 * int64_t(1000)); };
    Writer w = {*out, track, int(p.slop), ticksOf(kSlopMs) * int64_t(p.slop) / 100};

    int prev[kMaxChordNotes] = {}, prevCount = 0;
    int place = 0;
    for (const ChordEvent& e : a.chords) {
        const int64_t from = std::max<int64_t>(e.start, 0), to = std::min(e.start + e.length, tape);
        if (to <= from) continue;
        Chord c = e.chord;
        c.octave = 0;   // the lane is harmony: the track's own octave places it, not the one the chord was played in
        const bool own = c.voicing != 0 || c.nudge[0] || c.nudge[1] || c.nudge[2] || c.nudge[3];
        if (p.lead && !own && prevCount > 0)
            c.voicing = int8_t(leadVoicing(c, a.root, a.scale, prev, prevCount, 0, 5));
        int notes[kMaxChordNotes];
        const int n = chordNotes(c, a.root, a.scale, notes);
        if (n <= 0) continue;
        for (int i = 0; i < n; ++i) prev[i] = notes[i];
        prevCount = n;
        for (int i = 0; i < n; ++i) notes[i] = foldToMidi(notes[i] + 12 * octave);
        const int count = sortedUniqueNotes(notes, n);

        if (p.arp == ArpMode::Off) {
            const bool down = p.strum == StrumMode::Down || (p.strum == StrumMode::Alternate && place % 2 == 1);
            for (int i = 0; i < count; ++i) {
                const int64_t late = p.strum == StrumMode::Off ? 0 : ticksOf(int64_t(p.strumMs) * i);
                w.add(from, i, late, 0, to, notes[down ? count - 1 - i : i]);
            }
        } else {
            int seq[kMaxChordNotes * kMaxArpOctaves];
            int len = 0;
            for (int o = 0; o < p.arpOctaves; ++o)
                for (int i = 0; i < count; ++i)
                    if (notes[i] + 12 * o <= 127) seq[len++] = notes[i] + 12 * o;
            // The first step with the chord, the rest on the tape's grid, the first of them at
            // least half a step later.
            const int64_t step = kArpRateTicks[p.arpRate];
            const int64_t gate = std::max<int64_t>(step * p.arpGate / 100, 1);
            int last = -1, k = 0;
            for (int64_t at = from; at < to; ++k) {
                const int64_t next = k == 0 ? (from + step / 2 + step - 1) / step * step : at + step;
                const int note = seq[arpPlace(p.arp, len, k, track, at, &last)];
                w.add(at, 0, 0, gate, std::min(to, next), note);
                at = next;
            }
        }
        out->length = to;
        ++place;
    }
    if (out->notes.empty()) return nullptr;
    std::stable_sort(out->notes.begin(), out->notes.end(), [](const Note& x, const Note& y) {
        return x.start != y.start ? x.start < y.start : x.pitch < y.pitch;
    });
    return out;
}

bool playsLaneIn(const Project& p, int track, int64_t tickFrom, int64_t tickTo) {
    if (track < 0 || track >= kTracks || !p.arrangement || !p.sounds[size_t(track)].perform.playLane) return false;
    for (const ChordEvent& e : p.arrangement->chords)
        if (e.start < tickTo && e.start + e.length > tickFrom) return true;
    return false;
}

int64_t laneEndTicks(const Project& p) {
    if (!p.arrangement || p.arrangement->chords.empty()) return 0;
    for (const Sound& s : p.sounds)
        if (s.perform.playLane) return p.arrangement->chords.back().start + p.arrangement->chords.back().length;
    return 0;
}

}  // namespace nr
