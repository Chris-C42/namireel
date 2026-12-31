// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/toy_clip.h"

#include <algorithm>
#include <utility>

#include "model/automation.h"
#include "model/chord_play.h"
#include "model/compare.h"
#include "model/music.h"

namespace nr {

namespace {

ArrangementPtr same(const Arrangement& a) { return std::make_shared<Arrangement>(a); }

int64_t floorDiv(int64_t a, int64_t b) {
    const int64_t q = a / b;
    return a % b != 0 && (a < 0) != (b < 0) ? q - 1 : q;
}
int64_t floorMod(int64_t a, int64_t b) { return a - floorDiv(a, b) * b; }

int64_t beatTicks(const Arrangement& a) { return int64_t(kPPQ) * 4 / (a.sigDen > 0 ? a.sigDen : 4); }
int64_t barTicks(const Arrangement& a) { return std::max<int64_t>(1, ticksPerBar(a.sigNum > 0 ? a.sigNum : 4, a.sigDen > 0 ? a.sigDen : 4)); }

void addPoint(std::vector<AutoPoint>& points, int64_t tick, float value) {
    if (!points.empty() && points.back().tick == tick && points.back().value == value) return;
    points.push_back({int32_t(tick), value});
}

// A lane over `content` ticks, played pass after pass over `length`.
AutoLane writtenOut(const AutoLane& l, int64_t content, int64_t length) {
    if (content <= 0 || length <= content) return sliceLane(l, 0, length);
    AutoLane out = l;
    out.points.clear();
    for (int64_t base = 0; base < length; base += content) {
        const int64_t pass = std::min(content, length - base);
        addPoint(out.points, base, laneValueAt(l, 0));
        for (const AutoPoint& p : l.points)
            if (p.tick > 0 && int64_t(p.tick) < pass) addPoint(out.points, base + p.tick, p.value);
        addPoint(out.points, base + pass, laneValueBefore(l, pass));
    }
    return out;
}

// The notes voices are read from at each place on the tape: a chord's, looked up once a chord.
class Voices {
public:
    Voices(const Toy& toy, const Arrangement& a) : a_(a) {
        const int root = nearestScaleNote(toy.base, a.root, a.scale);
        int octave = 0;
        const int degree = degreeOf(root, a.root, a.scale, &octave);
        degree_ = degree >= 0 ? degree : 0;
        octave_ = octave;
        // C4 leaves a chord where the lane has it; half an octave either side still does.
        shift_ = int(floorDiv(int64_t(toy.base) - 54, 12)) * 12;
    }

    int note(int64_t tick, int voice) {
        if (voice < 0) voice = 0;
        find(tick);
        if (count_ > 0) return foldToMidi(notes_[voice % count_] + voice / count_ * 12 + shift_);
        return foldToMidi(scaleNote(a_.root, a_.scale, degree_ + 2 * voice, octave_));
    }

private:
    void find(int64_t tick) {
        if (tick >= from_ && tick < to_) return;
        // The first chord that starts after the tick; the one before it may still sound.
        const std::vector<ChordEvent>& all = a_.chords;
        size_t lo = 0, hi = all.size();
        while (lo < hi) {
            const size_t mid = (lo + hi) / 2;
            if (all[mid].start <= tick) lo = mid + 1;
            else hi = mid;
        }
        count_ = 0;
        from_ = tick;
        to_ = lo < all.size() ? all[lo].start : INT64_MAX;
        if (lo == 0) return;
        const ChordEvent& e = all[lo - 1];
        const int64_t end = e.start + e.length;
        if (tick >= end) return;
        to_ = std::min(to_, end);
        Chord chord = e.chord;
        chord.octave = 0;   // the lane is harmony: the toy's base places it, not the octave the chord was played in
        count_ = chordNotes(chord, a_.root, a_.scale, notes_);
    }

