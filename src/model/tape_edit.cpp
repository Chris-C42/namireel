// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/tape_edit.h"

#include <algorithm>
#include <utility>

#include "model/automation.h"
#include "model/chord_follow.h"
#include "model/compare.h"
#include "model/pattern.h"
#include "model/toy_clip.h"

namespace nr {

namespace {

using ClipPtr = std::shared_ptr<const Clip>;

bool validTrack(int t) { return t >= 0 && t < kTracks; }

// A copy that shares every lane: identical() to the input until a lane is replaced.
std::shared_ptr<Arrangement> copyOf(const Arrangement& a) { return std::make_shared<Arrangement>(a); }

void setLane(Arrangement& a, int track, TrackLane&& lane) {
    a.tracks[size_t(track)] = std::make_shared<TrackLane>(std::move(lane));
}

bool loops(const Clip& c) { return c.loopLength > 0 && int64_t(c.loopLength) < c.length; }

// Writing a loop out as notes is refused beyond this many: a one-tick loop over a whole tape
// would be millions.
constexpr size_t kMaxUnrolledNotes = 200000;

// The notes a clip sounds, written out over its whole length: a looping clip's notes once per
// pass, each ending no later than the clip does. This is what the renderer plays.
bool unrolledNotes(const Clip& c, std::vector<Note>& out) {
    out.clear();
    const int64_t content = loops(c) ? int64_t(c.loopLength) : c.length;
    if (content <= 0) return true;
    for (int64_t base = 0; base < c.length; base += content) {
        const int64_t passLen = std::min(content, c.length - base);
        for (const Note& n : c.notes) {
            if (int64_t(n.start) >= passLen) break;   // notes are in order of start
            if (n.start < 0) continue;
            if (out.size() >= kMaxUnrolledNotes) return false;
            Note m = n;
            const int64_t at = base + n.start;
            m.start = int32_t(at);
            if (int64_t(m.length) > c.length - at) m.length = int32_t(c.length - at);
            if (m.length < 1) m.length = 1;
            out.push_back(m);
        }
    }
    return true;
}

bool noteOrder(const Note& a, const Note& b) {
    if (a.start != b.start) return a.start < b.start;
    if (a.pitch != b.pitch) return a.pitch < b.pitch;
    if (a.length != b.length) return a.length < b.length;
    return a.velocity < b.velocity;
}

bool sameNotes(std::vector<Note> a, std::vector<Note> b) {
    if (a.size() != b.size()) return false;
    std::sort(a.begin(), a.end(), noteOrder);
    std::sort(b.begin(), b.end(), noteOrder);
    for (size_t i = 0; i < a.size(); ++i)
        if (!equal(a[i], b[i])) return false;
    return true;
}

// ---- automation ----

void addPoint(AutoLane& lane, int64_t tick, float value) {
    AutoPoint p;
    p.tick = int32_t(tick);
    p.value = value;
    // Two points with the same place and value say nothing more than one.
    if (!lane.points.empty() && lane.points.back().tick == p.tick && lane.points.back().value == p.value) return;
    lane.points.push_back(p);
}

// A clip's lane written out over the clip's whole length and moved on by `shift` ticks, with a
// point at each end, so that it can stand beside another clip's lane without the curve between
// the two changing. A looping clip's lane is written once per pass.
void unrollLane(const Clip& c, const AutoLane& lane, int64_t shift, AutoLane& out) {
    if (lane.points.empty() || c.length <= 0) return;
    const int64_t content = loops(c) ? int64_t(c.loopLength) : c.length;
    for (int64_t base = 0; base < c.length; base += content) {
        const int64_t passLen = std::min(content, c.length - base);
        addPoint(out, shift + base, laneValueAt(lane, 0));
        for (const AutoPoint& p : lane.points)
            if (p.tick > 0 && int64_t(p.tick) < passLen) addPoint(out, shift + base + p.tick, p.value);
        addPoint(out, shift + base + passLen, laneValueBefore(lane, passLen));
    }
}

bool sameTarget(const AutoLane& a, const AutoLane& b) { return a.slot == b.slot && a.param == b.param && a.module == b.module; }

std::vector<AutoLane> joinedLanes(const Clip& left, const Clip& right) {
    const std::vector<AutoLane> ll = playedLanes(left), rl = playedLanes(right);
    const int64_t end = left.length + right.length;
    std::vector<AutoLane> out;
    for (const AutoLane& l : ll) {
        if (l.points.empty()) continue;
        AutoLane lane = l;
        lane.points.clear();
        unrollLane(left, l, 0, lane);
        bool both = false;
        for (const AutoLane& r : rl) {
            if (r.points.empty() || !sameTarget(l, r) || both) continue;
            unrollLane(right, r, left.length, lane);
            lane.curve = l.curve || r.curve;
            both = true;
        }
        if (!both && l.curve) {
            addPoint(lane, left.length, kNoLock);
            addPoint(lane, end, kNoLock);
        }
        out.push_back(std::move(lane));
    }
    for (const AutoLane& r : rl) {
        if (r.points.empty()) continue;
        bool done = false;
        for (const AutoLane& l : ll) done = done || (!l.points.empty() && sameTarget(l, r));
        if (done) continue;
        AutoLane lane = r;
        lane.points.clear();
        if (r.curve) {
            addPoint(lane, 0, kNoLock);
            addPoint(lane, left.length, kNoLock);
        }
        unrollLane(right, r, left.length, lane);
        out.push_back(std::move(lane));
    }
    return out;
}

// ---- loops that carry on ----

// When `right` is carrying on the loop of `left`, the one looping clip the two were cut from.
// It is tried both ways (the loop as the left clip has it, and the right clip's loop turned
// back) and kept only if it sounds exactly what the two clips sound.
bool rejoinedLoop(const Clip& left, const Clip& right, const std::vector<Note>& sounds, Clip& out) {
    const int64_t loop = left.loopLength;
    if (!sameFollow(left, right)) return false;
    if (loop <= 0 || right.loopLength != left.loopLength || left.length + right.length <= loop) return false;
    // Automation is written out instead, except a pattern's locks, which are checked step by step.
    const bool lanes = !left.lanes.empty() || !right.lanes.empty();
    if (lanes && !(isPattern(left) && isPattern(right) && left.steps == right.steps)) return false;

    Clip k = left;
    k.length = left.length + right.length;
    std::vector<Note> heard;
    if (left.length >= loop) {
        k.notes.clear();
        for (const Note& n : left.notes)
            if (int64_t(n.start) < loop) k.notes.push_back(n);
        if (unrolledNotes(k, heard) && sameNotes(heard, sounds) && (!lanes || rejoinPatternLanes(left, right, k))) {
            out = k;
            return true;
        }
    }
    if (right.length >= loop) {
        const int64_t turn = left.length % loop;
        k.notes.clear();
        for (const Note& n : right.notes) {
            if (int64_t(n.start) >= loop) continue;
            Note m = n;
            m.start = int32_t((int64_t(n.start) + turn) % loop);
            k.notes.push_back(m);
        }
        std::stable_sort(k.notes.begin(), k.notes.end(), [](const Note& x, const Note& y) { return x.start < y.start; });
        if (unrolledNotes(k, heard) && sameNotes(heard, sounds) && (!lanes || rejoinPatternLanes(left, right, k))) {
            out = k;
            return true;
        }
    }
    return false;
}

struct Found {
    int track = -1;
    int index = -1;
    explicit operator bool() const { return track >= 0; }
};

Found findRegion(const Arrangement& a, uint32_t id) {
    Found f;
    const RegionHit hit = regionById(a, id);
    if (hit) {
        f.track = hit.track;
        f.index = hit.index;
    }
    return f;
}

}  // namespace

// ---- the piece under a point ----

PieceHit pieceAt(const Arrangement& a, int track, int64_t tick, int64_t frame) {
    PieceHit out;
    const ClipHit clip = clipAt(a, track, tick);
    if (clip) {
        out.kind = PieceKind::Clip;
        out.track = track;
        out.id = clip.clip->id;
        out.range = rangeFromTicks(a, clip.clip->start, clip.clip->start + clip.clip->length);
        return out;
    }
    const RegionHit region = regionAt(a, track, frame);
    if (region) {
        out.kind = PieceKind::Region;
        out.track = track;
        out.id = region.region->id;
        out.range = rangeFromFrames(a, region.region->start, region.region->start + region.region->length);
    }
    return out;
}

Clipboard copyPiece(const Arrangement& a, const PieceHit& piece) {
    if (piece.kind == PieceKind::Clip) return copyRange(a, piece.track, piece.range, kRangeClips);
    if (piece.kind == PieceKind::Region) return copyRange(a, piece.track, piece.range, kRangeRegions);
    return Clipboard();
}

ArrangementPtr removePiece(const Arrangement& a, const PieceHit& piece) {
    if (piece.kind == PieceKind::Clip) return removeClip(a, piece.id);
    if (piece.kind == PieceKind::Region) return removeRegion(a, piece.id);
    return copyOf(a);
}

// ---- cuts ----

ArrangementPtr splitPiece(const Arrangement& a, const PieceHit& piece, int64_t tick, int64_t frame,
                          IdSource& ids) {
    if (piece.kind == PieceKind::Clip) return splitClip(a, piece.id, tick, ids);
    if (piece.kind == PieceKind::Region) return splitRegion(a, piece.id, frame, ids);
    return copyOf(a);
}

ArrangementPtr splitAtEdges(const Arrangement& a, int track, const TapeRange& range, unsigned kinds,
                            IdSource& ids) {
    ArrangementPtr out = copyOf(a);
    if (!validTrack(track)) return out;
    if (kinds & kRangeClips) {
        const int64_t edges[2] = {range.tickStart, range.tickEnd};
        for (int64_t edge : edges) {
            const ClipHit hit = clipAt(*out, track, edge);
            if (hit && edge > hit.clip->start) out = splitClip(*out, hit.clip->id, edge, ids);
        }
    }
    if (kinds & kRangeRegions) {
        const int64_t edges[2] = {range.frameStart, range.frameEnd};
        for (int64_t edge : edges) {
            const RegionHit hit = regionAt(*out, track, edge);
            if (hit && edge > hit.region->start) out = splitRegion(*out, hit.region->id, edge, ids);
        }
    }
    return out;
}

// ---- joins ----

bool regionsJoin(const Region& left, const Region& right) {
    if (left.take == 0 || left.take != right.take) return false;
    if (left.start + left.length != right.start) return false;
    if (left.reversed != right.reversed || left.gain != right.gain) return false;
    // Reversed, the tape's later piece holds the take's earlier frames.
    return left.reversed ? right.offset + right.length == left.offset : left.offset + left.length == right.offset;
}

Clip joinedClip(const Clip& left, const Clip& right, int track) {
    if (left.length <= 0 || right.length <= 0 || left.start + left.length != right.start) return left;

    // Two pieces of one toy become it again. A toy and anything else stay two: its notes are not
    // written down anywhere to be joined.
    if (isToy(left) || isToy(right)) {
        Clip whole;
        return rejoinToy(left, right, whole) ? whole : left;
    }

    std::vector<Note> notes, more;
    if (!unrolledNotes(left, notes) || !unrolledNotes(right, more)) return left;
    for (Note n : more) {
        n.start = int32_t(int64_t(n.start) + left.length);
        notes.push_back(n);
    }

    Clip out;
    if (rejoinedLoop(left, right, notes, out)) return out;

    // Written out, a pattern's steps play as they were heard: chance decided, ratchets as notes.
    if (usesStepPlay(left) || usesStepPlay(right)) {
        if (!heardPatternNotes(left, track, notes) || !heardPatternNotes(right, track, more)) return left;
        for (Note n : more) {
            n.start = int32_t(int64_t(n.start) + left.length);
            notes.push_back(n);
        }
    }

    out = left;
    out.length = left.length + right.length;
    out.loopLength = 0;
    out.steps = 0;   // written out, it is no longer a pattern
    out.notes.swap(notes);
    // Each piece's moves and locks as they play, written out over its own ground. Where only one
    // piece has a move of a parameter, the other leaves it at the sound's own value, as before the
    // join (a lane from before there were moves holds its value there).
    out.lanes = joinedLanes(left, right);
    return out;
}

ArrangementPtr joinClips(const Arrangement& a, uint32_t leftId, uint32_t rightId) {
    auto out = copyOf(a);
    const ClipHit l = clipById(a, leftId), r = clipById(a, rightId);
    if (!l || !r || l.track != r.track || r.index != l.index + 1) return out;
    if (l.clip->start + l.clip->length != r.clip->start) return out;
    // Pieces that move with the chords differently cannot be one clip that moves: they are written
    // out as they sound now.
    const bool alike = sameFollow(*l.clip, *r.clip);
    Clip joined = alike ? joinedClip(*l.clip, *r.clip, l.track)
                        : joinedClip(writtenOut(a, l.track, *l.clip), writtenOut(a, r.track, *r.clip), l.track);
    if (joined.length != l.clip->length + r.clip->length) return out;   // too much to write out
    joined.id = l.clip->id;
    TrackLane lane = *a.tracks[size_t(l.track)];
    lane.clips[size_t(l.index)] = std::make_shared<Clip>(std::move(joined));
    lane.clips.erase(lane.clips.begin() + r.index);
    setLane(*out, l.track, std::move(lane));
    return out;
}

ArrangementPtr joinRegions(const Arrangement& a, uint32_t leftId, uint32_t rightId) {
    auto out = copyOf(a);
    const Found l = findRegion(a, leftId), r = findRegion(a, rightId);
    if (!l || !r || l.track != r.track || r.index != l.index + 1) return out;
    TrackLane lane = *a.tracks[size_t(l.track)];
    const Region left = lane.regions[size_t(l.index)], right = lane.regions[size_t(r.index)];
    if (!regionsJoin(left, right)) return out;
    Region joined = left;
    joined.length = left.length + right.length;
    if (left.reversed) joined.offset = right.offset;   // the span's first take frame is the right piece's
    lane.regions[size_t(l.index)] = joined;
    lane.regions.erase(lane.regions.begin() + r.index);
    setLane(*out, l.track, std::move(lane));
    return out;
}

ArrangementPtr joinAt(const Arrangement& a, int track, int64_t tick, int64_t frame, JoinCount* count) {
    if (count) *count = JoinCount();
    if (!validTrack(track) || !a.tracks[size_t(track)]) return copyOf(a);
    const TrackLane& lane = *a.tracks[size_t(track)];

    const ClipHit clip = clipAt(a, track, tick);
    if (clip) {
        const std::vector<ClipPtr>& cs = lane.clips;
        const int i = clip.index;
        const bool before = i > 0 && cs[size_t(i) - 1]->start + cs[size_t(i) - 1]->length == clip.clip->start;
        const bool after = size_t(i) + 1 < cs.size() && cs[size_t(i) + 1]->start == clip.clip->start + clip.clip->length;
        // On the seam itself, that seam; otherwise the one ahead, then the one behind.
        const bool takeBefore = before && (tick == clip.clip->start || !after);
        if (!takeBefore && !after) return copyOf(a);
        const uint32_t leftId = takeBefore ? cs[size_t(i) - 1]->id : clip.clip->id;
        const uint32_t rightId = takeBefore ? clip.clip->id : cs[size_t(i) + 1]->id;
        ArrangementPtr out = joinClips(a, leftId, rightId);
        if (count && !identical(a, *out)) count->joined = 1;
        return out;
    }

    const RegionHit region = regionAt(a, track, frame);
    if (!region) return copyOf(a);
    const std::vector<Region>& rs = lane.regions;
    const int i = region.index;
    const Region& here = rs[size_t(i)];
    const bool before = i > 0 && rs[size_t(i) - 1].start + rs[size_t(i) - 1].length == here.start;
    const bool after = size_t(i) + 1 < rs.size() && rs[size_t(i) + 1].start == here.start + here.length;
    const bool takeBefore = before && (frame == here.start || !after);
    if (!takeBefore && !after) return copyOf(a);
    const Region& left = takeBefore ? rs[size_t(i) - 1] : here;
    const Region& right = takeBefore ? here : rs[size_t(i) + 1];
    if (!regionsJoin(left, right)) {
        if (count) count->refused = 1;
        return copyOf(a);
    }
    if (count) count->joined = 1;
    return joinRegions(a, left.id, right.id);
}

ArrangementPtr joinInRange(const Arrangement& a, int track, const TapeRange& range, unsigned kinds,
                           JoinCount* count) {
    JoinCount n;
    ArrangementPtr out = copyOf(a);
    if (validTrack(track) && a.tracks[size_t(track)]) {
        if (kinds & kRangeClips) {
            // Each join shortens the list by one, so the same place is looked at again.
            for (size_t i = 0; i + 1 < out->tracks[size_t(track)]->clips.size();) {
                const std::vector<ClipPtr>& cs = out->tracks[size_t(track)]->clips;
                const int64_t seam = cs[i]->start + cs[i]->length;
                if (seam == cs[i + 1]->start && seam > range.tickStart && seam < range.tickEnd) {
                    ArrangementPtr next = joinClips(*out, cs[i]->id, cs[i + 1]->id);
                    if (!identical(*out, *next)) {
                        out = next;
                        ++n.joined;
                        continue;
                    }
                }
                ++i;
            }
        }
        if (kinds & kRangeRegions) {
            for (size_t i = 0; i + 1 < out->tracks[size_t(track)]->regions.size();) {
                const std::vector<Region>& rs = out->tracks[size_t(track)]->regions;
                const int64_t seam = rs[i].start + rs[i].length;
                if (seam == rs[i + 1].start && seam > range.frameStart && seam < range.frameEnd) {
                    if (regionsJoin(rs[i], rs[i + 1])) {
                        out = joinRegions(*out, rs[i].id, rs[i + 1].id);
                        ++n.joined;
                        continue;
                    }
                    ++n.refused;
                }
                ++i;
            }
        }
    }
    if (count) *count = n;
    return out;
}

// ---- several tracks at once ----

bool TapeClipboard::empty() const {
    for (const Clipboard& l : lanes)
        if (!l.empty()) return false;
    return true;
}

int64_t TapeClipboard::ticks() const {
    int64_t n = 0;
    for (const Clipboard& l : lanes)
        if (l.kinds & kRangeClips) n = std::max(n, l.ticks);
    return n;
}

int64_t TapeClipboard::frames() const {
    int64_t n = 0;
    for (const Clipboard& l : lanes)
        if (l.kinds & kRangeRegions) n = std::max(n, l.frames);
    return n;
}

int TapeClipboard::pieces() const {
    size_t n = 0;
    for (const Clipboard& l : lanes) n += l.clips.size() + l.regions.size();
    return int(n);
}

TapeClipboard copyTracks(const Arrangement& a, int trackFrom, int trackTo, const TapeRange& range) {
    TapeClipboard out;
    if (trackFrom > trackTo) std::swap(trackFrom, trackTo);
    trackFrom = clamp(trackFrom, 0, kTracks - 1);
    trackTo = clamp(trackTo, 0, kTracks - 1);
    for (int t = trackFrom; t <= trackTo; ++t) {
        Clipboard lane = copyRange(a, t, range, kRangeBoth);
        // Only what was found: an empty kind would wipe that kind where the lane is dropped.
        lane.kinds = (lane.clips.empty() ? 0u : unsigned(kRangeClips)) | (lane.regions.empty() ? 0u : unsigned(kRangeRegions));
        out.lanes.push_back(std::move(lane));
    }
    return out;
}

ArrangementPtr eraseTracks(const Arrangement& a, int trackFrom, int trackTo, const TapeRange& range,
                           IdSource& ids) {
    ArrangementPtr out = copyOf(a);
    if (trackFrom > trackTo) std::swap(trackFrom, trackTo);
    trackFrom = clamp(trackFrom, 0, kTracks - 1);
    trackTo = clamp(trackTo, 0, kTracks - 1);
    for (int t = trackFrom; t <= trackTo; ++t) out = eraseRange(*out, t, range, kRangeBoth, ids);
    return out;
}

bool dropLandsFree(const Arrangement& a, int track, const TapeRange& at, const TapeClipboard& clipboard) {
    for (size_t i = 0; i < clipboard.lanes.size(); ++i) {
        const int t = track + int(i);
        if (!validTrack(t) || !a.tracks[size_t(t)]) continue;
        const Clipboard& cb = clipboard.lanes[i];
        const TrackLane& lane = *a.tracks[size_t(t)];
        if (cb.kinds & kRangeClips) {
            const int64_t from = at.tickStart, to = at.tickStart + cb.ticks;
            for (const ClipPtr& c : lane.clips)
                if (c && c->start < to && c->start + c->length > from) return false;
        }
        if (cb.kinds & kRangeRegions) {
            const int64_t from = at.frameStart, to = at.frameStart + cb.frames;
            for (const Region& r : lane.regions)
                if (r.start < to && r.start + r.length > from) return false;
        }
    }
    return true;
}

ArrangementPtr dropTracks(const Arrangement& a, int track, const TapeRange& at, const TapeClipboard& clipboard,
                          IdSource& ids) {
    ArrangementPtr out = copyOf(a);
    for (size_t i = 0; i < clipboard.lanes.size(); ++i) {
        const int t = track + int(i);
        if (!validTrack(t)) break;
        if (clipboard.lanes[i].empty()) continue;
        out = dropClipboard(*out, t, at, clipboard.lanes[i], ids);
    }
    return out;
}

// ---- markers ----

ArrangementPtr addMarker(const Arrangement& a, int64_t tick) {
    auto out = copyOf(a);
    if (tick < 0 || tick > tapeLengthTicks(a)) return out;
    std::vector<int64_t>& m = out->markers;
    const auto at = std::lower_bound(m.begin(), m.end(), tick);
    if (at != m.end() && *at == tick) return out;
    m.insert(at, tick);
    return out;
}

ArrangementPtr removeMarker(const Arrangement& a, int64_t tick) {
    auto out = copyOf(a);
    std::vector<int64_t>& m = out->markers;
    const auto at = std::lower_bound(m.begin(), m.end(), tick);
    if (at != m.end() && *at == tick) m.erase(at);
    return out;
}

int markerNear(const Arrangement& a, int64_t tick, int64_t slack) {
    int best = -1;
    int64_t bestGap = slack + 1;
    for (size_t i = 0; i < a.markers.size(); ++i) {
        const int64_t gap = a.markers[i] > tick ? a.markers[i] - tick : tick - a.markers[i];
        if (gap < bestGap) {
            bestGap = gap;
            best = int(i);
        }
    }
    return best;
}

int64_t markerBefore(const Arrangement& a, int64_t tick) {
    int64_t out = -1;
    for (int64_t m : a.markers) {
        if (m >= tick) break;
        out = m;
    }
    return out;
}

int64_t markerAfter(const Arrangement& a, int64_t tick) {
    for (int64_t m : a.markers)
        if (m > tick) return m;
    return -1;
}

}  // namespace nr
