// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/pattern.h"

#include <algorithm>
#include <utility>

#include "model/automation.h"

namespace nr {

namespace {

// Writing a pattern out is refused beyond this many notes, as tape_edit refuses a long loop.
constexpr size_t kMaxWrittenNotes = 200000;

int64_t floorMod(int64_t a, int64_t b) {
    const int64_t m = a % b;
    return m < 0 ? m + b : m;
}

// A copy that shares everything: identical() to the input.
ArrangementPtr same(const Arrangement& a) { return std::make_shared<Arrangement>(a); }

bool validStepCount(int steps) { return steps >= 1 && steps <= kMaxPatternSteps; }

// Whether a pattern's lane holds step locks: not a move (model/automation.h), nor anything on the
// modulation slots.
bool isLocks(const AutoLane& l) { return !l.curve && l.slot <= 2; }

const AutoLane* findLane(const Clip& c, int slot, int param) {
    for (const AutoLane& l : c.lanes)
        if (l.slot == slot && l.param == param && !l.curve) return &l;
    return nullptr;
}

// What a lane holds on step i of a pattern, read at the step's middle: kNoLock, or 0..1.
float stepValue(const AutoLane& lane, int i, int32_t step) {
    const float v = laneValueAt(lane, int64_t(i) * step + step / 2);
    return v >= 0.f ? (v <= 1.f ? v : 1.f) : kNoLock;
}

void readSteps(const AutoLane* lane, int steps, int32_t step, float* out) {
    for (int i = 0; i < steps; ++i) out[i] = lane ? stepValue(*lane, i, step) : kNoLock;
}

// A lane that holds these values on the steps: flat over each run of equal values, with a
// point at both ends of the run. No points at all when no step has a lock.
AutoLane stepLane(int slot, int param, const float* v, int steps, int32_t step) {
    AutoLane lane;
    lane.slot = uint8_t(slot);
    lane.param = uint8_t(param);
    bool any = false;
    for (int i = 0; i < steps; ++i) any = any || v[i] >= 0.f;
    if (!any) return lane;
    for (int i = 0; i < steps;) {
        int j = i + 1;
        while (j < steps && v[j] == v[i]) ++j;
        lane.points.push_back({int32_t(int64_t(i) * step), v[i]});
        lane.points.push_back({int32_t(int64_t(j) * step), v[i]});
        i = j;
    }
    return lane;
}

// The lanes of a pattern made again from step values, one function of the step for each.
template <typename StepValue>
std::vector<AutoLane> rebuildLanes(const std::vector<AutoLane>& from, int steps, int32_t step, StepValue value) {
    std::vector<AutoLane> out;
    float v[kMaxPatternSteps];
    for (const AutoLane& l : from) {
        if (!isLocks(l)) continue;
        for (int i = 0; i < steps; ++i) v[i] = value(l, i);
        AutoLane lane = stepLane(l.slot, l.param, v, steps, step);
        if (!lane.points.empty()) out.push_back(std::move(lane));
    }
    return out;
}

void addPoint(AutoLane& lane, int64_t tick, float value) {
    if (!lane.points.empty() && lane.points.back().tick == tick && lane.points.back().value == value) return;
    lane.points.push_back({int32_t(tick), value});
}

// A lane over one pass of a clip's content, repeated until `length` ticks are filled.
AutoLane repeated(const AutoLane& l, int64_t content, int64_t length) {
    if (length <= content) return sliceLane(l, 0, length);
    AutoLane out = l;
    out.points.clear();
    for (int64_t base = 0; base < length; base += content) {
        const AutoLane part = sliceLane(l, 0, std::min(content, length - base));
        const int64_t end = std::min(base + content, length);
        // A pass is a jump from the one before it wherever the curve does not come back to its start.
        addPoint(out, base, laneValueAt(l, 0));
        for (const AutoPoint& p : part.points) addPoint(out, base + p.tick, p.value);
        addPoint(out, end, laneValueBefore(l, end - base));
    }
    return out;
}

// The lanes of `from` that are not locks, over `content` ticks each pass, laid over a loop of
// `length`; and every tick changed by `scale`.
template <typename Scale>
void keepMoves(const Clip& from, int64_t content, int64_t length, Scale scale, std::vector<AutoLane>& out) {
    for (const AutoLane& l : from.lanes) {
        if (isLocks(l) || l.points.empty()) continue;
        AutoLane lane = repeated(l, content, length);
        for (AutoPoint& p : lane.points) p.tick = int32_t(scale(int64_t(p.tick)));
        out.push_back(std::move(lane));
    }
}

int64_t sameTicks(int64_t t) { return t; }

// Where the next clip starts after the one at `index`, or the end of the tape.
int64_t nextStart(const Arrangement& a, int track, int index) {
    const TrackLane& lane = *a.tracks[size_t(track)];
    if (size_t(index) + 1 < lane.clips.size()) return lane.clips[size_t(index) + 1]->start;
    return tapeLengthTicks(a);
}

// A clip's notes as the renderer plays them over `upTo` ticks from its start: a looping clip's
// notes once per pass, each cut where the clip ends. False when there would be too many.
bool writtenOut(const Clip& c, int64_t upTo, std::vector<Note>& out) {
    out.clear();
    const bool loops = c.loopLength > 0 && int64_t(c.loopLength) < c.length;
    const int64_t content = loops ? int64_t(c.loopLength) : c.length;
    upTo = std::min(upTo, c.length);
    if (content <= 0) return true;
    for (int64_t base = 0; base < upTo; base += content) {
        const int64_t passLen = std::min(content, c.length - base);
        for (const Note& n : c.notes) {
            if (int64_t(n.start) >= passLen) break;
            if (n.start < 0 || base + n.start >= upTo) continue;
            if (out.size() >= kMaxWrittenNotes) return false;
            Note m = n;
            m.start = int32_t(base + n.start);
            if (int64_t(m.length) > c.length - m.start) m.length = int32_t(c.length - m.start);
            if (m.length < 1) m.length = 1;
            out.push_back(m);
        }
    }
    return true;
}

bool noteBefore(const Note& x, const Note& y) { return x.start < y.start; }

// The step a note of a pattern's first pass stands on, or -1 for one past the loop.
int stepOfNote(const Clip& c, const Note& n, int32_t step) {
    if (n.start < 0 || n.start >= c.loopLength) return -1;
    return int(n.start / step);
}

// Every note of a step takes the chance and ratchet of the step's first note.
void evenSteps(Clip& c) {
    const int32_t step = patternStep(c);
    if (step <= 0) return;
    for (size_t i = 0; i < c.notes.size(); ++i) {
        const int at = stepOfNote(c, c.notes[i], step);
        if (at < 0) continue;
        for (size_t k = 0; k < i; ++k) {
            if (stepOfNote(c, c.notes[k], step) != at) continue;
            c.notes[i].chance = c.notes[k].chance;
            c.notes[i].ratchet = c.notes[k].ratchet;
            break;
        }
    }
}

// Where the clip may reach: the next clip's start, or the end of the tape.
int64_t roomFrom(const Arrangement& a, const ClipHit& hit) { return nextStart(a, hit.track, hit.index) - hit.clip->start; }

}  // namespace

// ---- what a pattern is ----

bool isPattern(const Clip& c) {
    return validStepCount(c.steps) && c.loopLength >= c.steps && c.loopLength % c.steps == 0;
}

int32_t patternStep(const Clip& c) { return isPattern(c) ? c.loopLength / c.steps : 0; }

int patternRepeats(const Clip& c) {
    if (!isPattern(c) || c.length <= 0) return 0;
    return int((c.length + c.loopLength - 1) / c.loopLength);
}

int stepAt(const Clip& c, int64_t clipTick) {
    const int32_t step = patternStep(c);
    if (step <= 0) return 0;
    return int(floorMod(clipTick, c.loopLength) / step);
}

int64_t patternPlace(const Clip& c, int64_t tapeTick) {
    const int32_t step = patternStep(c);
    if (step <= 0) return tapeTick;
    const int64_t in = floorMod(tapeTick - c.start, c.loopLength);
    const int64_t nearest = ((in + step / 2) / step) % c.steps;
    return c.start + nearest * step;
}

// ---- making one ----

ArrangementPtr addPattern(const Arrangement& a, int track, int64_t at, int steps, IdSource& ids, uint32_t* idOut,
                          int32_t stepTicks) {
    if (idOut) *idOut = 0;
    if (track < 0 || track >= kTracks || !a.tracks[size_t(track)] || at < 0) return same(a);
    if (stepTicks <= 0 || int64_t(kMaxPatternSteps) * stepTicks > INT32_MAX) return same(a);
    if (clipAt(a, track, at)) return same(a);
    int64_t room = tapeLengthTicks(a) - at;
    for (const std::shared_ptr<const Clip>& c : a.tracks[size_t(track)]->clips) {
        if (c->start > at) {
            room = c->start - at;
            break;
        }
    }
    // The count asked for, or the most of the usual counts below it that fit.
    int fit = validStepCount(steps) && int64_t(steps) * stepTicks <= room ? steps : 0;
    for (int i = kPatternStepChoices - 1; i >= 0 && fit == 0; --i) {
        if (kPatternSteps[i] <= steps && int64_t(kPatternSteps[i]) * stepTicks <= room) fit = kPatternSteps[i];
    }
    if (fit == 0) return same(a);
    Clip c;
    c.start = at;
    c.length = int64_t(fit) * stepTicks;
    c.loopLength = int32_t(c.length);
    c.steps = uint8_t(fit);
    ArrangementPtr out = insertClip(a, track, c, ids);
    if (idOut) {
        const ClipHit hit = clipAt(*out, track, at);
        if (hit) *idOut = hit.clip->id;
    }
    return out;
}

ArrangementPtr makePattern(const Arrangement& a, uint32_t clipId, int steps, IdSource& ids, PatternChange* change,
                           int32_t stepTicks) {
    if (change) *change = PatternChange();
    const ClipHit hit = clipById(a, clipId);
    if (!hit || isPattern(*hit.clip) || hit.clip->toy || !validStepCount(steps) || stepTicks <= 0) return same(a);
    if (int64_t(steps) * stepTicks > INT32_MAX) return same(a);
    const Clip& old = *hit.clip;
    const int32_t step = stepTicks;
    // The most steps the clip holds, from those asked for down; a clip shorter than the fewest
    // plays the steps it has.
    int n = int64_t(steps) * step <= old.length ? steps : 0;
    for (int i = kPatternStepChoices - 1; i >= 0 && n == 0; --i)
        if (kPatternSteps[i] <= steps && int64_t(kPatternSteps[i]) * step <= old.length) n = kPatternSteps[i];
    if (n == 0) n = std::min(steps, kPatternSteps[0]);
    const int64_t loop = int64_t(n) * step;

    std::vector<Note> heard;
    if (!writtenOut(old, old.length, heard)) return same(a);
    Clip out = old;
    out.steps = uint8_t(n);
    out.loopLength = int32_t(loop);
    out.notes.clear();
    PatternChange ch;
    for (const Note& note : heard) {
        if (note.start >= loop) {
            ++ch.dropped;
            continue;
        }
        Note m = note;
        m.start = int32_t(((note.start + step / 2) / step % n) * step);
        if (m.start != note.start) ++ch.moved;
        m.length = int32_t(std::min<int64_t>(m.length, old.length - m.start));
        // Two notes of one pitch on one step are one: the later stays.
        for (size_t i = 0; i < out.notes.size(); ++i) {
            if (out.notes[i].start == m.start && out.notes[i].pitch == m.pitch) {
                out.notes.erase(out.notes.begin() + long(i));
                break;
            }
        }
        out.notes.push_back(m);
    }
    std::stable_sort(out.notes.begin(), out.notes.end(), noteBefore);
    out.lanes = rebuildLanes(old.lanes, n, step, [step](const AutoLane& l, int i) { return stepValue(l, i, step); });
    keepMoves(old, clipContent(old), loop, sameTicks, out.lanes);
    evenSteps(out);
    if (change) *change = ch;
    return replaceClip(a, clipId, out, ids);
}

std::vector<AutoLane> playedLanes(const Clip& c) {
    if (!isPattern(c)) return c.lanes;
    const int32_t step = patternStep(c);
    std::vector<AutoLane> out;
    std::vector<uint8_t> done(c.lanes.size(), 0);
    for (size_t i = 0; i < c.lanes.size(); ++i) {
        const AutoLane& l = c.lanes[i];
        if (!l.curve) continue;
        AutoLane lane = l;
        // The steps locked on the same parameter stand out of the curve.
        for (size_t k = 0; k < c.lanes.size(); ++k) {
            const AutoLane& locks = c.lanes[k];
            if (!isLocks(locks) || locks.slot != l.slot || locks.param != l.param) continue;
            done[k] = 1;
            for (int st = 0; st < c.steps; ++st) {
                const float v = stepValue(locks, st, step);
                if (v < 0.f) continue;
                const int64_t a = int64_t(st) * step, b = a + step;
                lane = laySpan(lane, a, b, {{int32_t(a), v}, {int32_t(b), v}}, c.loopLength);
            }
        }
        out.push_back(std::move(lane));
    }
    for (size_t i = 0; i < c.lanes.size(); ++i)
        if (!c.lanes[i].curve && !done[i]) out.push_back(c.lanes[i]);
    return out;
}

ArrangementPtr unmakePattern(const Arrangement& a, uint32_t clipId, IdSource& ids) {
    const ClipHit hit = clipById(a, clipId);
    if (!hit || !isPattern(*hit.clip)) return same(a);
    const Clip& old = *hit.clip;
    Clip out = old;
    out.steps = 0;
    out.loopLength = 0;
    if (!heardPatternNotes(old, hit.track, out.notes)) return same(a);
    out.lanes.clear();
    for (const AutoLane& l : playedLanes(old)) {
        if (l.points.empty()) continue;
        // One pass after another, up to where the clip ends.
        AutoLane lane = l;
        lane.points.clear();
        const int64_t loop = old.loopLength;
        for (int64_t base = 0; base < old.length; base += loop) {
            const int64_t passLen = std::min(loop, old.length - base);
            addPoint(lane, base, laneValueAt(l, 0));
            for (const AutoPoint& p : l.points)
                if (p.tick > 0 && int64_t(p.tick) < passLen) addPoint(lane, base + p.tick, p.value);
            addPoint(lane, base + passLen, laneValueBefore(l, passLen));
        }
        out.lanes.push_back(std::move(lane));
    }
    return replaceClip(a, clipId, out, ids);
}

// ---- its shape ----

ArrangementPtr setPatternSteps(const Arrangement& a, uint32_t clipId, int steps, IdSource& ids) {
    const ClipHit hit = clipById(a, clipId);
    if (!hit || !isPattern(*hit.clip) || !validStepCount(steps) || steps == hit.clip->steps) return same(a);
    const Clip& old = *hit.clip;
    const int32_t step = patternStep(old);
    const int was = old.steps;
    const int64_t loop = int64_t(steps) * step, oldLoop = old.loopLength;

    Clip out = old;
    out.steps = uint8_t(steps);
    out.loopLength = int32_t(loop);
    out.notes.clear();
    // Growing repeats the pattern into the new steps; shrinking keeps the first ones.
    for (int64_t base = 0; base < loop; base += oldLoop) {
        for (const Note& n : old.notes) {
            if (int64_t(n.start) >= oldLoop) break;
            if (base + n.start >= loop) continue;
            Note m = n;
            m.start = int32_t(base + n.start);
            out.notes.push_back(m);
        }
    }
    std::stable_sort(out.notes.begin(), out.notes.end(), [](const Note& x, const Note& y) { return x.start < y.start; });
    out.lanes = rebuildLanes(old.lanes, steps, step, [was, step](const AutoLane& l, int i) { return stepValue(l, i % was, step); });
    keepMoves(old, oldLoop, loop, sameTicks, out.lanes);
    // At least one whole pass, where the next clip leaves room for it.
    if (out.length < loop) out.length = std::max(out.length, std::min(loop, nextStart(a, hit.track, hit.index) - old.start));
    return replaceClip(a, clipId, out, ids);
}

int patternRoom(const Arrangement& a, uint32_t clipId) {
    const ClipHit hit = clipById(a, clipId);
    if (!hit || !isPattern(*hit.clip)) return 0;
    const int64_t room = nextStart(a, hit.track, hit.index) - hit.clip->start;
    return int(std::min<int64_t>(room / hit.clip->loopLength, kMaxPatternRepeats));
}

ArrangementPtr setPatternRepeats(const Arrangement& a, uint32_t clipId, int repeats, IdSource& ids) {
    const ClipHit hit = clipById(a, clipId);
    if (!hit || !isPattern(*hit.clip)) return same(a);
    const Clip& c = *hit.clip;
    const int64_t room = nextStart(a, hit.track, hit.index) - c.start;
    const int whole = int(std::min<int64_t>(room / c.loopLength, kMaxPatternRepeats));
    const int r = clamp(repeats, 1, std::max(1, whole));
    const int64_t length = std::min<int64_t>(int64_t(r) * c.loopLength, room);
    if (length == c.length || length <= 0) return same(a);
    return resizeClip(a, clipId, c.start, length, ids);
}

ArrangementPtr setPatternLength(const Arrangement& a, uint32_t clipId, int64_t length, IdSource& ids) {
    const ClipHit hit = clipById(a, clipId);
    if (!hit || !isPattern(*hit.clip)) return same(a);
    const Clip& c = *hit.clip;
    const int64_t want = clamp<int64_t>(length, 1, roomFrom(a, hit));
    if (want == c.length) return same(a);
    return resizeClip(a, clipId, c.start, want, ids);
}

int64_t nextPatternLength(const Arrangement& a, uint32_t clipId, int64_t barTicks, int dir) {
    const ClipHit hit = clipById(a, clipId);
    if (!hit || !isPattern(*hit.clip) || dir == 0) return hit ? hit.clip->length : 0;
    const Clip& c = *hit.clip;
    const int64_t loop = c.loopLength, now = c.length;
    const int64_t room = std::min<int64_t>(roomFrom(a, hit), int64_t(kMaxPatternRepeats) * loop);
    // Bars count only for a loop that is not a whole number of them; otherwise every bar line
    // a pass can end on is a pass already.
    const bool bars = barTicks > 0 && loop % barTicks != 0;
    if (dir > 0) {
        int64_t next = (now / loop + 1) * loop;
        if (bars) next = std::min(next, (now / barTicks + 1) * barTicks);
        return next <= room ? next : now;
    }
    int64_t prev = (now - 1) / loop * loop;
    if (bars) {
        const int64_t bar = (now - 1) / barTicks * barTicks;
        if (bar >= loop) prev = std::max(prev, bar);
    }
    return prev >= loop ? prev : now;
}

ArrangementPtr setPatternStepTicks(const Arrangement& a, uint32_t clipId, int32_t stepTicks, IdSource& ids) {
    const ClipHit hit = clipById(a, clipId);
    if (!hit || !isPattern(*hit.clip) || stepTicks <= 0 || stepTicks > 4 * kPPQ) return same(a);
    const Clip& old = *hit.clip;
    const int64_t was = patternStep(old), now = stepTicks;
    if (now == was || int64_t(old.steps) * now > INT32_MAX) return same(a);
    // Ticks of the old pattern, measured as the new one measures them.
    auto scale = [was, now](int64_t t) { return t * now / was; };

    Clip out = old;
    out.loopLength = int32_t(int64_t(old.steps) * now);
    out.notes.clear();
    for (const Note& n : old.notes) {
        if (n.start < 0 || n.start >= old.loopLength) continue;   // a pattern holds one pass
        Note m = n;
        const int64_t step = n.start / was, in = n.start % was;
        m.start = int32_t(step * now + scale(in));
        m.length = int32_t(clamp<int64_t>(scale(n.length), 1, INT32_MAX));
        m.micro = int16_t(clamp<int64_t>(scale(n.micro), INT16_MIN, INT16_MAX));
        out.notes.push_back(m);
    }
    std::stable_sort(out.notes.begin(), out.notes.end(), noteBefore);
    out.lanes = rebuildLanes(old.lanes, old.steps, stepTicks,
                             [was](const AutoLane& l, int i) { return stepValue(l, i, int32_t(was)); });
    keepMoves(old, old.loopLength, old.loopLength, scale, out.lanes);
    // As many passes as before, where there is room for them.
    out.length = clamp<int64_t>(scale(old.length), 1, roomFrom(a, hit));
    return replaceClip(a, clipId, out, ids);
}

// ---- locks ----

float lockAt(const Clip& c, int step, int slot, int param) {
    const int32_t s = patternStep(c);
    if (s <= 0 || step < 0 || step >= c.steps) return kNoLock;
    const AutoLane* lane = findLane(c, slot, param);
    return lane ? stepValue(*lane, step, s) : kNoLock;
}

uint64_t lockedSteps(const Clip& c) {
    const int32_t s = patternStep(c);
    if (s <= 0) return 0;
    const int n = std::min<int>(c.steps, 64);
    uint64_t bits = 0;
    for (const AutoLane& l : c.lanes) {
        if (!isLocks(l)) continue;
        for (int i = 0; i < n; ++i)
            if (laneValueAt(l, int64_t(i) * s + s / 2) >= 0.f) bits |= uint64_t(1) << i;
    }
    return bits;
}

Clip withLock(const Clip& c, int step, int slot, int param, float value) {
    const int32_t s = patternStep(c);
    if (s <= 0 || step < 0 || step >= c.steps || slot < 0 || slot > 2 || param < 0 || param >= kParamsPerModule)
        return c;
    float v[kMaxPatternSteps];
    readSteps(findLane(c, slot, param), c.steps, s, v);
    v[step] = value >= 0.f ? (value <= 1.f ? value : 1.f) : kNoLock;
    return setAutoLane(c, stepLane(slot, param, v, c.steps, s));
}

Clip withoutLocks(const Clip& c, int step) {
    const int32_t s = patternStep(c);
    if (s <= 0 || step < 0 || step >= c.steps) return c;
    Clip out = c;
    out.lanes = rebuildLanes(c.lanes, c.steps, s, [step, s](const AutoLane& l, int i) {
        return i == step ? kNoLock : stepValue(l, i, s);
    });
    // Moves are not locks: they stay as they were.
    for (const AutoLane& l : c.lanes)
        if (!isLocks(l)) out.lanes.push_back(l);
    return out;
}

// ---- notes ----

void joinStep(const std::vector<Note>& notes, Note& n) {
    for (const Note& o : notes) {
        if (o.start > n.start) break;   // in order of start
        if (o.start != n.start || o.pitch == n.pitch) continue;
        n.chance = o.chance;
        n.ratchet = o.ratchet;
        return;
    }
}

Clip foldIntoPattern(const Clip& c, const std::vector<Note>& tapeNotes) {
    if (!isPattern(c)) return c;
    std::vector<Note> batch;
    batch.reserve(tapeNotes.size());
    for (const Note& n : tapeNotes) {
        Note m = n;
        m.start = int32_t(patternPlace(c, n.start) - c.start);
        joinStep(c.notes, m);
        batch.push_back(m);
    }
    std::stable_sort(batch.begin(), batch.end(), noteBefore);
    return mergeNotes(c, batch);
}

// ---- chance and ratchet ----

StepPlay stepPlayOf(const Clip& c, int step) {
    StepPlay out;
    const int32_t s = patternStep(c);
    if (s <= 0 || step < 0 || step >= c.steps) return out;
    for (const Note& n : c.notes) {
        if (stepOfNote(c, n, s) != step) continue;
        if (out.notes == 0) {
            out.chance = n.chance;
            out.ratchet = n.ratchet;
        }
        ++out.notes;
    }
    return out;
}

namespace {

template <typename Change>
Clip changeStep(const Clip& c, int step, Change change) {
    const int32_t s = patternStep(c);
    if (s <= 0 || step < 0 || step >= c.steps) return c;
    Clip out = c;
    for (Note& n : out.notes)
        if (stepOfNote(out, n, s) == step) change(n);
    return out;
}

}  // namespace

Clip withStepChance(const Clip& c, int step, int chance) {
    const uint8_t v = uint8_t(clamp(chance, 0, 100));
    return changeStep(c, step, [v](Note& n) { n.chance = v; });
}

Clip withStepRatchet(const Clip& c, int step, int ratchet) {
    const uint8_t v = uint8_t(clamp(ratchet, 1, kMaxStepRatchet));
    return changeStep(c, step, [v](Note& n) { n.ratchet = v; });
}

uint32_t stepRoll(int track, int64_t tapeTick) {
    // splitmix64's finaliser over the place: neighbouring steps and tracks come out unrelated.
    uint64_t x = uint64_t(tapeTick) * 0x9E3779B97F4A7C15ull + (uint64_t(uint32_t(track)) + 1u) * 0xD1B54A32D192ED03ull;
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ull;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBull;
    x ^= x >> 31;
    return uint32_t(x % 100u);
}

bool patternNotePlays(const Note& n, int track, int64_t tapeTick) {
    if (n.chance >= 100) return true;
    if (n.chance == 0) return false;
    return stepRoll(track, tapeTick) < uint32_t(n.chance);
}

void ratchetSpan(int32_t step, int32_t length, int reps, int j, int64_t* on, int64_t* off) {
    const int64_t len = length > 1 ? length : 1;
    const int64_t s = step > 0 ? step : len;
    reps = clamp(reps, 1, kMaxNoteRatchet);
    j = clamp(j, 0, reps - 1);
    *on = int64_t(j) * s / reps;
    if (j == reps - 1 && len >= s) {
        *off = len;   // the last repeat holds to the note's end
        return;
    }
    const int64_t gate = std::max<int64_t>(1, std::min(len, s) / reps);
    *off = *on + gate;
}

bool heardPatternNotes(const Clip& c, int track, std::vector<Note>& out) {
    if (!isPattern(c)) return writtenOut(c, c.length, out);
    out.clear();
    const int32_t step = patternStep(c);
    const int64_t loop = c.loopLength;
    for (int64_t base = 0; base < c.length; base += loop) {
        const int64_t passLen = std::min(loop, c.length - base);
        for (const Note& n : c.notes) {
            if (int64_t(n.start) >= passLen) break;
            if (n.start < 0) continue;
            const int64_t at = base + n.start;
            if (!patternNotePlays(n, track, c.start + at)) continue;
            const int reps = clamp(int(n.ratchet), 1, kMaxNoteRatchet);
            for (int j = 0; j < reps; ++j) {
                int64_t on = 0, off = 0;
                ratchetSpan(step, n.length, reps, j, &on, &off);
                const int64_t s = at + on;
                if (s >= c.length) break;
                if (out.size() >= kMaxWrittenNotes) return false;
                Note m = n;
                m.start = int32_t(s);
                m.length = int32_t(clamp<int64_t>(std::min(off - on, c.length - s), 1, INT32_MAX));
                m.chance = 100;
                m.ratchet = 1;
                out.push_back(m);
            }
        }
    }
    std::stable_sort(out.begin(), out.end(), noteBefore);
    return true;
}

bool usesStepPlay(const Clip& c) {
    if (!isPattern(c)) return false;
    for (const Note& n : c.notes)
        if (n.chance < 100 || n.ratchet > 1) return true;
    return false;
}

// ---- copying steps ----

CopiedSteps copySteps(const Clip& c, int first, int count, bool notes) {
    CopiedSteps out;
    const int32_t s = patternStep(c);
    if (s <= 0 || count <= 0) return out;
    count = std::min<int>(count, c.steps);
    out.count = count;
    out.stepTicks = s;
    out.notes = notes;
    for (int k = 0; k < count; ++k) {
        const int src = int(floorMod(first + k, c.steps));
        if (notes) {
            for (const Note& n : c.notes) {
                if (stepOfNote(c, n, s) != src) continue;
                Note m = n;
                m.start = int32_t(int64_t(k) * s + (n.start - int64_t(src) * s));
                out.stepNotes.push_back(m);
            }
        }
        for (const AutoLane& l : c.lanes) {
            if (!isLocks(l) || l.points.empty()) continue;
            const float v = stepValue(l, src, s);
            if (v < 0.f) continue;
            CopiedSteps::Lock lock;
            lock.step = k;
            lock.slot = l.slot;
            lock.param = l.param;
            lock.value = v;
            out.locks.push_back(lock);
        }
    }
    std::stable_sort(out.stepNotes.begin(), out.stepNotes.end(), noteBefore);
    return out;
}

Clip pasteSteps(const Clip& c, int at, int span, const CopiedSteps& from, unsigned slots) {
    const int32_t s = patternStep(c);
    if (s <= 0 || from.empty() || from.stepTicks <= 0 || span <= 0) return c;
    span = std::min<int>(span, c.steps);
    // Which of this pattern's steps take which of the copied ones.
    int source[kMaxPatternSteps];
    for (int i = 0; i < kMaxPatternSteps; ++i) source[i] = -1;
    for (int k = 0; k < span; ++k) source[floorMod(at + k, c.steps)] = k % from.count;

    Clip out = c;
    if (from.notes) {
        std::vector<Note> kept;
        kept.reserve(c.notes.size() + from.stepNotes.size());
        for (const Note& n : c.notes) {
            const int st = stepOfNote(c, n, s);
            if (st >= 0 && source[st] >= 0) continue;   // replaced
            kept.push_back(n);
        }
        const int64_t was = from.stepTicks;
        for (int st = 0; st < c.steps; ++st) {
            if (source[st] < 0) continue;
            for (const Note& n : from.stepNotes) {
                if (int64_t(n.start) / was != source[st]) continue;
                Note m = n;
                const int64_t in = int64_t(n.start) - int64_t(source[st]) * was;
                m.start = int32_t(int64_t(st) * s + in * s / was);
                m.length = int32_t(clamp<int64_t>(int64_t(n.length) * s / was, 1, INT32_MAX));
                m.micro = int16_t(clamp<int64_t>(int64_t(n.micro) * s / was, INT16_MIN, INT16_MAX));
                kept.push_back(m);
            }
        }
        std::stable_sort(kept.begin(), kept.end(), noteBefore);
        out.notes.swap(kept);
    }

    // Locks, a parameter at a time: those this pattern has lanes for, in their order, then those
    // only the copy has. Lanes that are not locks stay as they are.
    auto pasted = [&](int slot, int param) {
        float v[kMaxPatternSteps];
        readSteps(findLane(c, slot, param), c.steps, s, v);
        if ((slots >> slot) & 1u) {
            for (int st = 0; st < c.steps; ++st) {
                if (source[st] < 0) continue;
                v[st] = kNoLock;
                for (const CopiedSteps::Lock& l : from.locks)
                    if (l.step == source[st] && l.slot == slot && l.param == param) v[st] = l.value;
            }
        }
        return stepLane(slot, param, v, c.steps, s);
    };
    std::vector<AutoLane> lanes;
    for (const AutoLane& l : c.lanes) {
        if (!isLocks(l)) {
            lanes.push_back(l);
            continue;
        }
        AutoLane lane = pasted(l.slot, l.param);
        if (!lane.points.empty()) lanes.push_back(std::move(lane));
    }
    for (size_t i = 0; i < from.locks.size(); ++i) {
        const CopiedSteps::Lock& l = from.locks[i];
        if (findLane(c, l.slot, l.param)) continue;
        bool seen = false;
        for (size_t k = 0; k < i && !seen; ++k) seen = from.locks[k].slot == l.slot && from.locks[k].param == l.param;
        if (seen) continue;
        AutoLane lane = pasted(l.slot, l.param);
        if (!lane.points.empty()) lanes.push_back(std::move(lane));
    }
    out.lanes.swap(lanes);
    return out;
}

bool rejoinPatternLanes(const Clip& left, const Clip& right, Clip& k) {
    const int32_t s = patternStep(k);
    if (s <= 0 || k.length != left.length + right.length) return false;
    const int64_t loop = k.loopLength;
    // The value the two pieces play at a tick of the joined stretch, each piece's lane read
    // within its own loop.
    auto played = [&left, &right](const AutoLane* l, const AutoLane* r, int64_t tick) {
        const bool onLeft = tick < left.length;
        const Clip& piece = onLeft ? left : right;
        const AutoLane* lane = onLeft ? l : r;
        if (!lane) return kNoLock;
        int64_t local = onLeft ? tick : tick - left.length;
        if (piece.loopLength > 0 && piece.loopLength < piece.length) local = floorMod(local, piece.loopLength);
        const float v = laneValueAt(*lane, local);
        return v >= 0.f ? v : kNoLock;
    };
    std::vector<AutoLane> lanes;
    std::vector<std::pair<int, int>> seen;
    const Clip* sides[2] = {&left, &right};
    for (const Clip* side : sides) {
        for (const AutoLane& any : side->lanes) {
            if (any.curve) continue;           // a move: below
            if (any.slot > 2) return false;   // not a lock: written out instead
            const std::pair<int, int> key(any.slot, any.param);
            if (std::find(seen.begin(), seen.end(), key) != seen.end()) continue;
            seen.push_back(key);
            const AutoLane* l = findLane(left, any.slot, any.param);
            const AutoLane* r = findLane(right, any.slot, any.param);
            // Each step's value from where it first plays, then every other place it plays
            // must agree, at the step's start and its middle.
            float v[kMaxPatternSteps];
            for (int i = 0; i < k.steps; ++i) v[i] = played(l, r, int64_t(i) * s + s / 2);
            for (int64_t base = 0; base < k.length; base += loop) {
                for (int i = 0; i < k.steps; ++i) {
                    const int64_t at = base + int64_t(i) * s;
                    if (at < k.length && played(l, r, at) != v[i]) return false;
                    if (at + s / 2 < k.length && played(l, r, at + s / 2) != v[i]) return false;
                }
            }
            AutoLane lane = stepLane(any.slot, any.param, v, k.steps, s);
            if (!lane.points.empty()) lanes.push_back(std::move(lane));
        }
    }
    // Moves: the whole pass is in the piece that holds one. The curve is right when the pieces play
    // it, at every place it could turn and just before.
    const bool fromLeft = left.length >= loop;
    if (!fromLeft && right.length < loop && (curveCount(left) > 0 || curveCount(right) > 0)) return false;
    const Clip& whole = fromLeft ? left : right;
    const int64_t turn = fromLeft ? 0 : floorMod(-left.length, loop);
    for (const Clip* side : sides)
        for (const AutoLane& l : side->lanes)
            if (l.curve && !l.points.empty() && !findCurve(whole, l.slot, l.param, l.module)) return false;
    for (const AutoLane& l : whole.lanes) {
        if (!l.curve || l.points.empty()) continue;
        AutoLane lane = turn == 0 ? sliceLane(l, 0, loop) : rotateLane(l, turn, loop);
        const AutoLane* sideLane[2] = {findCurve(left, l.slot, l.param, l.module), findCurve(right, l.slot, l.param, l.module)};
        for (int k2 = 0; k2 < 2; ++k2) {
            if (!sideLane[k2]) return false;
            const Clip& piece = *sides[k2];
            const int64_t at = k2 == 0 ? 0 : left.length;
            std::vector<int64_t> ticks;
            for (const AutoPoint& p : sideLane[k2]->points) ticks.push_back(p.tick);
            for (const AutoPoint& p : lane.points) ticks.push_back(floorMod(p.tick - at, loop));
            for (int64_t t : ticks) {
                if (t >= std::min(piece.length, loop)) continue;
                const float want = laneValueAt(*sideLane[k2], t), got = laneValueAt(lane, floorMod(at + t, loop));
                if (want - got > 0.002f || got - want > 0.002f) return false;
            }
        }
        thinPoints(lane.points, 0.0005f, lane.hold);
        lanes.push_back(std::move(lane));
    }
    k.lanes.swap(lanes);
    return true;
}

}  // namespace nr
