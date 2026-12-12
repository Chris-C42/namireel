// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/edit.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "model/compare.h"
#include "model/music.h"
#include "model/pattern.h"

namespace nr {

namespace {

using ClipPtr = std::shared_ptr<const Clip>;
using LanePtr = std::shared_ptr<const TrackLane>;

// Positions and lengths from callers are limited to this before any arithmetic, so sums of
// two of them can never overflow.
constexpr int64_t kHuge = int64_t(1) << 50;

int64_t lim(int64_t v) { return clamp<int64_t>(v, -kHuge, kHuge); }

bool validTrack(int t) { return t >= 0 && t < kTracks; }

double safeBpm(double bpm) {
    if (!(bpm == bpm)) return 120.0;
    return clamp(bpm, kMinBpm, kMaxBpm);
}

// One empty lane shared by every empty track of every arrangement. It is never changed.
const LanePtr& emptyLane() {
    static const LanePtr lane = std::make_shared<TrackLane>();
    return lane;
}

// A copy to edit. Mends the two things that would make every later step unsafe: null tracks
// and a tempo no tape length can be worked out from.
std::shared_ptr<Arrangement> clone(const Arrangement& a) {
    auto out = std::make_shared<Arrangement>(a);
    for (LanePtr& t : out->tracks) {
        if (!t) t = emptyLane();
    }
    out->bpm = safeBpm(a.bpm);
    return out;
}

void setLane(Arrangement& a, int track, TrackLane&& lane) {
    a.tracks[track] = std::make_shared<TrackLane>(std::move(lane));
}

// Used where a carve can only trim, never split, so no id is ever asked for.
struct NoIds : IdSource {
    uint32_t newId() override { return 0; }
};

// ---- notes and automation ----

// Limits a note to its clip. False when it starts outside the clip.
bool fitNote(Note& n, int64_t clipLength) {
    if (n.start < 0 || int64_t(n.start) >= clipLength) return false;
    const int64_t room = clipLength - n.start;
    if (n.length < 1) n.length = 1;
    if (int64_t(n.length) > room) n.length = int32_t(room);
    if (n.pitch > 127) n.pitch = 127;
    n.velocity = clamp<uint8_t>(n.velocity, 1, 127);
    if (n.chance > 100) n.chance = 100;
    if (n.ratchet < 1) n.ratchet = 1;
    return true;
}

bool noteStartsBefore(const Note& a, const Note& b) { return a.start < b.start; }

void sortNotes(std::vector<Note>& notes) {
    if (!std::is_sorted(notes.begin(), notes.end(), noteStartsBefore)) {
        std::stable_sort(notes.begin(), notes.end(), noteStartsBefore);
    }
}

// Adds a note to a sorted list after any others with the same start. A note already there
// with the same start and pitch is replaced. Returns the new note's index.
int insertNote(std::vector<Note>& notes, const Note& n) {
    auto range = std::equal_range(notes.begin(), notes.end(), n, noteStartsBefore);
    size_t lo = size_t(range.first - notes.begin());
    size_t hi = size_t(range.second - notes.begin());
    for (size_t i = lo; i < hi;) {
        if (notes[i].pitch == n.pitch) {
            notes.erase(notes.begin() + long(i));
            --hi;
        } else {
            ++i;
        }
    }
    notes.insert(notes.begin() + long(hi), n);
    return int(hi);
}

bool pointBefore(const AutoPoint& a, const AutoPoint& b) { return a.tick < b.tick; }

void tidyLane(AutoLane& lane, int64_t clipLength) {
    if (lane.slot > 3) lane.slot = 3;
    if (lane.param >= kParamsPerModule) lane.param = uint8_t(kParamsPerModule - 1);
    const int64_t last = std::min<int64_t>(clipLength, INT32_MAX);
    for (AutoPoint& p : lane.points) {
        p.tick = int32_t(clamp<int64_t>(p.tick, 0, last));
        // kNoLock is a pattern step without a lock: it means something, so it stays.
        if (p.value != kNoLock) p.value = (p.value == p.value) ? clamp(p.value, 0.f, 1.f) : 0.f;
    }
    if (!std::is_sorted(lane.points.begin(), lane.points.end(), pointBefore)) {
        std::stable_sort(lane.points.begin(), lane.points.end(), pointBefore);
    }
}

// Makes a clip's contents obey the rules. The clip's length must already be > 0.
void tidyClip(Clip& c) {
    if (c.loopLength < 0) c.loopLength = 0;
    size_t kept = 0;
    for (size_t i = 0; i < c.notes.size(); ++i) {
        Note n = c.notes[i];
        if (fitNote(n, c.length)) c.notes[kept++] = n;
    }
    c.notes.resize(kept);
    sortNotes(c.notes);
    for (AutoLane& lane : c.lanes) tidyLane(lane, c.length);
}

// The lane's value at a tick: straight lines between points, held flat outside them. Where
// two points share a tick (a step), the later one counts. The lane must have points.
float laneValueAt(const AutoLane& lane, int64_t tick) {
    const std::vector<AutoPoint>& p = lane.points;
    if (tick < p.front().tick) return p.front().value;
    if (tick >= p.back().tick) return p.back().value;
    // First point after the tick; the one before it is at or before the tick.
    size_t hi = 1;
    {
        size_t lo = 0, end = p.size();
        while (lo < end) {
            const size_t mid = (lo + end) / 2;
            if (int64_t(p[mid].tick) <= tick) lo = mid + 1; else end = mid;
        }
        hi = lo;
    }
    const AutoPoint& b = p[hi];
    const AutoPoint& a = p[hi - 1];
    if (b.tick == a.tick) return a.value;
    if (a.value == kNoLock || b.value == kNoLock) return a.value;   // nothing lies between a value and none
    const double f = double(tick - a.tick) / double(b.tick - a.tick);
    return float(double(a.value) + (double(b.value) - double(a.value)) * f);
}

// The value just before a tick: at a step, the earlier point counts.
float laneValueBefore(const AutoLane& lane, int64_t tick) {
    for (const AutoPoint& p : lane.points) {
        if (int64_t(p.tick) == tick) return p.value;
    }
    return laneValueAt(lane, tick);
}

// The part of a lane between ticks a and b (clip time), moved so that a becomes 0. Points are
// added at the cut edges so the curve between them is unchanged. a may be negative.
AutoLane sliceLane(const AutoLane& lane, int64_t a, int64_t b) {
    AutoLane out;
    out.slot = lane.slot;
    out.param = lane.param;
    if (lane.points.empty()) return out;
    bool before = false, after = false, atA = false, atB = false;
    for (const AutoPoint& p : lane.points) {
        if (p.tick < a) before = true;
        if (p.tick > b) after = true;
        if (p.tick == a) atA = true;
        if (p.tick == b) atB = true;
    }
    if (before && !atA) out.points.push_back({0, laneValueAt(lane, a)});
    for (const AutoPoint& p : lane.points) {
        if (p.tick >= a && p.tick <= b) out.points.push_back({int32_t(p.tick - a), p.value});
    }
    if (after && !atB) out.points.push_back({int32_t(b - a), laneValueBefore(lane, b)});
    return out;
}

// A looping lane turned so that it starts at tick r of the loop (0 < r < loopLength). Played
// as a loop, the result gives the values the original gave from tick r on.
AutoLane rotateLane(const AutoLane& lane, int64_t r, int64_t loopLength) {
    AutoLane out;
    out.slot = lane.slot;
    out.param = lane.param;
    if (lane.points.empty()) return out;
    const float atR = laneValueAt(lane, r);
    const float endOfLoop = laneValueBefore(lane, loopLength);
    const float startOfLoop = laneValueAt(lane, 0);
    out.points.push_back({0, atR});
    for (const AutoPoint& p : lane.points) {
        if (p.tick > r && p.tick < loopLength) out.points.push_back({int32_t(p.tick - r), p.value});
    }
    // The seam: where the old loop ended and began again.
    out.points.push_back({int32_t(loopLength - r), endOfLoop});
    if (startOfLoop != endOfLoop) out.points.push_back({int32_t(loopLength - r), startOfLoop});
    for (const AutoPoint& p : lane.points) {
        if (p.tick > 0 && p.tick < r) out.points.push_back({int32_t(p.tick + loopLength - r), p.value});
    }
    out.points.push_back({int32_t(loopLength), laneValueBefore(lane, r)});
    return out;
}

int64_t floorMod(int64_t a, int64_t b) {
    const int64_t m = a % b;
    return m < 0 ? m + b : m;
}

// ---- cutting clips and regions ----

// The clip `c` given new edges [from, to) on the tape, as a clip with the given id. Contents
// stay where they are on the tape; what falls outside the new edges is dropped, and notes
// that would ring past the new end are shortened. `from` may lie before the clip's start.
//
// A looping clip (0 < loopLength < length) has no fixed place for its contents, so its loop
// is turned instead: the new clip starts at the point in the loop that used to play at `from`.
Clip reframeClip(const Clip& c, int64_t from, int64_t to, uint32_t id) {
    Clip out;
    out.id = id;
    out.start = from;
    out.length = to - from;
    out.loopLength = c.loopLength;
    out.followChords = c.followChords;
    out.drum = c.drum;
    out.steps = c.steps;

    const int64_t shift = from - c.start;
    const int64_t len = out.length;
    const bool looping = c.loopLength > 0 && int64_t(c.loopLength) < c.length;

    if (!looping) {
        out.notes.reserve(c.notes.size());
        for (const Note& n : c.notes) {
            const int64_t s = int64_t(n.start) - shift;
            if (s < 0 || s >= len) continue;
            Note m = n;
            m.start = int32_t(s);
            if (int64_t(m.length) > len - s) m.length = int32_t(len - s);
            out.notes.push_back(m);
        }
        out.lanes.reserve(c.lanes.size());
        for (const AutoLane& lane : c.lanes) out.lanes.push_back(sliceLane(lane, shift, shift + len));
        return out;
    }

    const int64_t loop = c.loopLength;
    const int64_t r = floorMod(shift, loop);
    std::vector<Note> turned;
    if (r == 0) {
        turned = c.notes;
    } else {
        // Notes from r to the loop's end come first, then the ones before r. Notes beyond the
        // loop were never heard and are dropped.
        turned.reserve(c.notes.size());
        for (const Note& n : c.notes) {
            if (n.start >= r && n.start < loop) {
                Note m = n;
                m.start = int32_t(n.start - r);
                turned.push_back(m);
            }
        }
        for (const Note& n : c.notes) {
            if (n.start < r) {
                Note m = n;
                m.start = int32_t(n.start + loop - r);
                turned.push_back(m);
            }
        }
    }
    out.notes.reserve(turned.size());
    for (Note m : turned) {
        if (int64_t(m.start) >= len) continue;
        if (int64_t(m.length) > len - m.start) m.length = int32_t(len - m.start);
        out.notes.push_back(m);
    }
    out.lanes.reserve(c.lanes.size());
    for (const AutoLane& lane : c.lanes) {
        out.lanes.push_back(sliceLane(r == 0 ? lane : rotateLane(lane, r, loop), 0, len));
    }
    return out;
}

// The region `r` given new edges [from, to) on the tape. The audio under each tape frame
// stays the same, so the offset into the take follows the edge that moved.
Region reframeRegion(const Region& r, int64_t from, int64_t to, uint32_t id) {
    const int64_t front = from - r.start;                   // frames taken off the front
    const int64_t back = (r.start + r.length) - to;         // frames taken off the back
    Region out = r;
    out.id = id;
    out.start = from;
    out.length = to - from;
    // A reversed region plays its take span backwards, so the tape's front is the span's end.
    out.offset = r.reversed ? r.offset + back : r.offset + front;
    return out;
}

// Clears [a, b) in a sorted clip list. A clip that sticks out on one side is trimmed; one
// that sticks out on both is cut in two and its right piece gets a new id. Returns whether
// anything changed.
bool carveClips(std::vector<ClipPtr>& list, int64_t a, int64_t b, IdSource& ids) {
    if (a >= b) return false;
    bool touched = false;
    for (const ClipPtr& p : list) {
        if (!p || (p->start < b && p->start + p->length > a)) { touched = true; break; }
    }
    if (!touched) return false;

    std::vector<ClipPtr> out;
    out.reserve(list.size() + 1);
    for (const ClipPtr& p : list) {
        if (!p) continue;
        const int64_t s = p->start, e = p->start + p->length;
        if (e <= a || s >= b) {
            out.push_back(p);
            continue;
        }
        const bool left = s < a, right = e > b;
        if (left) out.push_back(std::make_shared<Clip>(reframeClip(*p, s, a, p->id)));
        if (right) out.push_back(std::make_shared<Clip>(reframeClip(*p, b, e, left ? ids.newId() : p->id)));
    }
    list.swap(out);
    return true;
}

bool carveRegions(std::vector<Region>& list, int64_t a, int64_t b, IdSource& ids) {
    if (a >= b) return false;
    bool touched = false;
    for (const Region& r : list) {
        if (r.start < b && r.start + r.length > a) { touched = true; break; }
    }
    if (!touched) return false;

    std::vector<Region> out;
    out.reserve(list.size() + 1);
    for (const Region& r : list) {
        const int64_t s = r.start, e = r.start + r.length;
        if (e <= a || s >= b) {
            out.push_back(r);
            continue;
        }
        const bool left = s < a, right = e > b;
        if (left) out.push_back(reframeRegion(r, s, a, r.id));
        if (right) out.push_back(reframeRegion(r, b, e, left ? ids.newId() : r.id));
    }
    list.swap(out);
    return true;
}

void placeClip(std::vector<ClipPtr>& list, ClipPtr clip) {
    size_t i = 0;
    while (i < list.size() && list[i]->start < clip->start) ++i;
    list.insert(list.begin() + long(i), std::move(clip));
}

void placeRegion(std::vector<Region>& list, const Region& region) {
    size_t i = 0;
    while (i < list.size() && list[i].start < region.start) ++i;
    list.insert(list.begin() + long(i), region);
}

struct Found {
    int track = -1;
    int index = -1;
    explicit operator bool() const { return track >= 0; }
};

Found findClip(const Arrangement& a, uint32_t id) {
    Found f;
    if (id == 0) return f;
    for (int t = 0; t < kTracks; ++t) {
        if (!a.tracks[t]) continue;
        const auto& clips = a.tracks[t]->clips;
        for (size_t i = 0; i < clips.size(); ++i) {
            if (clips[i] && clips[i]->id == id) {
                f.track = t;
                f.index = int(i);
                return f;
            }
        }
    }
    return f;
}

Found findRegion(const Arrangement& a, uint32_t id) {
    Found f;
    if (id == 0) return f;
    for (int t = 0; t < kTracks; ++t) {
        if (!a.tracks[t]) continue;
        const auto& regions = a.tracks[t]->regions;
        for (size_t i = 0; i < regions.size(); ++i) {
            if (regions[i].id == id) {
                f.track = t;
                f.index = int(i);
                return f;
            }
        }
    }
    return f;
}

// Cuts a clip (already tidy) to the tape and puts it into a lane, clearing the ground first.
// False when no part of it lies on the tape.
bool laneInsertClip(TrackLane& lane, Clip clip, int64_t tape, IdSource& ids) {
    if (clip.length <= 0) return false;
    const int64_t from = std::max<int64_t>(clip.start, 0);
    const int64_t to = std::min(clip.start + clip.length, tape);
    if (from >= to) return false;
    if (from != clip.start || to != clip.start + clip.length) clip = reframeClip(clip, from, to, clip.id);
    carveClips(lane.clips, from, to, ids);
    placeClip(lane.clips, std::make_shared<Clip>(std::move(clip)));
    return true;
}

bool laneInsertRegion(TrackLane& lane, Region region, IdSource& ids) {
    if (region.length <= 0) return false;
    const int64_t from = std::max<int64_t>(region.start, 0);
    const int64_t to = std::min(region.start + region.length, kTapeFrames);
    if (from >= to) return false;
    if (from != region.start || to != region.start + region.length) {
        region = reframeRegion(region, from, to, region.id);
    }
    carveRegions(lane.regions, from, to, ids);
    placeRegion(lane.regions, region);
    return true;
}

float tidyGain(float gain) {
    if (!(gain == gain)) return 1.f;
    return clamp(gain, 0.f, kMaxRegionGain);
}

// Brings a caller's region into a safe shape. False when there is nothing to place.
bool tidyRegion(Region& r) {
    if (r.take == 0 || r.length <= 0) return false;
    r.start = lim(r.start);
    r.offset = lim(r.offset);
    r.length = std::min(r.length, kHuge);
    r.gain = tidyGain(r.gain);
    if (r.offset < 0) {
        // There is no audio before the take begins. Forwards that gap is at the region's
        // front; reversed it is at the back.
        const int64_t gap = -r.offset;
        if (gap >= r.length) return false;
        if (!r.reversed) r.start += gap;
        r.length -= gap;
        r.offset = 0;
    }
    return true;
}

// ---- chord lane ----

bool carveChords(std::vector<ChordEvent>& list, int64_t a, int64_t b) {
    if (a >= b) return false;
    bool touched = false;
    for (const ChordEvent& e : list) {
        if (e.start < b && e.start + e.length > a) { touched = true; break; }
    }
    if (!touched) return false;
    std::vector<ChordEvent> out;
    out.reserve(list.size() + 1);
    for (const ChordEvent& e : list) {
        const int64_t s = e.start, end = e.start + e.length;
        if (end <= a || s >= b) {
            out.push_back(e);
            continue;
        }
        if (s < a) {
            ChordEvent left = e;
            left.length = a - s;
            out.push_back(left);
        }
        if (end > b) {
            ChordEvent right = e;
            right.start = b;
            right.length = end - b;
            out.push_back(right);
        }
    }
    list.swap(out);
    return true;
}

// After the tempo drops, the tape holds fewer ticks: trim whatever now hangs over the end.
void fitToTape(Arrangement& a) {
    const int64_t tape = tapeLengthTicks(a.bpm);
    NoIds none;
    for (int t = 0; t < kTracks; ++t) {
        const TrackLane& lane = *a.tracks[t];
        if (lane.clips.empty()) continue;
        const Clip& last = *lane.clips.back();
        if (last.start + last.length <= tape) continue;
        TrackLane copy = lane;
        carveClips(copy.clips, tape, kHuge * 4, none);
        setLane(a, t, std::move(copy));
    }
    carveChords(a.chords, tape, kHuge * 4);
    while (!a.markers.empty() && a.markers.back() > tape) a.markers.pop_back();
    a.loopIn = clamp<int64_t>(a.loopIn, 0, tape);
    a.loopOut = clamp<int64_t>(a.loopOut, a.loopIn, tape);
    if (a.loopOut <= a.loopIn) a.loop = false;
}

std::vector<char> selectionMask(size_t count, const std::vector<int>* indexes) {
    std::vector<char> mask(count, indexes ? 0 : 1);
    if (indexes) {
        for (int i : *indexes) {
            if (i >= 0 && size_t(i) < count) mask[size_t(i)] = 1;
        }
    }
    return mask;
}

bool fail(std::string* why, const std::string& message) {
    if (why) *why = message;
    return false;
}

std::string where(int track, const char* kind, size_t index) {
    return "track " + std::to_string(track) + " " + kind + " " + std::to_string(index) + ": ";
}

}  // namespace

// ---- basics ----

ArrangementPtr emptyArrangement() {
    auto a = std::make_shared<Arrangement>();
    for (LanePtr& t : a->tracks) t = emptyLane();
    return a;
}

int64_t tapeLengthTicks(double bpm) { return framesToTicks(kTapeFrames, safeBpm(bpm)); }

bool validate(const Arrangement& a, std::string* why) {
    if (!(a.bpm >= kMinBpm && a.bpm <= kMaxBpm)) return fail(why, "tempo out of range");
    if (a.sigNum < 1 || a.sigNum > 32) return fail(why, "time signature numerator out of range");
    if (a.sigDen < 1 || a.sigDen > 32 || (a.sigDen & (a.sigDen - 1)) != 0) {
        return fail(why, "time signature denominator is not 1, 2, 4, 8, 16 or 32");
    }
    if (a.root > 11) return fail(why, "root out of range");
    if (a.scale >= scaleCount()) return fail(why, "scale out of range");
    if (!(a.swing >= 0.f && a.swing <= 1.f)) return fail(why, "swing out of range");

    const int64_t tape = tapeLengthTicks(a.bpm);
    if (a.loopIn < 0 || a.loopOut < a.loopIn || a.loopOut > tape) return fail(why, "loop points off the tape or out of order");
    if (a.loop && a.loopOut <= a.loopIn) return fail(why, "loop is on but empty");

    std::vector<uint32_t> clipIds, regionIds;
    for (int t = 0; t < kTracks; ++t) {
        if (!a.tracks[t]) return fail(why, "track " + std::to_string(t) + " is null");
        const TrackLane& lane = *a.tracks[t];

        int64_t prevEnd = 0;
        for (size_t i = 0; i < lane.clips.size(); ++i) {
            const std::string at = where(t, "clip", i);
            if (!lane.clips[i]) return fail(why, at + "null");
            const Clip& c = *lane.clips[i];
            if (c.id == 0) return fail(why, at + "id is 0");
            if (c.length <= 0) return fail(why, at + "length is not positive");
            if (c.start < 0 || c.start > tape || c.length > tape - c.start) return fail(why, at + "off the tape");
            if (c.start < prevEnd) return fail(why, at + "overlaps the clip before it or is out of order");
            if (c.loopLength < 0) return fail(why, at + "negative loop length");
            prevEnd = c.start + c.length;
            clipIds.push_back(c.id);

            int32_t prevStart = 0;
            for (size_t k = 0; k < c.notes.size(); ++k) {
                const Note& n = c.notes[k];
                const std::string note = at + "note " + std::to_string(k) + " ";
                if (n.start < 0 || int64_t(n.start) >= c.length) return fail(why, note + "starts outside the clip");
                if (n.start < prevStart) return fail(why, note + "is out of order");
                if (n.length < 1 || int64_t(n.length) > c.length - n.start) return fail(why, note + "has a bad length");
                if (n.pitch > 127) return fail(why, note + "pitch above 127");
                if (n.velocity < 1 || n.velocity > 127) return fail(why, note + "velocity outside 1..127");
                if (n.chance > 100) return fail(why, note + "chance above 100");
                if (n.ratchet < 1) return fail(why, note + "ratchet is 0");
                prevStart = n.start;
            }
            for (size_t k = 0; k < c.lanes.size(); ++k) {
                const AutoLane& l = c.lanes[k];
                const std::string label = at + "automation " + std::to_string(k) + " ";
                if (l.slot > 3) return fail(why, label + "slot above 3");
                if (l.param >= kParamsPerModule) return fail(why, label + "parameter out of range");
                int32_t prevTick = 0;
                for (const AutoPoint& p : l.points) {
                    if (p.tick < 0 || int64_t(p.tick) > c.length) return fail(why, label + "point outside the clip");
                    if (p.tick < prevTick) return fail(why, label + "points out of order");
                    if (!((p.value >= 0.f && p.value <= 1.f) || p.value == kNoLock)) return fail(why, label + "value outside 0..1");
                    prevTick = p.tick;
                }
            }
        }

        prevEnd = 0;
        for (size_t i = 0; i < lane.regions.size(); ++i) {
            const std::string at = where(t, "region", i);
            const Region& r = lane.regions[i];
            if (r.id == 0) return fail(why, at + "id is 0");
            if (r.take == 0) return fail(why, at + "has no take");
            if (r.length <= 0) return fail(why, at + "length is not positive");
            if (r.start < 0 || r.start > kTapeFrames || r.length > kTapeFrames - r.start) return fail(why, at + "off the tape");
            if (r.start < prevEnd) return fail(why, at + "overlaps the region before it or is out of order");
            if (r.offset < 0) return fail(why, at + "negative offset");
            if (!(r.gain >= 0.f && r.gain <= kMaxRegionGain)) return fail(why, at + "gain out of range");
            prevEnd = r.start + r.length;
            regionIds.push_back(r.id);
        }
    }

    std::sort(clipIds.begin(), clipIds.end());
    if (std::adjacent_find(clipIds.begin(), clipIds.end()) != clipIds.end()) return fail(why, "two clips share an id");
    std::sort(regionIds.begin(), regionIds.end());
    if (std::adjacent_find(regionIds.begin(), regionIds.end()) != regionIds.end()) return fail(why, "two regions share an id");

    int64_t prevEnd = 0;
    for (size_t i = 0; i < a.chords.size(); ++i) {
        const ChordEvent& e = a.chords[i];
        const std::string at = "chord " + std::to_string(i) + ": ";
        if (e.length <= 0) return fail(why, at + "length is not positive");
        if (e.start < 0 || e.start > tape || e.length > tape - e.start) return fail(why, at + "off the tape");
        if (e.start < prevEnd) return fail(why, at + "overlaps the chord before it or is out of order");
        prevEnd = e.start + e.length;
    }

    int64_t prevMarker = -1;
    for (int64_t m : a.markers) {
        if (m < 0 || m > tape) return fail(why, "a marker is off the tape");
        if (m <= prevMarker) return fail(why, "markers are out of order or doubled");
        prevMarker = m;
    }
    return true;
}

// ---- clips ----

ArrangementPtr insertClip(const Arrangement& a, int track, Clip clip, IdSource& ids) {
    auto out = clone(a);
    if (!validTrack(track) || clip.length <= 0) return out;
    const int64_t tape = tapeLengthTicks(out->bpm);
    clip.start = lim(clip.start);
    clip.length = std::min(clip.length, kHuge);
    if (clip.start >= tape || clip.start + clip.length <= 0) return out;

    if (clip.id == 0 || findClip(a, clip.id)) clip.id = ids.newId();
    tidyClip(clip);
    TrackLane lane = *out->tracks[track];
    if (!laneInsertClip(lane, std::move(clip), tape, ids)) return out;
    setLane(*out, track, std::move(lane));
    return out;
}

ArrangementPtr removeClip(const Arrangement& a, uint32_t id) {
    auto out = clone(a);
    const Found f = findClip(a, id);
    if (!f) return out;
    TrackLane lane = *out->tracks[f.track];
    lane.clips.erase(lane.clips.begin() + f.index);
    setLane(*out, f.track, std::move(lane));
    return out;
}

ArrangementPtr replaceClip(const Arrangement& a, uint32_t id, Clip clip, IdSource& ids) {
    auto out = clone(a);
    const Found f = findClip(a, id);
    if (!f || clip.length <= 0) return out;
    const int64_t tape = tapeLengthTicks(out->bpm);
    clip.id = id;
    clip.start = lim(clip.start);
    clip.length = std::min(clip.length, kHuge);
    if (clip.start >= tape || clip.start + clip.length <= 0) return out;

    tidyClip(clip);
    // A note edit that changed nothing (a bad index, say) must not look like a change.
    if (equal(clip, *out->tracks[f.track]->clips[size_t(f.index)])) return out;
    TrackLane lane = *out->tracks[f.track];
    lane.clips.erase(lane.clips.begin() + f.index);
    laneInsertClip(lane, std::move(clip), tape, ids);
    setLane(*out, f.track, std::move(lane));
    return out;
}

ArrangementPtr moveClip(const Arrangement& a, uint32_t id, int toTrack, int64_t toStart, IdSource& ids) {
    auto out = clone(a);
    const Found f = findClip(a, id);
    if (!f || !validTrack(toTrack)) return out;
    const ClipPtr old = out->tracks[f.track]->clips[size_t(f.index)];
    const int64_t tape = tapeLengthTicks(out->bpm);
    const int64_t start = clamp<int64_t>(lim(toStart), 0, std::max<int64_t>(0, tape - old->length));
    if (toTrack == f.track && start == old->start) return out;

    ClipPtr moved = old;
    if (start != old->start) {
        auto copy = std::make_shared<Clip>(*old);
        copy->start = start;
        moved = copy;
    }

    TrackLane from = *out->tracks[f.track];
    from.clips.erase(from.clips.begin() + f.index);
    if (toTrack == f.track) {
        carveClips(from.clips, moved->start, moved->start + moved->length, ids);
        placeClip(from.clips, moved);
        setLane(*out, f.track, std::move(from));
    } else {
        TrackLane to = *out->tracks[toTrack];
        carveClips(to.clips, moved->start, moved->start + moved->length, ids);
        placeClip(to.clips, moved);
        setLane(*out, f.track, std::move(from));
        setLane(*out, toTrack, std::move(to));
    }
    return out;
}

ArrangementPtr resizeClip(const Arrangement& a, uint32_t id, int64_t newStart, int64_t newLength,
                          IdSource& ids) {
    auto out = clone(a);
    const Found f = findClip(a, id);
    if (!f || newLength <= 0) return out;
    const ClipPtr old = out->tracks[f.track]->clips[size_t(f.index)];
    const int64_t tape = tapeLengthTicks(out->bpm);
    newStart = lim(newStart);
    newLength = std::min(newLength, kHuge);
    const int64_t from = std::max<int64_t>(newStart, 0);
    const int64_t to = std::min(newStart + newLength, tape);
    if (from >= to) return out;
    if (from == old->start && to == old->start + old->length) return out;

    TrackLane lane = *out->tracks[f.track];
    lane.clips.erase(lane.clips.begin() + f.index);
    carveClips(lane.clips, from, to, ids);
    placeClip(lane.clips, std::make_shared<Clip>(reframeClip(*old, from, to, old->id)));
    setLane(*out, f.track, std::move(lane));
    return out;
}

ArrangementPtr splitClip(const Arrangement& a, uint32_t id, int64_t atTick, IdSource& ids,
                         uint32_t* rightIdOut) {
    if (rightIdOut) *rightIdOut = 0;
    auto out = clone(a);
    const Found f = findClip(a, id);
    if (!f) return out;
    const ClipPtr old = out->tracks[f.track]->clips[size_t(f.index)];
    const int64_t end = old->start + old->length;
    if (atTick <= old->start || atTick >= end) return out;

    const uint32_t rightId = ids.newId();
    TrackLane lane = *out->tracks[f.track];
    lane.clips[size_t(f.index)] = std::make_shared<Clip>(reframeClip(*old, old->start, atTick, old->id));
    lane.clips.insert(lane.clips.begin() + f.index + 1,
                      std::make_shared<Clip>(reframeClip(*old, atTick, end, rightId)));
    setLane(*out, f.track, std::move(lane));
    if (rightIdOut) *rightIdOut = rightId;
    return out;
}

ArrangementPtr duplicateClip(const Arrangement& a, uint32_t id, int toTrack, int64_t toStart,
                             IdSource& ids, uint32_t* newIdOut) {
    if (newIdOut) *newIdOut = 0;
    auto out = clone(a);
    const Found f = findClip(a, id);
    if (!f || !validTrack(toTrack)) return out;
    const ClipPtr old = out->tracks[f.track]->clips[size_t(f.index)];
    const int64_t tape = tapeLengthTicks(out->bpm);

    auto copy = std::make_shared<Clip>(*old);
    copy->id = ids.newId();
    copy->start = clamp<int64_t>(lim(toStart), 0, std::max<int64_t>(0, tape - old->length));

    TrackLane lane = *out->tracks[toTrack];
    carveClips(lane.clips, copy->start, copy->start + copy->length, ids);
    if (newIdOut) *newIdOut = copy->id;
    placeClip(lane.clips, copy);
    setLane(*out, toTrack, std::move(lane));
    return out;
}

// ---- notes inside a clip ----

Clip addNote(const Clip& clip, Note note, int* indexOut) {
    if (indexOut) *indexOut = -1;
    Clip out = clip;
    if (!fitNote(note, clip.length)) return out;
    const int index = insertNote(out.notes, note);
    if (indexOut) *indexOut = index;
    return out;
}

Clip removeNote(const Clip& clip, int index) {
    Clip out = clip;
    if (index < 0 || size_t(index) >= out.notes.size()) return out;
    out.notes.erase(out.notes.begin() + index);
    return out;
}

Clip removeNotes(const Clip& clip, const std::vector<int>& indexes) {
    Clip out = clip;
    const std::vector<char> gone = selectionMask(clip.notes.size(), &indexes);
    size_t kept = 0;
    for (size_t i = 0; i < out.notes.size(); ++i) {
        if (!gone[i]) out.notes[kept++] = out.notes[i];
    }
    out.notes.resize(kept);
    return out;
}

Clip replaceNote(const Clip& clip, int index, Note note, int* indexOut) {
    if (indexOut) *indexOut = index;
    Clip out = clip;
    if (index < 0 || size_t(index) >= out.notes.size()) {
        if (indexOut) *indexOut = -1;
        return out;
    }
    if (!fitNote(note, clip.length)) return out;
    out.notes.erase(out.notes.begin() + index);
    const int at = insertNote(out.notes, note);
    if (indexOut) *indexOut = at;
    return out;
}

Clip moveNote(const Clip& clip, int index, int32_t newStart, int newPitch, int* indexOut) {
    if (index < 0 || size_t(index) >= clip.notes.size() || clip.length <= 0) {
        if (indexOut) *indexOut = -1;
        return clip;
    }
    Note n = clip.notes[size_t(index)];
    n.start = int32_t(clamp<int64_t>(newStart, 0, std::min<int64_t>(clip.length - 1, INT32_MAX)));
    n.pitch = uint8_t(clamp(newPitch, 0, 127));
    return replaceNote(clip, index, n, indexOut);
}

Clip setNoteLength(const Clip& clip, int index, int32_t length) {
    Clip out = clip;
    if (index < 0 || size_t(index) >= out.notes.size()) return out;
    Note& n = out.notes[size_t(index)];
    n.length = length;
    fitNote(n, clip.length);
    return out;
}

Clip setNoteVelocity(const Clip& clip, int index, int velocity) {
    Clip out = clip;
    if (index < 0 || size_t(index) >= out.notes.size()) return out;
    out.notes[size_t(index)].velocity = uint8_t(clamp(velocity, 1, 127));
    return out;
}

Clip transposeNotes(const Clip& clip, int semitones, const std::vector<int>* indexes) {
    Clip out = clip;
    const std::vector<char> chosen = selectionMask(clip.notes.size(), indexes);
    int lowest = 127, highest = 0;
    bool any = false;
    for (size_t i = 0; i < out.notes.size(); ++i) {
        if (!chosen[i]) continue;
        lowest = std::min<int>(lowest, out.notes[i].pitch);
        highest = std::max<int>(highest, out.notes[i].pitch);
        any = true;
    }
    if (!any) return out;
    const int shift = clamp(semitones, -lowest, 127 - highest);
    if (shift == 0) return out;
    for (size_t i = 0; i < out.notes.size(); ++i) {
        if (chosen[i]) out.notes[i].pitch = uint8_t(int(out.notes[i].pitch) + shift);
    }
    return out;
}

Clip quantizeNotes(const Clip& clip, int32_t grid, float strength, bool starts, bool lengths,
                   const std::vector<int>* indexes) {
    Clip out = clip;
    if (grid <= 0 || !(strength > 0.f) || (!starts && !lengths) || clip.length <= 0) return out;
    if (strength > 1.f) strength = 1.f;
    const std::vector<char> chosen = selectionMask(clip.notes.size(), indexes);
    const int64_t len = clip.length;
    const int64_t g = grid;

    for (size_t i = 0; i < out.notes.size(); ++i) {
        if (!chosen[i]) continue;
        Note& n = out.notes[i];
        if (starts) {
            const int64_t s = n.start;
            int64_t target = ((s + g / 2) / g) * g;                 // nearest line; halfway goes up
            if (target >= len) target = ((len - 1) / g) * g;        // the last line inside the clip
            const int64_t moved = s + (int64_t)std::llround(double(target - s) * double(strength));
            n.start = int32_t(clamp<int64_t>(moved, 0, len - 1));
            n.micro = int16_t(std::lround(double(n.micro) * (1.0 - double(strength))));
        }
        if (lengths) {
            const int64_t l = n.length;
            const int64_t target = std::max(g, ((l + g / 2) / g) * g);
            const int64_t sized = l + (int64_t)std::llround(double(target - l) * double(strength));
            n.length = int32_t(clamp<int64_t>(sized, 1, INT32_MAX));
        }
        fitNote(n, len);
    }
    sortNotes(out.notes);
    return out;
}

Clip mergeNotes(const Clip& clip, const std::vector<Note>& batch) {
    Clip out = clip;
    for (Note n : batch) {
        if (fitNote(n, clip.length)) insertNote(out.notes, n);
    }
    return out;
}

Clip setAutoLane(const Clip& clip, AutoLane lane) {
    Clip out = clip;
    tidyLane(lane, std::max<int64_t>(clip.length, 0));
    for (size_t i = 0; i < out.lanes.size(); ++i) {
        if (out.lanes[i].slot != lane.slot || out.lanes[i].param != lane.param) continue;
        if (lane.points.empty()) out.lanes.erase(out.lanes.begin() + long(i));
        else out.lanes[i] = std::move(lane);
        return out;
    }
    if (!lane.points.empty()) out.lanes.push_back(std::move(lane));
    return out;
}

// ---- regions ----

ArrangementPtr insertRegion(const Arrangement& a, int track, Region region, IdSource& ids) {
    auto out = clone(a);
    if (!validTrack(track) || !tidyRegion(region)) return out;
    if (region.start >= kTapeFrames || region.start + region.length <= 0) return out;
    if (region.id == 0 || findRegion(a, region.id)) region.id = ids.newId();
    TrackLane lane = *out->tracks[track];
    if (!laneInsertRegion(lane, region, ids)) return out;
    setLane(*out, track, std::move(lane));
    return out;
}

ArrangementPtr removeRegion(const Arrangement& a, uint32_t id) {
    auto out = clone(a);
    const Found f = findRegion(a, id);
    if (!f) return out;
    TrackLane lane = *out->tracks[f.track];
    lane.regions.erase(lane.regions.begin() + f.index);
    setLane(*out, f.track, std::move(lane));
    return out;
}

ArrangementPtr moveRegion(const Arrangement& a, uint32_t id, int toTrack, int64_t toStart, IdSource& ids) {
    auto out = clone(a);
    const Found f = findRegion(a, id);
    if (!f || !validTrack(toTrack)) return out;
    Region moved = out->tracks[f.track]->regions[size_t(f.index)];
    const int64_t start = clamp<int64_t>(lim(toStart), 0, std::max<int64_t>(0, kTapeFrames - moved.length));
    if (toTrack == f.track && start == moved.start) return out;
    moved.start = start;

    TrackLane from = *out->tracks[f.track];
    from.regions.erase(from.regions.begin() + f.index);
    if (toTrack == f.track) {
        carveRegions(from.regions, moved.start, moved.start + moved.length, ids);
        placeRegion(from.regions, moved);
        setLane(*out, f.track, std::move(from));
    } else {
        TrackLane to = *out->tracks[toTrack];
        carveRegions(to.regions, moved.start, moved.start + moved.length, ids);
        placeRegion(to.regions, moved);
        setLane(*out, f.track, std::move(from));
        setLane(*out, toTrack, std::move(to));
    }
    return out;
}

ArrangementPtr resizeRegion(const Arrangement& a, uint32_t id, int64_t newStart, int64_t newLength,
                            int64_t takeFrames, IdSource& ids) {
    auto out = clone(a);
    const Found f = findRegion(a, id);
    if (!f || newLength <= 0) return out;
    const Region old = out->tracks[f.track]->regions[size_t(f.index)];
    const int64_t oldEnd = old.start + old.length;
    newStart = lim(newStart);
    newLength = std::min(newLength, kHuge);
    int64_t from = std::max<int64_t>(newStart, 0);
    int64_t to = std::min(newStart + newLength, kTapeFrames);

    // Where the whole take would lie on the tape; the edges cannot go beyond it. Without a
    // take length the region can only shrink.
    int64_t first = old.start, last = oldEnd;
    if (takeFrames > 0) {
        takeFrames = std::min(takeFrames, kHuge);
        if (!old.reversed) {
            first = old.start - old.offset;
            last = first + takeFrames;
        } else {
            last = oldEnd + old.offset;
            first = last - takeFrames;
        }
        // A region that already reaches past its take is not made any worse.
        first = std::min(first, old.start);
        last = std::max(last, oldEnd);
    }
    from = std::max(from, first);
    to = std::min(to, last);
    if (from >= to) return out;
    if (from == old.start && to == oldEnd) return out;

    TrackLane lane = *out->tracks[f.track];
    lane.regions.erase(lane.regions.begin() + f.index);
    carveRegions(lane.regions, from, to, ids);
    placeRegion(lane.regions, reframeRegion(old, from, to, old.id));
    setLane(*out, f.track, std::move(lane));
    return out;
}

ArrangementPtr splitRegion(const Arrangement& a, uint32_t id, int64_t atFrame, IdSource& ids,
                           uint32_t* rightIdOut) {
    if (rightIdOut) *rightIdOut = 0;
    auto out = clone(a);
    const Found f = findRegion(a, id);
    if (!f) return out;
    const Region old = out->tracks[f.track]->regions[size_t(f.index)];
    const int64_t end = old.start + old.length;
    if (atFrame <= old.start || atFrame >= end) return out;

    const uint32_t rightId = ids.newId();
    TrackLane lane = *out->tracks[f.track];
    lane.regions[size_t(f.index)] = reframeRegion(old, old.start, atFrame, old.id);
    lane.regions.insert(lane.regions.begin() + f.index + 1, reframeRegion(old, atFrame, end, rightId));
    setLane(*out, f.track, std::move(lane));
    if (rightIdOut) *rightIdOut = rightId;
    return out;
}

ArrangementPtr setRegionGain(const Arrangement& a, uint32_t id, float gain) {
    auto out = clone(a);
    const Found f = findRegion(a, id);
    if (!f || !(gain == gain)) return out;
    gain = tidyGain(gain);
    if (out->tracks[f.track]->regions[size_t(f.index)].gain == gain) return out;
    TrackLane lane = *out->tracks[f.track];
    lane.regions[size_t(f.index)].gain = gain;
    setLane(*out, f.track, std::move(lane));
    return out;
}

ArrangementPtr setRegionReversed(const Arrangement& a, uint32_t id, bool reversed) {
    auto out = clone(a);
    const Found f = findRegion(a, id);
    if (!f) return out;
    if (out->tracks[f.track]->regions[size_t(f.index)].reversed == reversed) return out;
    TrackLane lane = *out->tracks[f.track];
    lane.regions[size_t(f.index)].reversed = reversed;
    setLane(*out, f.track, std::move(lane));
    return out;
}

// ---- ranges ----

TapeRange rangeFromTicks(const Arrangement& a, int64_t tickStart, int64_t tickEnd) {
    const double bpm = safeBpm(a.bpm);
    const int64_t tape = tapeLengthTicks(bpm);
    if (tickStart > tickEnd) std::swap(tickStart, tickEnd);
    TapeRange r;
    r.tickStart = clamp<int64_t>(tickStart, 0, tape);
    r.tickEnd = clamp<int64_t>(tickEnd, 0, tape);
    r.frameStart = clamp<int64_t>(ticksToFrames(r.tickStart, bpm), 0, kTapeFrames);
    r.frameEnd = clamp<int64_t>(ticksToFrames(r.tickEnd, bpm), 0, kTapeFrames);
    return r;
}

TapeRange rangeFromFrames(const Arrangement& a, int64_t frameStart, int64_t frameEnd) {
    const double bpm = safeBpm(a.bpm);
    const int64_t tape = tapeLengthTicks(bpm);
    if (frameStart > frameEnd) std::swap(frameStart, frameEnd);
    TapeRange r;
    r.frameStart = clamp<int64_t>(frameStart, 0, kTapeFrames);
    r.frameEnd = clamp<int64_t>(frameEnd, 0, kTapeFrames);
    r.tickStart = clamp<int64_t>(framesToTicks(r.frameStart, bpm), 0, tape);
    r.tickEnd = clamp<int64_t>(framesToTicks(r.frameEnd, bpm), 0, tape);
    return r;
}

ArrangementPtr eraseRange(const Arrangement& a, int track, const TapeRange& range, unsigned kinds,
                          IdSource& ids) {
    auto out = clone(a);
    if (!validTrack(track)) return out;
    TrackLane lane = *out->tracks[track];
    bool changed = false;
    if (kinds & kRangeClips) changed |= carveClips(lane.clips, lim(range.tickStart), lim(range.tickEnd), ids);
    if (kinds & kRangeRegions) changed |= carveRegions(lane.regions, lim(range.frameStart), lim(range.frameEnd), ids);
    if (changed) setLane(*out, track, std::move(lane));
    return out;
}

Clipboard copyRange(const Arrangement& a, int track, const TapeRange& range, unsigned kinds) {
    Clipboard cb;
    cb.kinds = kinds & kRangeBoth;
    if (!validTrack(track) || !a.tracks[track]) return cb;
    const TrackLane& lane = *a.tracks[track];

    if (kinds & kRangeClips) {
        const int64_t t0 = lim(range.tickStart), t1 = lim(range.tickEnd);
        cb.ticks = std::max<int64_t>(0, t1 - t0);
        for (const ClipPtr& p : lane.clips) {
            if (!p) continue;
            const int64_t from = std::max(p->start, t0);
            const int64_t to = std::min(p->start + p->length, t1);
            if (from >= to) continue;
            Clip piece = reframeClip(*p, from, to, 0);
            piece.start = from - t0;
            cb.clips.push_back(std::move(piece));
        }
    }
    if (kinds & kRangeRegions) {
        const int64_t f0 = lim(range.frameStart), f1 = lim(range.frameEnd);
        cb.frames = std::max<int64_t>(0, f1 - f0);
        for (const Region& r : lane.regions) {
            const int64_t from = std::max(r.start, f0);
            const int64_t to = std::min(r.start + r.length, f1);
            if (from >= to) continue;
            Region piece = reframeRegion(r, from, to, 0);
            piece.start = from - f0;
            cb.regions.push_back(piece);
        }
    }
    return cb;
}

ArrangementPtr liftRange(const Arrangement& a, int track, const TapeRange& range, unsigned kinds,
                         Clipboard* out, IdSource& ids) {
    if (out) *out = copyRange(a, track, range, kinds);
    return eraseRange(a, track, range, kinds, ids);
}

ArrangementPtr dropClipboard(const Arrangement& a, int track, const TapeRange& at,
                             const Clipboard& clipboard, IdSource& ids) {
    auto out = clone(a);
    if (!validTrack(track)) return out;
    const int64_t tape = tapeLengthTicks(out->bpm);
    TrackLane lane = *out->tracks[track];
    bool changed = false;

    if (clipboard.kinds & kRangeClips) {
        const int64_t t0 = clamp<int64_t>(at.tickStart, 0, tape);
        const int64_t span = clamp<int64_t>(clipboard.ticks, 0, tape - t0);
        changed |= carveClips(lane.clips, t0, t0 + span, ids);
        for (Clip piece : clipboard.clips) {
            if (piece.length <= 0) continue;
            piece.start = lim(piece.start);
            piece.length = std::min(piece.length, kHuge);
            tidyClip(piece);
            piece.id = ids.newId();
            piece.start += t0;
            changed |= laneInsertClip(lane, std::move(piece), tape, ids);
        }
    }
    if (clipboard.kinds & kRangeRegions) {
        const int64_t f0 = clamp<int64_t>(at.frameStart, 0, kTapeFrames);
        const int64_t span = clamp<int64_t>(clipboard.frames, 0, kTapeFrames - f0);
        changed |= carveRegions(lane.regions, f0, f0 + span, ids);
        for (Region piece : clipboard.regions) {
            if (!tidyRegion(piece)) continue;
            piece.id = ids.newId();
            piece.start += f0;
            changed |= laneInsertRegion(lane, piece, ids);
        }
    }
    if (changed) setLane(*out, track, std::move(lane));
    return out;
}

// ---- settings ----

ArrangementPtr setLoop(const Arrangement& a, bool on, int64_t inTick, int64_t outTick) {
    auto out = clone(a);
    const int64_t tape = tapeLengthTicks(out->bpm);
    if (inTick > outTick) std::swap(inTick, outTick);
    out->loopIn = clamp<int64_t>(inTick, 0, tape);
    out->loopOut = clamp<int64_t>(outTick, 0, tape);
    out->loop = on && out->loopOut > out->loopIn;
    return out;
}

ArrangementPtr setTempo(const Arrangement& a, double bpm) {
    auto out = clone(a);
    if (!(bpm == bpm)) return out;
    bpm = clamp(bpm, kMinBpm, kMaxBpm);
    if (bpm == out->bpm) return out;
    out->bpm = bpm;
    fitToTape(*out);
    return out;
}

ArrangementPtr setTimeSignature(const Arrangement& a, int num, int den) {
    auto out = clone(a);
    int best = 4;
    int bestDistance = 1 << 30;
    for (int d = 1; d <= 32; d *= 2) {
        const int distance = den > d ? den - d : d - den;
        if (distance < bestDistance) {
            bestDistance = distance;
            best = d;
        }
    }
    out->sigNum = uint8_t(clamp(num, 1, 32));
    out->sigDen = uint8_t(best);
    return out;
}

ArrangementPtr setKey(const Arrangement& a, int root, int scale) {
    auto out = clone(a);
    out->root = uint8_t(((root % 12) + 12) % 12);
    out->scale = uint8_t(clamp(scale, 0, scaleCount() - 1));
    return out;
}

ArrangementPtr setSwing(const Arrangement& a, float swing) {
    auto out = clone(a);
    if (swing == swing) out->swing = clamp(swing, 0.f, 1.f);
    return out;
}

ArrangementPtr setMachine(const Arrangement& a, const std::string& machineId) {
    auto out = clone(a);
    if (!machineId.empty()) out->machine = machineId;
    return out;
}

ArrangementPtr setMachineCharacter(const Arrangement& a, float amount) {
    auto out = clone(a);
    out->character = amount == amount ? clamp(amount, 0.f, kMaxCharacter) : 1.f;
    return out;
}

// ---- chord lane and progression ----

ArrangementPtr insertChordEvent(const Arrangement& a, ChordEvent event) {
    auto out = clone(a);
    if (event.length <= 0) return out;
    const int64_t tape = tapeLengthTicks(out->bpm);
    event.start = lim(event.start);
    event.length = std::min(event.length, kHuge);
    const int64_t from = std::max<int64_t>(event.start, 0);
    const int64_t to = std::min(event.start + event.length, tape);
    if (from >= to) return out;
    event.start = from;
    event.length = to - from;
    carveChords(out->chords, from, to);
    size_t i = 0;
    while (i < out->chords.size() && out->chords[i].start < from) ++i;
    out->chords.insert(out->chords.begin() + long(i), event);
    return out;
}

ArrangementPtr eraseChordRange(const Arrangement& a, int64_t tickStart, int64_t tickEnd) {
    auto out = clone(a);
    if (tickStart > tickEnd) std::swap(tickStart, tickEnd);
    carveChords(out->chords, lim(tickStart), lim(tickEnd));
    return out;
}

const ChordEvent* chordEventAt(const Arrangement& a, int64_t tick) {
    for (const ChordEvent& e : a.chords) {
        if (e.start > tick) break;
        if (tick < e.start + e.length) return &e;
    }
    return nullptr;
}

ArrangementPtr setProgression(const Arrangement& a, std::vector<Chord> chords) {
    auto out = clone(a);
    out->progression = std::move(chords);
    return out;
}

// ---- queries ----

ClipHit clipAt(const Arrangement& a, int track, int64_t tick) {
    ClipHit hit;
    if (!validTrack(track) || !a.tracks[track]) return hit;
    const auto& clips = a.tracks[track]->clips;
    for (size_t i = 0; i < clips.size(); ++i) {
        if (!clips[i]) continue;
        if (clips[i]->start > tick) break;
        if (tick < clips[i]->start + clips[i]->length) {
            hit.track = track;
            hit.index = int(i);
            hit.clip = clips[i];
            return hit;
        }
    }
    return hit;
}

RegionHit regionAt(const Arrangement& a, int track, int64_t frame) {
    RegionHit hit;
    if (!validTrack(track) || !a.tracks[track]) return hit;
    const auto& regions = a.tracks[track]->regions;
    for (size_t i = 0; i < regions.size(); ++i) {
        if (regions[i].start > frame) break;
        if (frame < regions[i].start + regions[i].length) {
            hit.track = track;
            hit.index = int(i);
            hit.region = &regions[i];
            return hit;
        }
    }
    return hit;
}

ClipHit clipById(const Arrangement& a, uint32_t id) {
    ClipHit hit;
    const Found f = findClip(a, id);
    if (!f) return hit;
    hit.track = f.track;
    hit.index = f.index;
    hit.clip = a.tracks[f.track]->clips[size_t(f.index)];
    return hit;
}

RegionHit regionById(const Arrangement& a, uint32_t id) {
    RegionHit hit;
    const Found f = findRegion(a, id);
    if (!f) return hit;
    hit.track = f.track;
    hit.index = f.index;
    hit.region = &a.tracks[f.track]->regions[size_t(f.index)];
    return hit;
}

// ---- notes on a track ----

NoteHit noteAt(const Arrangement& a, int track, const NoteRef& ref) {
    NoteHit hit;
    const ClipHit c = clipAt(a, track, ref.tick);
    if (!c) return hit;
    const int64_t rel = ref.tick - c.clip->start;
    const std::vector<Note>& notes = c.clip->notes;
    for (size_t i = 0; i < notes.size() && int64_t(notes[i].start) <= rel; ++i) {
        if (int64_t(notes[i].start) == rel && int(notes[i].pitch) == ref.pitch) {
            hit.clip = c;
            hit.index = int(i);
            return hit;
        }
    }
    return hit;
}

NoteHit noteUnder(const Arrangement& a, int track, int64_t from, int64_t to, int pitch) {
    NoteHit sounding;   // started before `from` and still going
    if (!validTrack(track) || !a.tracks[track] || to <= from) return sounding;
    const auto& clips = a.tracks[track]->clips;
    for (size_t ci = 0; ci < clips.size(); ++ci) {
        if (!clips[ci]) continue;
        const Clip& c = *clips[ci];
        if (c.start >= to) break;
        if (c.start + c.length <= from) continue;
        for (size_t i = 0; i < c.notes.size(); ++i) {
            const Note& n = c.notes[i];
            const int64_t s = c.start + n.start;
            if (s >= to) break;
            if (int(n.pitch) != pitch) continue;
            if (s < from && s + n.length <= from) continue;
            NoteHit hit;
            hit.clip.track = track;
            hit.clip.index = int(ci);
            hit.clip.clip = clips[ci];
            hit.index = int(i);
            if (s >= from) return hit;   // notes are in order: this is the earliest inside
            sounding = hit;
        }
    }
    return sounding;
}

ArrangementPtr rewriteNotes(const Arrangement& a, int track, const std::vector<NoteRef>& remove,
                            const std::vector<Note>& add, IdSource& ids) {
    auto out = clone(a);
    if (!validTrack(track) || (remove.empty() && add.empty())) return out;
    const int64_t tape = tapeLengthTicks(out->bpm);
    const int64_t barRaw = ticksPerBar(out->sigNum, out->sigDen > 0 ? out->sigDen : 4);
    const int64_t bar = barRaw > 0 ? barRaw : int64_t(kPPQ) * 4;

    // The track's clips, with a private copy of each one this edit changes.
    std::vector<ClipPtr> clips = out->tracks[track]->clips;
    std::vector<std::shared_ptr<Clip>> own(clips.size());
    bool changed = false;
    auto mine = [&clips, &own](size_t i) -> Clip& {
        if (!own[i]) {
            own[i] = std::make_shared<Clip>(*clips[i]);
            clips[i] = own[i];
        }
        return *own[i];
    };
    auto under = [&clips](int64_t tick) -> int {
        for (size_t i = 0; i < clips.size(); ++i) {
            if (clips[i]->start > tick) break;
            if (tick < clips[i]->start + clips[i]->length) return int(i);
        }
        return -1;
    };
    auto endOf = [&clips](size_t i) { return clips[i]->start + clips[i]->length; };

    for (const NoteRef& r : remove) {
        const int ci = under(r.tick);
        if (ci < 0) continue;
        const int64_t rel = r.tick - clips[size_t(ci)]->start;
        const std::vector<Note>& notes = clips[size_t(ci)]->notes;
        for (size_t i = 0; i < notes.size() && int64_t(notes[i].start) <= rel; ++i) {
            if (int64_t(notes[i].start) != rel || int(notes[i].pitch) != r.pitch) continue;
            Clip& c = mine(size_t(ci));
            c.notes.erase(c.notes.begin() + long(i));
            changed = true;
            break;
        }
    }

    for (Note n : add) {
        const int64_t start = n.start;
        if (start < 0 || start >= tape) continue;
        if (n.length < 1) n.length = 1;
        int ci = under(start);
        if (ci < 0) {
            // No clip here: find the ground the note should stand on, then a clip to hold it.
            int64_t g0 = start - start % bar, g1 = g0 + bar;
            if (out->loop && out->loopOut > out->loopIn && start >= out->loopIn && start < out->loopOut) {
                g0 = out->loopIn;
                g1 = out->loopOut;
            }
            g1 = std::min(g1, tape);
            int left = -1, right = -1;   // the clips either side of the note
            for (size_t i = 0; i < clips.size(); ++i) {
                if (endOf(i) <= start) {
                    left = int(i);
                } else {
                    right = int(i);
                    break;
                }
            }
            const int64_t leftEnd = left >= 0 ? endOf(size_t(left)) : 0;
            const int64_t rightStart = right >= 0 ? clips[size_t(right)]->start : tape;
            // A pattern never grows to take a note in: that would change how often it repeats.
            if (left >= 0 && leftEnd >= g0 && !isPattern(*clips[size_t(left)])) {
                const Clip& c = *clips[size_t(left)];
                const int64_t floor = left > 0 ? endOf(size_t(left) - 1) : 0;
                const int64_t from = std::max(std::min(c.start, g0), floor);
                const int64_t to = std::min(std::max(leftEnd, g1), rightStart);
                own[size_t(left)] = std::make_shared<Clip>(reframeClip(c, from, to, c.id));
                clips[size_t(left)] = own[size_t(left)];
                ci = left;
            } else if (right >= 0 && rightStart <= g1 && !isPattern(*clips[size_t(right)])) {
                const Clip& c = *clips[size_t(right)];
                const int64_t ceiling = size_t(right) + 1 < clips.size() ? clips[size_t(right) + 1]->start : tape;
                const int64_t from = std::max(std::min(c.start, g0), leftEnd);
                const int64_t to = std::min(std::max(endOf(size_t(right)), g1), ceiling);
                own[size_t(right)] = std::make_shared<Clip>(reframeClip(c, from, to, c.id));
                clips[size_t(right)] = own[size_t(right)];
                ci = right;
            } else {
                auto fresh = std::make_shared<Clip>();
                fresh->id = ids.newId();
                fresh->start = std::max(g0, leftEnd);
                fresh->length = std::min(g1, rightStart) - fresh->start;
                ci = left + 1;
                clips.insert(clips.begin() + ci, fresh);
                own.insert(own.begin() + ci, fresh);
            }
            changed = true;
        }
        Clip& c = mine(size_t(ci));
        if (isPattern(c)) {
            // A pattern holds one pass, on its steps: the note is folded into it there, and plays
            // as the step's other notes do.
            n.start = int32_t(patternPlace(c, start) - c.start);
            if (!fitNote(n, c.length)) continue;
            joinStep(c.notes, n);
            insertNote(c.notes, n);
            changed = true;
            continue;
        }
        const int64_t end = start + n.length;
        if (end > c.start + c.length) {
            // The note outgrows its clip: the clip takes in the rest of the bar the note ends
            // in, as far as the next clip lets it.
            const int64_t ceiling = size_t(ci) + 1 < clips.size() ? clips[size_t(ci) + 1]->start : tape;
            const int64_t want = std::min(((end - 1) / bar + 1) * bar, ceiling);
            if (want > c.start + c.length) {
                c.length = want - c.start;
                changed = true;
            }
        }
        n.start = int32_t(start - c.start);
        if (!fitNote(n, c.length)) continue;
        insertNote(c.notes, n);
        changed = true;
    }

    if (!changed) return out;
    TrackLane lane = *out->tracks[track];
    lane.clips = std::move(clips);
    setLane(*out, track, std::move(lane));
    return out;
}

// ---- recording ----

namespace {

struct Span {
    int64_t a = 0, b = 0;   // [a, b)
};

// Sorts spans and merges those that overlap or touch.
void mergeSpans(std::vector<Span>& s) {
    std::sort(s.begin(), s.end(), [](const Span& x, const Span& y) { return x.a < y.a; });
    size_t kept = 0;
    for (const Span& v : s) {
        if (v.a >= v.b) continue;
        if (kept > 0 && v.a <= s[kept - 1].b) {
            s[kept - 1].b = std::max(s[kept - 1].b, v.b);
        } else {
            s[kept++] = v;
        }
    }
    s.resize(kept);
}

// Takes [cut.a, cut.b) out of sorted, merged spans.
void subtractSpan(std::vector<Span>& s, const Span& cut) {
    std::vector<Span> out;
    out.reserve(s.size() + 1);
    for (const Span& v : s) {
        if (v.b <= cut.a || v.a >= cut.b) {
            out.push_back(v);
            continue;
        }
        if (v.a < cut.a) out.push_back({v.a, cut.a});
        if (v.b > cut.b) out.push_back({cut.b, v.b});
    }
    s.swap(out);
}

}  // namespace

ArrangementPtr recordTake(const Arrangement& a, int track, int64_t rangeStart, int64_t rangeEnd,
                          const std::vector<Note>& notes, std::vector<uint32_t>& takeClips, IdSource& ids,
                          bool overdub) {
    auto out = clone(a);
    if (!validTrack(track) || notes.empty()) return out;
    const int64_t tape = tapeLengthTicks(out->bpm);
    const int64_t lo = std::max<int64_t>(lim(rangeStart), 0);
    const int64_t hi = std::min<int64_t>(lim(rangeEnd), tape);
    if (lo >= hi) return out;
    const int64_t barRaw = ticksPerBar(out->sigNum, out->sigDen > 0 ? out->sigDen : 4);
    const int64_t bar = barRaw > 0 ? barRaw : int64_t(kPPQ) * 4;
    const std::vector<ClipPtr>& before = out->tracks[track]->clips;

    auto isTake = [&takeClips](uint32_t id) {
        return std::find(takeClips.begin(), takeClips.end(), id) != takeClips.end();
    };
    // The clip in `list` a tick falls in, or -1.
    auto under = [](const std::vector<ClipPtr>& list, int64_t s) {
        int at = -1;
        for (size_t i = 0; i < list.size() && list[i]->start <= s; ++i) {
            if (s < list[i]->start + list[i]->length) at = int(i);
        }
        return at;
    };

    // Each note goes to the pattern it starts on, with overdub to the clip it starts on, or to
    // the take.
    std::vector<std::vector<Note>> folds(before.size());
    std::vector<std::vector<Note>> into(before.size());
    std::vector<Note> take;
    for (const Note& n : notes) {
        const int64_t s = n.start;
        if (s < lo || s >= hi) continue;
        const int at = under(before, s);
        if (at >= 0 && isPattern(*before[size_t(at)])) {
            folds[size_t(at)].push_back(n);
            continue;
        }
        if (overdub && at >= 0 && !isTake(before[size_t(at)]->id)) {
            into[size_t(at)].push_back(n);
            continue;
        }
        take.push_back(n);
    }

    std::vector<ClipPtr> clips = before;
    bool changed = false;

    // Patterns first: folding never moves a clip's edges.
    for (size_t i = 0; i < before.size(); ++i) {
        if (folds[i].empty()) continue;
        Clip folded = foldIntoPattern(*before[i], folds[i]);
        tidyClip(folded);
        if (equal(folded, *before[i])) continue;
        clips[i] = std::make_shared<Clip>(std::move(folded));
        changed = true;
    }

    // Overdub: notes go into the clips they start on. A clip grows for a note that runs past its
    // end, to the end of the bar the note ends in, as far as the next clip and the pass's
    // stretch allow; a note of the take that then starts in the grown part joins the clip too,
    // and may make it grow on.
    if (overdub) {
        std::vector<int64_t> ends(clips.size());
        for (size_t i = 0; i < clips.size(); ++i) ends[i] = clips[i]->start + clips[i]->length;
        for (bool again = true; again;) {
            again = false;
            for (size_t i = 0; i < clips.size(); ++i) {
                const Clip& c = *clips[i];
                if (into[i].empty() || c.loopLength > 0) continue;   // a loop does not grow
                const int64_t ceiling = std::min(i + 1 < clips.size() ? clips[i + 1]->start : tape, std::max(hi, ends[i]));
                for (const Note& n : into[i]) {
                    const int64_t end = int64_t(n.start) + std::max<int32_t>(n.length, 1);
                    if (end > ends[i]) ends[i] = std::max(ends[i], std::min(((end - 1) / bar + 1) * bar, ceiling));
                }
            }
            for (size_t k = 0; k < take.size();) {
                const int64_t s = take[k].start;
                int at = -1;
                for (size_t i = 0; i < clips.size() && at < 0; ++i)
                    if (!into[i].empty() && s >= clips[i]->start + clips[i]->length && s < ends[i]) at = int(i);
                if (at < 0) {
                    ++k;
                    continue;
                }
                into[size_t(at)].push_back(take[k]);
                take.erase(take.begin() + long(k));
                again = true;
            }
        }
        for (size_t i = 0; i < clips.size(); ++i) {
            if (into[i].empty()) continue;
            Clip c = *clips[i];
            c.length = ends[i] - c.start;
            const bool loops = c.loopLength > 0 && c.loopLength < c.length;
            std::vector<Note> batch;
            batch.reserve(into[i].size());
            for (Note n : into[i]) {
                int64_t rel = int64_t(n.start) - c.start;
                if (loops) rel = floorMod(rel, c.loopLength);   // where it was heard
                n.start = int32_t(rel);
                batch.push_back(n);
            }
            std::stable_sort(batch.begin(), batch.end(), noteStartsBefore);
            c = mergeNotes(c, batch);
            tidyClip(c);
            if (equal(c, *clips[i])) continue;
            clips[i] = std::make_shared<Clip>(std::move(c));
            changed = true;
        }
    }

    // The take's ground: the bars its notes sound in (a note held across a bar line counts for
    // both), inside the pass's stretch.
    std::vector<Span> ground;
    for (const Note& n : take) {
        const int64_t s = n.start;
        const int64_t end = s + std::max<int32_t>(n.length, 1);
        Span g;
        g.a = std::max(s - s % bar, lo);
        g.b = std::min(((end - 1) / bar + 1) * bar, hi);
        ground.push_back(g);
    }
    mergeSpans(ground);
    // A pattern is never cut: the take goes round it. With overdub nothing is cut: the take
    // goes round every clip but its own.
    for (const ClipPtr& c : clips) {
        if (isPattern(*c) || (overdub && !isTake(c->id))) subtractSpan(ground, {c->start, c->start + c->length});
    }

    // The take's runs: its new ground together with the clips it already made.
    std::vector<Span> runs = ground;
    for (const ClipPtr& c : clips) {
        if (isTake(c->id) && !isPattern(*c)) runs.push_back({c->start, c->start + c->length});
    }
    mergeSpans(runs);

    std::vector<uint32_t> nextTake;
    for (const Span& r : runs) {
        // The take's clips inside this run (they never reach outside it), and its new notes.
        std::vector<ClipPtr> mine;
        for (const ClipPtr& c : clips) {
            if (c->start >= r.b) break;
            if (c->start >= r.a && isTake(c->id) && !isPattern(*c)) mine.push_back(c);
        }
        bool fresh = false;
        for (const Span& g : ground) fresh = fresh || (g.a < r.b && g.b > r.a);
        std::vector<Note> add;
        for (const Note& n : take) {
            if (n.start >= r.a && n.start < r.b) add.push_back(n);
        }
        if (!fresh && add.empty()) {
            // Nothing new here: what the take made stays as it was.
            for (const ClipPtr& c : mine) nextTake.push_back(c->id);
            continue;
        }

        Clip c;
        if (!mine.empty()) {
            c = reframeClip(*mine[0], r.a, r.b, mine[0]->id);
            for (size_t k = 1; k < mine.size(); ++k) {
                for (Note m : mine[k]->notes) {
                    m.start = int32_t(mine[k]->start + m.start - r.a);
                    insertNote(c.notes, m);
                }
            }
        } else {
            c.id = ids.newId();
            c.start = r.a;
            c.length = r.b - r.a;
        }
        for (Note& n : add) n.start = int32_t(n.start - r.a);
        std::stable_sort(add.begin(), add.end(), noteStartsBefore);
        c = mergeNotes(c, add);
        tidyClip(c);
        nextTake.push_back(c.id);
        // Clearing the run takes away the take's own pieces of it and cuts what else was there.
        carveClips(clips, r.a, r.b, ids);
        placeClip(clips, std::make_shared<Clip>(std::move(c)));
        changed = true;
    }

    if (!changed) return out;
    takeClips = std::move(nextTake);
    TrackLane lane = *out->tracks[track];
    lane.clips = std::move(clips);
    setLane(*out, track, std::move(lane));
    return out;
}

// ---- the quantize grid ----

int64_t nearestGridTick(int64_t tick, int32_t grid, float swing, int64_t barTicks) {
    if (grid <= 0) return tick;
    if (barTicks <= 0) barTicks = int64_t(kPPQ) * 4;
    if (!(swing > 0.f)) swing = 0.f;
    if (swing > kMaxSwing) swing = kMaxSwing;
    const int64_t late = int64_t(std::llround(double(swing) * double(grid)));
    const int64_t bar0 = tick - floorMod(tick, barTicks);
    const int64_t p = tick - bar0;
    const int64_t k0 = p / grid;
    int64_t best = bar0, bestGap = p;   // the bar's first line, which never swings
    for (int64_t k = k0 > 0 ? k0 - 1 : 0; k <= k0 + 2; ++k) {
        int64_t pos = k * int64_t(grid);
        if (pos >= barTicks) pos = barTicks;                        // the next bar's first line
        else if (k & 1) pos = std::min(pos + late, barTicks);
        const int64_t gap = pos > p ? pos - p : p - pos;
        if (gap < bestGap || (gap == bestGap && bar0 + pos > best)) {
            best = bar0 + pos;
            bestGap = gap;
        }
    }
    return best;
}

int64_t quantizedTick(int64_t tick, const QuantizeSpec& q, int64_t barTicks) {
    if (q.grid <= 0 || !(q.strength > 0.f)) return tick;
    const double strength = q.strength < 1.f ? double(q.strength) : 1.0;
    const int64_t line = nearestGridTick(tick, q.grid, q.swing, barTicks);
    return tick + int64_t(std::llround(double(line - tick) * strength));
}

std::vector<TakeId> usedTakes(const Arrangement& a) {
    std::vector<TakeId> takes;
    for (const LanePtr& lane : a.tracks) {
        if (!lane) continue;
        for (const Region& r : lane->regions) {
            if (r.take != 0) takes.push_back(r.take);
        }
    }
    std::sort(takes.begin(), takes.end());
    takes.erase(std::unique(takes.begin(), takes.end()), takes.end());
    return takes;
}

int64_t contentEndFrames(const Arrangement& a) {
    const double bpm = safeBpm(a.bpm);
    int64_t end = 0;
    for (const LanePtr& lane : a.tracks) {
        if (!lane) continue;
        for (const ClipPtr& c : lane->clips) {
            if (c) end = std::max(end, ticksToFrames(c->start + c->length, bpm));
        }
        for (const Region& r : lane->regions) end = std::max(end, r.start + r.length);
    }
    return std::min(end, kTapeFrames);
}

int64_t contentEndTicks(const Arrangement& a) {
    const double bpm = safeBpm(a.bpm);
    int64_t end = 0;
    for (const LanePtr& lane : a.tracks) {
        if (!lane) continue;
        for (const ClipPtr& c : lane->clips) {
            if (c) end = std::max(end, c->start + c->length);
        }
        for (const Region& r : lane->regions) end = std::max(end, framesToTicks(r.start + r.length, bpm));
    }
    return std::min(end, tapeLengthTicks(bpm));
}

}  // namespace nr