    const Arrangement& a_;
    int degree_ = 0, octave_ = 4, shift_ = 0;
    int64_t from_ = 0, to_ = 0;   // the stretch `notes_` holds for
    int notes_[kMaxChordNotes] = {};
    int count_ = 0;
};

bool noteBefore(const Note& x, const Note& y) { return x.start != y.start ? x.start < y.start : x.pitch < y.pitch; }

int64_t roomFrom(const Arrangement& a, const ClipHit& hit) {
    const TrackLane& lane = *a.tracks[size_t(hit.track)];
    const size_t next = size_t(hit.index) + 1;
    return (next < lane.clips.size() ? lane.clips[next]->start : tapeLengthTicks(a)) - hit.clip->start;
}

}  // namespace

bool isToy(const Clip& c) { return c.toy != nullptr && c.loopLength > 0; }

int32_t toyPassTicks(const Clip& c) { return isToy(c) ? clamp(c.loopLength, kMinToyPass, kMaxToyPass) : 0; }

int64_t toyPassStart(const Clip& c, int64_t tapeTick) {
    if (!isToy(c)) return c.start;
    const int64_t pass = toyPassTicks(c), first = c.start - c.toy->offset;
    return first + floorDiv(tapeTick - first, pass) * pass;
}

int toyVoiceNote(const Toy& toy, const Arrangement& a, int64_t tapeTick, int voice) {
    return Voices(toy, a).note(tapeTick, voice);
}

void toyNotes(const Clip& c, const Arrangement& a, bool pads, std::vector<Note>& out) {
    out.clear();
    if (!isToy(c) || c.length <= 0) return;
    const Toy& toy = *c.toy;
    const int32_t pass = toyPassTicks(c);
    const int32_t gate = kToyGates[clamp<int>(toy.v[kToyGate], 0, kToyGateChoices - 1)];
    Voices voices(toy, a);
    std::vector<ToyHit> hits;
    bool made = false;
    for (int64_t base = -int64_t(toy.offset); base < c.length; base += pass) {
        if (base + pass <= 0) continue;
        // Without vary every pass is the same one, worked out once.
        if (toy.vary || !made) toyPass(toy, pass, passRoll(toy, c.start + base), hits);
        made = true;
        for (const ToyHit& h : hits) {
            const int64_t at = base + h.tick;
            if (at < 0) continue;
            if (at >= c.length) break;
            const size_t thing = size_t(h.thing % kToyThings);
            Note n;
            n.start = int32_t(at);
            n.length = int32_t(std::min<int64_t>(gate, c.length - at));
            n.velocity = h.velocity;
            n.pitch = uint8_t(pads ? kFirstPadNote + clamp<int>(toy.v[kToyPad + thing], 0, 15)
                                   : voices.note(c.start + at, toy.v[kToyVoice + thing]));
            // The same note from another thing at the same moment: one, the harder.
            bool doubled = false;
            for (size_t k = out.size(); k > 0 && out[k - 1].start == n.start && !doubled; --k) {
                if (out[k - 1].pitch != n.pitch) continue;
                out[k - 1].velocity = std::max(out[k - 1].velocity, n.velocity);
                doubled = true;
            }
            if (!doubled) out.push_back(n);
        }
    }
    std::sort(out.begin(), out.end(), noteBefore);
}

Clip playedToy(const Clip& c, const Arrangement& a, bool pads) {
    Clip out;
    out.id = c.id;
    out.start = c.start;
    out.length = c.length;
    out.drum = c.drum;
    toyNotes(c, a, pads, out.notes);
    const int64_t content = clipContent(c);
    for (const AutoLane& l : c.lanes)
        if (!l.points.empty()) out.lanes.push_back(writtenOut(l, content, c.length));
    return out;
}

// ---- making and changing one ----

std::vector<int32_t> toyPassChoices(const Arrangement& a) {
    std::vector<int32_t> out;
    auto add = [&out](int64_t ticks) {
        if (ticks >= kMinToyPass && ticks <= kMaxToyPass) out.push_back(int32_t(ticks));
    };
    const int64_t beat = beatTicks(a), bar = barTicks(a);
    add(beat);
    add(2 * beat);
    for (int bars : {1, 2, 3, 4, 6, 8, 12, 16}) add(bars * bar);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    if (out.empty()) out.push_back(kPPQ);
    return out;
}

ArrangementPtr addToy(const Arrangement& a, int track, int64_t at, const Toy& toy, int32_t pass, int64_t length,
                      IdSource& ids, uint32_t* idOut) {
    if (idOut) *idOut = 0;
    if (track < 0 || track >= kTracks || !a.tracks[size_t(track)] || at < 0 || length <= 0) return same(a);
    if (clipAt(a, track, at)) return same(a);
    int64_t room = tapeLengthTicks(a) - at;
    for (const std::shared_ptr<const Clip>& c : a.tracks[size_t(track)]->clips) {
        if (c->start > at) {
            room = c->start - at;
            break;
        }
    }
    if (room < std::min(length, beatTicks(a))) return same(a);
    Clip c;
    c.start = at;
    c.length = std::min(length, room);
    c.loopLength = clamp(pass, kMinToyPass, kMaxToyPass);
    Toy t = tidyToy(toy);
    t.offset = 0;
    c.toy = std::make_shared<const Toy>(t);
    ArrangementPtr out = insertClip(a, track, c, ids);
    if (idOut) {
        const ClipHit hit = clipAt(*out, track, at);
        if (hit) *idOut = hit.clip->id;
    }
    return out;
}

ArrangementPtr setToy(const Arrangement& a, uint32_t clipId, const Toy& toy, IdSource& ids) {
    const ClipHit hit = clipById(a, clipId);
    if (!hit || !isToy(*hit.clip)) return same(a);
    Toy t = tidyToy(toy);
    t.offset = hit.clip->toy->offset;
    if (equal(t, *hit.clip->toy)) return same(a);
    Clip c = *hit.clip;
    c.toy = std::make_shared<const Toy>(t);
    return replaceClip(a, clipId, c, ids);
}

ArrangementPtr rerollToy(const Arrangement& a, uint32_t clipId, IdSource& ids) {
    const ClipHit hit = clipById(a, clipId);
    return hit && isToy(*hit.clip) ? setToy(a, clipId, rerolled(*hit.clip->toy), ids) : same(a);
}

ArrangementPtr setToyPass(const Arrangement& a, uint32_t clipId, int32_t pass, IdSource& ids) {
    const ClipHit hit = clipById(a, clipId);
    pass = clamp(pass, kMinToyPass, kMaxToyPass);
    if (!hit || !isToy(*hit.clip) || pass == hit.clip->loopLength) return same(a);
    Clip c = *hit.clip;
    const int64_t was = clipContent(c);
    c.loopLength = pass;
    const int64_t now = clipContent(c);
    for (AutoLane& l : c.lanes)
        if (!l.points.empty()) l = writtenOut(l, was, now);
    if (c.toy->offset >= pass) {
        Toy t = *c.toy;
        t.offset %= pass;
        c.toy = std::make_shared<const Toy>(t);
    }
    return replaceClip(a, clipId, c, ids);
}

ArrangementPtr setToyLength(const Arrangement& a, uint32_t clipId, int64_t length, IdSource& ids) {
    const ClipHit hit = clipById(a, clipId);
    if (!hit || !isToy(*hit.clip)) return same(a);
    const int64_t want = clamp<int64_t>(length, 1, roomFrom(a, hit));
    if (want == hit.clip->length) return same(a);
    return resizeClip(a, clipId, hit.clip->start, want, ids);
}

ArrangementPtr toyToNotes(const Arrangement& a, uint32_t clipId, bool pads, IdSource& ids) {
    const ClipHit hit = clipById(a, clipId);
    if (!hit || !isToy(*hit.clip)) return same(a);
    return replaceClip(a, clipId, playedToy(*hit.clip, a, pads), ids);
}

ArrangementPtr toysUnderToNotes(const Arrangement& a, int track, const std::vector<Note>& notes, int64_t from,
                                int64_t to, bool pads, IdSource& ids) {
    ArrangementPtr out = same(a);
    if (track < 0 || track >= kTracks || !a.tracks[size_t(track)]) return out;
    for (const std::shared_ptr<const Clip>& c : a.tracks[size_t(track)]->clips) {
        if (!isToy(*c)) continue;
        bool under = false;
        for (const Note& n : notes)
            under = under || (n.start >= from && n.start < to && n.start >= c->start && n.start < c->start + c->length);
        if (under) out = toyToNotes(*out, c->id, pads, ids);
    }
    return out;
}

// ---- for the edits of edit.h and tape_edit.h ----

ToyPtr shiftedToy(const Clip& c, int64_t shift) {
    if (!isToy(c) || shift == 0) return c.toy;
    Toy t = *c.toy;
    t.offset = int32_t(floorMod(int64_t(t.offset) + shift, toyPassTicks(c)));
    return equal(t, *c.toy) ? c.toy : std::make_shared<const Toy>(t);
}

bool rejoinToy(const Clip& left, const Clip& right, Clip& out) {
    if (!isToy(left) || !isToy(right) || left.loopLength != right.loopLength) return false;
    if (left.start + left.length != right.start || !sameToy(shiftedToy(left, left.length), right.toy)) return false;
    Clip whole = left;
    whole.length = left.length + right.length;
    if (!left.lanes.empty() || !right.lanes.empty()) {
        // Moves: the left piece must hold a whole pass of them, and cutting the whole again must
        // give the right piece's.
        if (left.length < left.loopLength) return false;
        struct Ids : IdSource {
            uint32_t newId() override { return 2; }
        } ids;
        // On a tape of its own, at its start and as long in ticks as a tape can be.
        whole.id = 1;
        whole.start = 0;
        const ArrangementPtr on = insertClip(*setTempo(*emptyArrangement(), kMaxBpm), 0, whole, ids);
        const ArrangementPtr cut = splitClip(*on, 1, left.length, ids);
        const std::vector<std::shared_ptr<const Clip>>& pieces = cut->tracks[0]->clips;
        if (pieces.size() != 2) return false;
        Clip l = left, r = right;
        l.id = 1;
        l.start = 0;
        r.id = 2;
        r.start = left.length;
        if (!equal(*pieces[0], l) || !equal(*pieces[1], r)) return false;
        whole.id = left.id;
        whole.start = left.start;
    }
    out = whole;
    return true;
}

}  // namespace nr
