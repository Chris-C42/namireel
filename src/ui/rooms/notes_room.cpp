// SPDX-License-Identifier: GPL-3.0-or-later
// The NOTES room's cursor, edits, and controls. Its picture is in notes_draw.cpp, and what is
// particular to pattern clips (lock mode, making and shaping them, the lock strip) in
// notes_pattern.cpp.
#include "ui/rooms/notes_room.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "model/chord_follow.h"
#include "model/music.h"
#include "model/pattern.h"
#include "model/toy_clip.h"
#include "ui/rooms/desk.h"
#include "ui/rooms/edits.h"
#include "ui/rooms/key_surface.h"
#include "ui/rooms/params.h"
#include "ui/sound/kit_ui.h"

namespace nr {

namespace {

// How fast a full push of a stick moves each of the cursor's values.
constexpr float kTimeRate = 16.f;       // grid steps a second
constexpr float kPitchRate = 12.f;      // rows a second
constexpr float kLengthRate = 8.f;      // grid steps a second
constexpr float kVelocityRate = 80.f;   // of 127, a second
const float kRates[4] = {kTimeRate, kPitchRate, kLengthRate, kVelocityRate};

constexpr int kMaxLengthSteps = 256;
constexpr double kAuditionSeconds = 0.25;   // how long a placed or moved note sounds
constexpr float kStickStep = 0.5f;          // PLAY: the left stick steps once past this
constexpr double kStickRepeat = 0.25;       // ... and again this often while held there

constexpr int kRowsScale = 22;     // rows on screen: three octaves of a seven-note scale
constexpr int kRowsTwelve = 24;    // two octaves of semitones
constexpr int kRepeatPositions = 64;   // R2 orange in a pattern: repeats 1..64 as positions
constexpr float kCountRate = 12.f;     // R2 white in a pattern: steps of the count a second at a full push

NoteRef refOf(const Note& n) {
    NoteRef r;
    r.tick = n.start;
    r.pitch = n.pitch;
    return r;
}

// A note of a clip with its start as a tape tick.
Note onTape(const NoteHit& hit) {
    Note n = hit.note();
    n.start = int32_t(hit.tick());
    return n;
}

int64_t floorMod(int64_t a, int64_t b) {
    const int64_t m = a % b;
    return m < 0 ? m + b : m;
}

}  // namespace

// ---- RowMap ----

void RowMap::set(Kind kind, int root, int scale) {
    kind_ = kind;
    root_ = root;
    scale_ = scale;
    count_ = 0;
    for (int p = 0; p < 128; ++p) {
        bool own = true;
        if (kind == Pads) own = p >= kFirstPad && p < kFirstPad + kPads;
        else if (kind == Scale) own = inScale(p, root, scale);
        if (own) {
            pitch_[count_] = uint8_t(p);
            half_[p] = int16_t(2 * count_);
            ++count_;
        } else {
            // Between the row below (if any) and the row to come.
            half_[p] = kind == Pads ? int16_t(kNone) : int16_t(2 * count_ - 1);
        }
    }
    for (int i = count_; i < 128; ++i) pitch_[i] = count_ > 0 ? pitch_[count_ - 1] : 0;
    if (count_ == 0) count_ = 1;   // never without a row, whatever the scale table says
}

int RowMap::target(int pitch, int rows) const {
    pitch = clamp(pitch, 0, 127);
    int h = half_[pitch];
    if (h <= kNone) h = pitch < kFirstPad ? 0 : 2 * (count_ - 1);
    if ((h & 1) == 0) return h / 2 + rows;
    const int below = (h - 1) / 2;
    return rows > 0 ? below + rows : below + 1 + rows;
}

int RowMap::step(int pitch, int rows) const {
    if (rows == 0 && shows(pitch)) return pitch;
    return pitch_[clamp(target(pitch, rows), 0, count_ - 1)];
}

bool RowMap::stepFits(int pitch, int rows) const {
    if (rows == 0) return true;
    const int t = target(pitch, rows);
    return t >= 0 && t < count_;
}

// ---- measures ----

NotesRoom::NotesRoom() : pages_(*this) {}

int NotesRoom::tapeGrid(const Studio& s) const {
    return gridChoice(s.prefs.rollGrid) >= 0 ? s.prefs.rollGrid : kPPQ / 4;
}

// In a pattern the grid is its steps; elsewhere the player's grid.
int NotesRoom::gridTicks(const Studio& s) const {
    const ClipHit p = pattern(s);
    return p ? patternStep(*p.clip) : tapeGrid(s);
}

bool NotesRoom::drumGrid(const Studio& s) const { return KeySurface::pads(s); }

bool NotesRoom::stopped(const Studio& s) const { return !s.transport && !s.live.playing && !s.live.counting; }

// On a toy the keys only play: it makes its own notes.
bool NotesRoom::stepEntry(const Studio& s) const { return s.in.play && s.play && stopped(s) && !toy(s); }

int64_t NotesRoom::tapeTicks(const Studio& s) const { return tapeLengthTicks(s.arr()); }

ClipHit NotesRoom::patternAt(const Studio& s, int64_t tick) const {
    ClipHit hit = clipAt(s.arr(), s.focus(), tick);
    if (hit && !isPattern(*hit.clip)) hit = ClipHit();
    return hit;
}

ClipHit NotesRoom::pattern(const Studio& s) const { return patternAt(s, tick_); }

int NotesRoom::cursorStep(const Studio& s) const {
    const ClipHit p = pattern(s);
    return p ? stepAt(*p.clip, tick_ - p.clip->start) : -1;
}

// The grid line at or before a tick. Lines are counted from each bar line, so a bar that the
// grid does not divide evenly starts a fresh count. In a pattern the lines are its steps, and a
// tick in a later pass stands for the same step in the first, where the notes are.
int64_t NotesRoom::gridFloor(const Studio& s, int64_t tick) const {
    if (tick < 0) tick = 0;
    const ClipHit p = patternAt(s, tick);
    if (p) {
        const Clip& c = *p.clip;
        const int64_t in = (tick - c.start) % c.loopLength;
        return c.start + in - in % patternStep(c);
    }
    return tick - (tick % bar(s)) % tapeGrid(s);
}

// Whole grid steps along the tape. Inside a pattern the cursor goes a step at a time through its
// loop, and past either end of the loop it leaves the pattern: onto the tape after the clip, or
// the grid line before it. Coming onto a pattern from the tape it lands on the pattern's first
// step, or from after it on the last.
int64_t NotesRoom::stepped(const Studio& s, int64_t tick, int steps) const {
    const int64_t b = bar(s), g = tapeGrid(s);
    const int64_t end = tapeTicks(s);
    int64_t t = gridFloor(s, tick);
    for (; steps > 0; --steps) {
        const ClipHit p = patternAt(s, t);
        if (p) {
            const Clip& c = *p.clip;
            const int64_t next = t + patternStep(c);
            if (next < c.start + c.loopLength) {
                t = next;
                continue;
            }
            if (c.start + c.length >= end) break;
            t = c.start + c.length;
            continue;
        }
        const int64_t b0 = t - t % b;
        const int64_t f = t - (t - b0) % g;
        const int64_t n = f + g < b0 + b ? f + g : b0 + b;
        if (n >= end) break;
        const ClipHit q = patternAt(s, n);
        t = q ? q.clip->start : n;   // a pattern starting on the way is met at its start
    }
    for (; steps < 0; ++steps) {
        const ClipHit p = patternAt(s, t);
        if (p) {
            const Clip& c = *p.clip;
            if (t - patternStep(c) >= c.start) {
                t -= patternStep(c);
                continue;
            }
            if (c.start <= 0) break;
            t = gridFloor(s, c.start - 1);
            continue;
        }
        if (t <= 0) break;
        t = gridFloor(s, t - 1);
    }
    return clamp<int64_t>(t, 0, end - 1);
}

const RowMap& NotesRoom::rowMap(const Studio& s) const {
    const Arrangement& a = s.arr();
    const RowMap::Kind kind =
        drumGrid(s) ? RowMap::Pads : (s.prefs.rollAllTwelve ? RowMap::AllTwelve : RowMap::Scale);
    if (!rows_.is(kind, a.root, a.scale)) rows_.set(kind, a.root, a.scale);
    return rows_;
}

int NotesRoom::rowsShown(const Studio& s) const {
    const RowMap& map = rowMap(s);
    const int want = map.kind() == RowMap::Pads ? RowMap::kPads : (map.kind() == RowMap::AllTwelve ? kRowsTwelve : kRowsScale);
    return map.rows() < want ? map.rows() : want;
}

NoteHit NotesRoom::under(const Studio& s) const {
    return noteUnder(s.arr(), s.focus(), tick_, tick_ + gridTicks(s), pitch_);
}

bool NotesRoom::selected(const NoteRef& r) const {
    for (const NoteRef& q : selection_)
        if (q.tick == r.tick && q.pitch == r.pitch) return true;
    return false;
}

void NotesRoom::viewSpan(const Studio& s, int64_t* from, int64_t* to) const {
    const ClipHit p = pattern(s);
    if (p) {
        *from = p.clip->start;
        *to = p.clip->start + p.clip->loopLength;
        return;
    }
    *from = viewStart_;
    *to = viewStart_ + bar(s) * (s.prefs.rollBars > 0 ? s.prefs.rollBars : 2);
}

std::string NotesRoom::rowName(const Studio& s, int pitch) const {
    if (rowMap(s).kind() != RowMap::Pads) {
        const Arrangement& a = s.arr();
        return noteName(pitch, keyPrefersFlats(a.root, a.scale));
    }
    const int pad = pitch - RowMap::kFirstPad;
    char buf[48];
    const ModuleState& m = s.doc.project().sounds[size_t(s.focus())].instrument;
    const ModuleInfo* info = m.id.empty() ? nullptr : s.registry.find(m.id.c_str());
    // A sample kit's pads are named by their samples, which live in the sound's kit (wave 6).
    const std::string kitName = kitui::isKit(m) ? kitui::padLabel(m, pad) : std::string();
    const char* name = !kitName.empty() ? kitName.c_str() : (info ? padNameOf(*info, pad, m.params.data()) : nullptr);
    if (name && *name) std::snprintf(buf, sizeof buf, "%d %s", pad + 1, name);
    else std::snprintf(buf, sizeof buf, "%d", pad + 1);
    return buf;
}

// ---- the cursor and the view ----

void NotesRoom::centreRows(const Studio& s) {
    const RowMap& map = rowMap(s);
    const int shown = rowsShown(s);
    const int h = map.shows(pitch_) ? map.half(pitch_) : 0;
    const int row = h > 0 ? h / 2 : 0;
    rowLow_ = clamp(row - shown / 2, 0, map.rows() - shown);
}

void NotesRoom::ensureVisible(const Studio& s) {
    const ClipHit p = pattern(s);
    if (p) {
        // A pattern's loop fills the width.
        viewStart_ = p.clip->start;
    } else {
        const int64_t b = bar(s);
        const int64_t span = b * (s.prefs.rollBars > 0 ? s.prefs.rollBars : 2);
        viewStart_ -= viewStart_ % b;
        if (tick_ < viewStart_) viewStart_ = tick_ - tick_ % b;
        if (tick_ >= viewStart_ + span) viewStart_ = tick_ - tick_ % b - (span - b);
        if (viewStart_ < 0) viewStart_ = 0;
    }

    // Rows: a row of margin above and below the cursor where the map has one.
    const RowMap& map = rowMap(s);
    const int shown = rowsShown(s);
    const int h = map.shows(pitch_) ? map.half(pitch_) : 0;
    const int lowRow = h > 0 ? h / 2 : 0, highRow = h > 0 ? (h + 1) / 2 : 0;
    if (lowRow < rowLow_ + 1) rowLow_ = lowRow - 1;
    if (highRow > rowLow_ + shown - 2) rowLow_ = highRow - shown + 2;
    rowLow_ = clamp(rowLow_, 0, map.rows() - shown);
}

// With the tape stopped the playhead goes where the cursor goes, so Start plays from the
// place being worked on.
void NotesRoom::follow(Studio& s) {
    const Arrangement& a = s.arr();
    if (tick_ < a.loopOut || !a.loop) walkedOff_ = false;
    if (stopped(s) && !s.scrubbing) s.locate(s.frameAtTick(walkedOff_ ? a.loopIn : tick_));
}

// Puts the cursor's pitch among the notes that are here. `fresh`: the cursor has not been on
// this track before, so it goes to the first note from where it stands (or, on empty tape, to
// the root of the tape's key in the track's octave).
void NotesRoom::adoptPitch(const Studio& s, bool fresh) {
    const RowMap& map = rowMap(s);
    const Arrangement& a = s.arr();
    const ClipHit clip = clipAt(a, s.focus(), tick_);
    if (map.kind() == RowMap::Pads) {
        // The pads all show at once, so there is nothing to look for: the first pad, unless
        // the cursor is already on one.
        if (fresh || !map.shows(pitch_)) pitch_ = RowMap::kFirstPad;
        centreRows(s);
        return;
    }
    int lo = 128, hi = -1, first = -1, any = -1;
    if (clip) {
        for (const Note& n : clip.clip->notes) {
            lo = n.pitch < lo ? n.pitch : lo;
            hi = n.pitch > hi ? n.pitch : hi;
            if (any < 0) any = n.pitch;
            if (first < 0 && clip.clip->start + n.start >= tick_) first = n.pitch;
        }
    }
    if (hi >= 0) {
        if (fresh || pitch_ < lo || pitch_ > hi) pitch_ = first >= 0 ? first : any;
    } else if (fresh) {
        const int octave = KeySurface::kBaseOctave + s.doc.project().sounds[size_t(s.focus())].octave;
        pitch_ = foldToMidi(scaleNote(a.root, a.scale, 0, octave));
    }
    centreRows(s);
}

void NotesRoom::syncTrack(Studio& s) {
    if (track_ == s.focus()) return;
    quiet(s);
    endGesture();
    selection_.clear();
    lastStep_.clear();
    stepHeld_ = 0;
    track_ = s.focus();
    adoptPitch(s, true);
    if (curveMode()) {
        curveSel_ = false;
        refreshTargets(s);
        rideCurve(s);
    }
}

void NotesRoom::validateSelection(const Studio& s) {
    size_t kept = 0;
    for (size_t i = 0; i < selection_.size(); ++i)
        if (noteAt(s.arr(), s.focus(), selection_[i])) selection_[kept++] = selection_[i];
    selection_.resize(kept);
}

void NotesRoom::enter(Studio& s) {
    endGesture();
    hold_.cancel();
    selection_.clear();
    aHeld_ = selectHeld_ = false;
    walkedOff_ = false;
    page = 0;
    const bool fresh = track_ != s.focus();
    track_ = s.focus();
    seenGrid_ = gridTicks(s);
    tick_ = gridFloor(s, std::min(s.playheadTick(), tapeTicks(s) - 1));
    // With no clip under the playhead (as right after recording one, when the tape has run
    // on), start at the nearest clip instead: the one before, else the one after.
    if (!clipAt(s.arr(), track_, tick_)) {
        ClipHit near = neighbourClip(s, track_, -1);
        if (!near) near = neighbourClip(s, track_, 1);
        if (near) tick_ = gridFloor(s, near.clip->start);
    }
    seenGrid_ = gridTicks(s);
    adoptPitch(s, fresh);
    seenKind_ = int(rowMap(s).kind());
    seenRevision_ = s.doc.arrangementRevision();
    seenTape_ = s.host.tapeName();
    lastStep_.clear();
    ensureVisible(s);
}

void NotesRoom::setCursor(Studio& s, int64_t tick, int pitch) {
    syncTrack(s);
    endGesture();
    tick_ = gridFloor(s, clamp<int64_t>(tick, 0, tapeTicks(s) - 1));
    pitch_ = clamp(pitch, 0, 127);
    if (rowMap(s).kind() == RowMap::Pads) pitch_ = clamp(pitch_, int(RowMap::kFirstPad), RowMap::kFirstPad + RowMap::kPads - 1);
    seenGrid_ = gridTicks(s);
    ensureVisible(s);
}

bool NotesRoom::moveCursor(Studio& s, int steps, int rows) {
    syncTrack(s);
    const RowMap& map = rowMap(s);
    if (steps != 0 && !stepping_) walkedOff_ = false;
    const int64_t tick = steps != 0 ? stepped(s, tick_, steps) : tick_;

    if (g_.kind == Gesture::Drag) {
        // The notes in hand come along. They keep their shape: when one of them would leave
        // the tape, the rows, or the pattern it is in, that way is closed and the other may
        // still be open.
        int64_t dTick = g_.dTick + (tick - tick_);
        int dRows = g_.dRows + rows;
        if (!dragFits(s, dTick, dRows)) {
            if (dragFits(s, dTick, g_.dRows)) dRows = g_.dRows;
            else if (dragFits(s, g_.dTick, dRows)) dTick = g_.dTick;
            else return false;
        }
        if (dTick == g_.dTick && dRows == g_.dRows) return false;
        const int pitchBefore = pitch_;
        const bool timeMoved = dTick != g_.dTick;
        tick_ += dTick - g_.dTick;
        g_.dTick = dTick;
        g_.dRows = dRows;
        pitch_ = map.step(g_.pitch0, dRows);
        applyDrag(s);
        if (pitch_ != pitchBefore) {
            const NoteHit hit = under(s);
            audition(s, pitch_, hit ? hit.note().velocity : defVelocity_);
        }
        if (timeMoved) follow(s);
        ensureVisible(s);
        return true;
    }

    int pitch = pitch_;
    for (int left = rows; left != 0; left += left > 0 ? -1 : 1) {
        const int dir = left > 0 ? 1 : -1;
        int next = map.step(pitch, dir);
        // A note in this column that sits between two rows (off the scale) is a stop on the
        // way, so the cursor can reach it.
        const Arrangement& a = s.arr();
        const ClipHit clip = clipAt(a, s.focus(), tick);
        if (clip && map.kind() == RowMap::Scale) {
            const int64_t g = gridTicks(s);
            for (const Note& n : clip.clip->notes) {
                const int64_t at = clip.clip->start + n.start;
                if (at >= tick + g) break;
                if (at + n.length <= tick) continue;
                const int p = n.pitch;
                if (dir > 0 ? (p > pitch && p < next) : (p < pitch && p > next)) next = p;
            }
        }
        if (next == pitch) break;
        pitch = next;
    }
    if (tick == tick_ && pitch == pitch_) return false;
    const bool timeMoved = tick != tick_;
    tick_ = tick;
    pitch_ = pitch;
    if (selectHeld_) stretchSelection(s);
    if (timeMoved) follow(s);
    ensureVisible(s);
    return true;
}

bool NotesRoom::moveTo(Studio& s, int64_t tick, int pitch) {
    syncTrack(s);
    tick = gridFloor(s, clamp<int64_t>(tick, 0, tapeTicks(s) - 1));
    if (g_.kind == Gesture::Drag) {
        // Whole steps of the grid from here to there, so the notes in hand keep their places
        // between the lines.
        const int64_t g = gridTicks(s);
        const int steps = int((tick - tick_) / g);
        return steps != 0 && moveCursor(s, steps, 0);
    }
    if (tick == tick_ && pitch == pitch_) return false;
    walkedOff_ = false;
    tick_ = tick;
    pitch_ = pitch;
    follow(s);
    ensureVisible(s);
    return true;
}

// Step entry's move. In a pattern it goes round the loop, as a step sequencer does; elsewhere
// it is a step of the cursor.
void NotesRoom::stepOn(Studio& s, int dir) {
    const ClipHit p = pattern(s);
    if (!p) {
        const Arrangement& a = s.arr();
        const bool inside = a.loop && tick_ >= a.loopIn && tick_ < a.loopOut;
        const bool off = walkedOff_ || (inside && dir > 0 && stepped(s, tick_, dir) >= a.loopOut);
        walkedOff_ = off;
        stepping_ = true;
        moveCursor(s, dir, 0);
        stepping_ = false;
        return;
    }
    const Clip& c = *p.clip;
    tick_ = c.start + floorMod(tick_ - c.start + int64_t(dir) * patternStep(c), c.loopLength);
    follow(s);
    ensureVisible(s);
}

// Everything from where the cursor was when Select went down to where it is now.
void NotesRoom::stretchSelection(Studio& s) {
    const RowMap& map = rowMap(s);
    const int64_t g = gridTicks(s);
    const int64_t t0 = std::min(anchorTick_, tick_), t1 = std::max(anchorTick_, tick_) + g;
    const int lo = std::min(anchorPitch_, pitch_), hi = std::max(anchorPitch_, pitch_);
    selection_.clear();
    const TrackLane& lane = *s.arr().tracks[size_t(s.focus())];
    for (const std::shared_ptr<const Clip>& cp : lane.clips) {
        const Clip& c = *cp;
        if (c.start >= t1) break;
        if (c.start + c.length <= t0) continue;
        for (const Note& n : c.notes) {
            const int64_t at = c.start + n.start;
            if (at >= t1) break;
            if (at < t0 || n.pitch < lo || n.pitch > hi || !map.shows(n.pitch)) continue;
            NoteRef r;
            r.tick = at;
            r.pitch = n.pitch;
            selection_.push_back(r);
        }
    }
    selFrom_ = t0;
    selTo_ = t1;
    selectMoved_ = true;
}

// ---- gestures ----

void NotesRoom::beginGesture(Studio& s, Gesture::Kind kind, const char* label) {
    g_ = Gesture();
    g_.kind = kind;
    g_.label = label;
    g_.base = s.doc.project().arrangement;
    g_.revision = s.doc.arrangementRevision();
    g_.pitch0 = pitch_;
    const ClipHit p = pattern(s);
    g_.pattern = p ? p.clip->id : 0;
}

void NotesRoom::endGesture() { g_ = Gesture(); }

// One more state of the gesture in hand. The first becomes a history step; the rest replace
// what that step did. If something else changed the tape since the gesture's last state (a
// loop pass was merged, undo was pressed), the gesture cannot go on from where it began:
// it ends, and false comes back.
bool NotesRoom::gestureApply(Studio& s, ArrangementPtr next) {
    if (s.refusedWhileLocked()) return false;
    const bool ours = g_.committed ? s.doc.arrangementRevision() == g_.revision
                                   : s.doc.project().arrangement == g_.base;
    if (!ours) {
        endGesture();
        return false;
    }
    bool ok = false;
    if (g_.committed) {
        ok = s.doc.amend(next);
    } else {
        ok = s.doc.commit(g_.label, next);
        g_.committed = ok;
    }
    // amend() drops the step when the gesture is back where it began.
    if (g_.committed && s.doc.project().arrangement == g_.base) g_.committed = false;
    g_.revision = s.doc.arrangementRevision();
    seenRevision_ = g_.revision;
    return ok;
}

// Notes in hand may go anywhere on the tape and the rows, but not into or out of a pattern: a
// drag that began in one stays in its first pass, and one that began outside stays off every
// pattern.
bool NotesRoom::dragFits(const Studio& s, int64_t dTick, int dRows) const {
    const RowMap& map = rowMap(s);
    const int64_t tape = tapeTicks(s);
    for (const Note& n : g_.notes) {
        const int64_t at = int64_t(n.start) + dTick;
        if (at < 0 || at >= tape) return false;
        if (!map.stepFits(n.pitch, dRows)) return false;
        const ClipHit p = patternAt(s, at);
        if (g_.pattern == 0 ? bool(p) : (!p || p.clip->id != g_.pattern || at >= p.clip->start + p.clip->loopLength))
            return false;
    }
    return true;
}

void NotesRoom::applyDrag(Studio& s) {
    const RowMap& map = rowMap(s);
    std::vector<Note> moved = g_.notes;
    for (Note& n : moved) {
        n.start = int32_t(int64_t(n.start) + g_.dTick);
        if (g_.dRows != 0) n.pitch = uint8_t(map.step(n.pitch, g_.dRows));
    }
    const bool hadSelection = !selection_.empty();
    const int64_t shift = g_.dTick;
    if (!gestureApply(s, rewriteNotes(*g_.base, s.focus(), g_.lifted, moved, s.doc)) && g_.kind == Gesture::None) return;
    if (hadSelection) {
        // The selection is the notes in hand: it goes where they went.
        selection_.clear();
        for (const Note& n : moved) selection_.push_back(refOf(n));
        selFrom_ += shift - selShift_;
        selTo_ += shift - selShift_;
        selShift_ = shift;
    }
}

std::vector<Note> NotesRoom::targets(const Studio& s) const {
    std::vector<Note> out;
    if (!selection_.empty()) {
        for (const NoteRef& r : selection_) {
            const NoteHit hit = noteAt(s.arr(), s.focus(), r);
            if (hit) out.push_back(onTape(hit));
        }
        return out;
    }
    const NoteHit hit = under(s);
    if (hit) out.push_back(onTape(hit));
    return out;
}

// White. On notes: their lengths, in whole grid steps from the nearest whole number of steps.
// On empty tape: the length the next note gets. The two are kept apart: shaping a note does
// not change what the next one will be.
bool NotesRoom::turnLength(Studio& s, int steps) {
    syncTrack(s);
    if (steps == 0) return false;
    const int64_t g = gridTicks(s);
    if (g_.kind != Gesture::Length) {
        std::vector<Note> notes = targets(s);
        if (notes.empty()) {
            const int before = defSteps_;
            defSteps_ = clamp(defSteps_ + steps, 1, kMaxLengthSteps);
            return defSteps_ != before;
        }
        if (s.refusedWhileLocked()) return false;
        beginGesture(s, Gesture::Length, drumGrid(s) ? "hit length" : "note length");
        for (const Note& n : notes) g_.lifted.push_back(refOf(n));
        g_.notes.swap(notes);
    }
    // No further than the amount that still changes something: the stick should answer at
    // once when it turns back.
    int64_t shortest = kMaxLengthSteps, longest = 1;
    for (const Note& n : g_.notes) {
        const int64_t whole = std::max<int64_t>(1, (int64_t(n.length) + g / 2) / g);
        shortest = std::min(shortest, whole);
        longest = std::max(longest, whole);
    }
    const int amount = clamp<int>(g_.amount + steps, int(1 - longest), int(kMaxLengthSteps - shortest));
    if (amount == g_.amount) return false;
    g_.amount = amount;
    std::vector<Note> sized = g_.notes;
    for (Note& n : sized) {
        const int64_t whole = std::max<int64_t>(1, (int64_t(n.length) + g / 2) / g);
        n.length = int32_t(clamp<int64_t>(whole + amount, 1, kMaxLengthSteps) * g);
    }
    return gestureApply(s, rewriteNotes(*g_.base, s.focus(), g_.lifted, sized, s.doc));
}

// Orange: the same for velocity.
bool NotesRoom::turnVelocity(Studio& s, int amount) {
    syncTrack(s);
    if (amount == 0) return false;
    if (g_.kind != Gesture::Velocity) {
        std::vector<Note> notes = targets(s);
        if (notes.empty()) {
            const int before = defVelocity_;
            defVelocity_ = clamp(defVelocity_ + amount, 1, 127);
            return defVelocity_ != before;
        }
        if (s.refusedWhileLocked()) return false;
        beginGesture(s, Gesture::Velocity, "velocity");
        for (const Note& n : notes) g_.lifted.push_back(refOf(n));
        g_.notes.swap(notes);
    }
    int softest = 127, loudest = 1;
    for (const Note& n : g_.notes) {
        softest = std::min<int>(softest, n.velocity);
        loudest = std::max<int>(loudest, n.velocity);
    }
    const int total = clamp(g_.amount + amount, 1 - loudest, 127 - softest);
    if (total == g_.amount) return false;
    g_.amount = total;
    std::vector<Note> set = g_.notes;
    for (Note& n : set) n.velocity = uint8_t(clamp(int(n.velocity) + total, 1, 127));
    return gestureApply(s, rewriteNotes(*g_.base, s.focus(), g_.lifted, set, s.doc));
}

// ---- the buttons' edits ----

void NotesRoom::pressA(Studio& s) {
    syncTrack(s);
    if (s.refusedWhileLocked()) return;
    aHeld_ = true;
    const bool drum = drumGrid(s);
    const NoteHit hit = under(s);

    // Notes are selected, and the cursor is on one of them or on empty tape: they are picked
    // up together.
    if (!selection_.empty() && (!hit || selected(hit.ref()))) {
        beginGesture(s, Gesture::Drag, selection_.size() == 1 ? (drum ? "move hit" : "move note") : (drum ? "move hits" : "move notes"));
        for (const NoteRef& r : selection_) {
            const NoteHit h = noteAt(s.arr(), s.focus(), r);
            if (!h) continue;
            g_.lifted.push_back(r);
            g_.notes.push_back(onTape(h));
        }
        selShift_ = 0;
        if (g_.notes.empty()) endGesture();
        return;
    }
    selection_.clear();

    if (hit) {
        // On a note (or a hit): pick it up, and hear it.
        beginGesture(s, Gesture::Drag, drum ? "move hit" : "move note");
        g_.lifted.push_back(hit.ref());
        g_.notes.push_back(onTape(hit));
        audition(s, hit.note().pitch, hit.note().velocity);
        return;
    }

    // Empty tape: a new note, in hand for as long as A is held.
    beginGesture(s, Gesture::Drag, drum ? "add hit" : "add note");
    Note n;
    n.start = int32_t(tick_);
    n.length = int32_t(defSteps_ * gridTicks(s));
    n.pitch = uint8_t(pitch_);
    n.velocity = uint8_t(defVelocity_);
    g_.notes.push_back(n);
    applyDrag(s);
    audition(s, pitch_, defVelocity_);
}

void NotesRoom::pressB(Studio& s) {
    syncTrack(s);
    endGesture();
    if (s.refusedWhileLocked()) return;
    const bool drum = drumGrid(s);
    if (!selection_.empty()) {
        const size_t n = selection_.size();
        const char* one = drum ? "hit" : "note";
        const char* many = drum ? "hits" : "notes";
        if (s.commit(n == 1 ? (drum ? "delete hit" : "delete note") : (drum ? "delete hits" : "delete notes"),
                     rewriteNotes(s.arr(), s.focus(), selection_, {}, s.doc))) {
            char buf[40];
            std::snprintf(buf, sizeof buf, "delete %d %s", int(n), n == 1 ? one : many);
            s.say(buf);
        }
        selection_.clear();
        return;
    }
    const NoteHit hit = under(s);
    if (!hit) {
        s.say(drum ? "no hit here" : "no note here");
        return;
    }
    const char* label = drum ? "delete hit" : "delete note";
    if (s.commit(label, rewriteNotes(s.arr(), s.focus(), {hit.ref()}, {}, s.doc))) s.say(label);
}

// X: the selected notes, or every note of the clip under the cursor, pulled to the room's
// grid with the swing and strength the player has set for recording.
void NotesRoom::quantize(Studio& s) {
    syncTrack(s);
    endGesture();
    if (s.refusedWhileLocked()) return;
    const Arrangement& a = s.arr();
    const int track = s.focus();
    const bool whole = selection_.empty();
    std::vector<Note> notes;
    if (whole) {
        const ClipHit clip = clipAt(a, track, tick_);
        if (!clip) {
            s.say("no clip here");
            return;
        }
        for (const Note& n : clip.clip->notes) {
            Note m = n;
            m.start = int32_t(clip.clip->start + n.start);
            notes.push_back(m);
        }
    } else {
        notes = targets(s);
    }
    QuantizeSpec q;
    q.grid = gridTicks(s);
    q.swing = s.prefs.recordSwing;
    q.strength = s.prefs.recordStrength;
    if (!(q.strength > 0.f)) {
        s.say("quantize strength is 0 %");
        return;
    }
    std::vector<NoteRef> lifted, after;
    std::vector<Note> moved;
    for (const Note& n : notes) {
        int64_t to = quantizedTick(n.start, q, bar(s));
        // A note stays in its clip: one that would land on the clip's end takes the last line
        // inside it instead.
        const ClipHit clip = clipAt(a, track, n.start);
        if (clip) {
            const int64_t end = clip.clip->start + clip.clip->length;
            if (to >= end) to = std::max(clip.clip->start, gridFloor(s, end - 1));
            if (to < clip.clip->start) to = clip.clip->start;
        }
        NoteRef r;
        r.tick = to;
        r.pitch = n.pitch;
        after.push_back(r);
        if (to == int64_t(n.start)) continue;
        lifted.push_back(refOf(n));
        Note m = n;
        m.start = int32_t(to);
        m.micro = int16_t(std::lround(double(n.micro) * (1.0 - double(std::min(q.strength, 1.f)))));
        moved.push_back(m);
    }
    if (moved.empty()) {
        s.say(notes.empty() ? "no notes to quantize" : "already on the grid");
        return;
    }
    if (!s.commit("quantize", rewriteNotes(a, track, lifted, moved, s.doc))) return;
    if (!whole) {
        selection_.swap(after);
        validateSelection(s);
    }
    s.say(std::string("quantize to ") + gridName(q.grid));
}

void NotesRoom::copy(Studio& s) {
    syncTrack(s);
    if (pattern(s)) {
        copySteps(s);   // in a pattern a copy is of whole steps (notes_pattern.cpp)
        return;
    }
    std::vector<Note> notes = targets(s);
    if (selection_.empty() || notes.empty()) {
        s.say("select notes first: hold select and move");
        return;
    }
    // Starts are kept from the start of the stretch the selection was made over, so a paste
    // lays the notes down where they sat in it, and pastes one after another keep time.
    int64_t first = notes[0].start, end = 0;
    for (const Note& n : notes) {
        first = std::min<int64_t>(first, n.start);
        end = std::max<int64_t>(end, int64_t(n.start) + n.length);
    }
    const int64_t from = std::min(selFrom_, gridFloor(s, first));
    const int64_t g = gridTicks(s);
    int64_t span = std::max(selTo_, from + g) - from;
    if (from + span < end) span = ((end - from + g - 1) / g) * g;
    for (Note& n : notes) n.start = int32_t(n.start - from);
    clipboard_.swap(notes);
    clipSpan_ = span;
    clipSteps_ = false;
    char buf[40];
    std::snprintf(buf, sizeof buf, "copy %d %s", int(clipboard_.size()), clipboard_.size() == 1 ? "note" : "notes");
    s.say(buf);
}

void NotesRoom::paste(Studio& s) {
    syncTrack(s);
    endGesture();
    if (clipSteps_) {
        pasteSteps(s);   // steps copied from a pattern (notes_pattern.cpp)
        return;
    }
    if (clipboard_.empty()) {
        s.say("nothing copied yet");
        return;
    }
    if (s.refusedWhileLocked()) return;
    const int64_t tape = tapeTicks(s);
    // Into a pattern the notes fold onto its steps, as rewriteNotes would put them: named where
    // they land, so they can be selected there.
    const ClipHit pat = pattern(s);
    std::vector<Note> notes;
    for (const Note& n : clipboard_) {
        Note m = n;
        int64_t at = tick_ + n.start;
        if (at >= tape) continue;
        if (pat && at < pat.clip->start + pat.clip->length) at = patternPlace(*pat.clip, at);
        m.start = int32_t(at);
        notes.push_back(m);
    }
    if (!s.commit("paste", rewriteNotes(s.arr(), s.focus(), {}, notes, s.doc))) return;
    // What was pasted is selected, ready to be moved, and the cursor stands after it, ready
    // for the next paste.
    selection_.clear();
    for (const Note& n : notes) selection_.push_back(refOf(n));
    validateSelection(s);
    selFrom_ = tick_;
    selTo_ = tick_ + clipSpan_;
    seenRevision_ = s.doc.arrangementRevision();
    char buf[40];
    std::snprintf(buf, sizeof buf, "paste %d %s", int(notes.size()), notes.size() == 1 ? "note" : "notes");
    s.say(buf);
    tick_ = gridFloor(s, std::min(tick_ + clipSpan_, tape - 1));
    follow(s);
    ensureVisible(s);
}

void NotesRoom::selectClip(Studio& s) {
    syncTrack(s);
    endGesture();
    const ClipHit clip = clipAt(s.arr(), s.focus(), tick_);
    if (!clip) {
        s.say("no clip here");
        return;
    }
    selection_.clear();
    for (const Note& n : clip.clip->notes) {
        NoteRef r;
        r.tick = clip.clip->start + n.start;
        r.pitch = n.pitch;
        selection_.push_back(r);
    }
    selFrom_ = clip.clip->start;
    selTo_ = clip.clip->start + (isPattern(*clip.clip) ? clip.clip->loopLength : clip.clip->length);
    char buf[40];
    std::snprintf(buf, sizeof buf, "select %d %s", int(selection_.size()), selection_.size() == 1 ? "note" : "notes");
    s.say(buf);
}

void NotesRoom::deleteClip(Studio& s) {
    syncTrack(s);
    endGesture();
    if (s.refusedWhileLocked()) return;
    const ClipHit clip = clipAt(s.arr(), s.focus(), tick_);
    if (!clip) {
        s.say("no clip here");
        return;
    }
    const char* label = isPattern(*clip.clip) ? "delete pattern" : (isToy(*clip.clip) ? "delete toy" : "delete clip");
    if (s.commit(label, removeClip(s.arr(), clip.clip->id))) s.say(label);
    selection_.clear();
}

void NotesRoom::jumpClip(Studio& s, int dir) {
    syncTrack(s);
    const TrackLane& lane = *s.arr().tracks[size_t(s.focus())];
    const Clip* to = nullptr;
    for (const std::shared_ptr<const Clip>& c : lane.clips) {
        if (dir > 0 && c->start > tick_) {
            to = c.get();
            break;
        }
        if (dir < 0 && c->start < tick_) to = c.get();
    }
    if (!to) {
        s.say(dir > 0 ? "no clip after this" : "no clip before this");
        return;
    }
    const bool held = selectHeld_;
    selectHeld_ = false;   // a jump is not a stretch of the selection
    moveTo(s, to->start, pitch_);
    selectHeld_ = held;
    adoptPitch(s, false);
    ensureVisible(s);
}

// ---- buttons, EDIT ----

bool NotesRoom::button(Studio& s, const BtnEvent& e) {
    const Btn b = e.button;
    if (toyShelf_ >= 0) return shelfButton(s, e);
    // With Select held the face buttons and shoulders have their second meanings, and using
    // one means the Select press was not a tap.
    const bool select = s.isHeld(Btn::Select) && b != Btn::Select;
    const bool dpad = b == Btn::Up || b == Btn::Down || b == Btn::Left || b == Btn::Right;
    if (select && e.down && !dpad) selectUsed_ = true;
    // One thing at a time: another button lets go of a hold in progress.
    if (e.down && hold_.down() != 0) {
        const bool same = (b == Btn::B && (hold_.down() == kHoldDeleteClip || hold_.down() == kHoldClearLocks || hold_.down() == kHoldClearCurve)) ||
                          (b == Btn::A && hold_.down() == kHoldPattern);
        if (!same) hold_.cancel();
    }
    if (b == Btn::L3 || b == Btn::R3) {
        // As in SOUND, each click has a mode of its own: its tap turns it on and off, and the
        // other's changes over.
        if (e.down && b == Btn::L3) toggleLockMode(s);
        else if (e.down) toggleCurveMode(s);
        return true;
    }
    if (lockMode() && lockButton(s, e)) return true;
    if (curveMode()) return curveButton(s, e);
    if (toyShows(s)) return toyButton(s, e);
    switch (b) {
    case Btn::Select:
        if (e.down) {
            syncTrack(s);
            selectHeld_ = true;
            selectMoved_ = false;
            selectUsed_ = s.isHeld(Btn::R2);   // with R2 it is the clip's settings, not a tap
            selectAt_ = e.time;
            anchorTick_ = tick_;
            anchorPitch_ = pitch_;
        } else {
            // A tap, with nothing done under it, lets the selection go.
            if (selectHeld_ && !selectMoved_ && !selectUsed_ && e.time - selectAt_ < Desk::kTapSeconds) selection_.clear();
            selectHeld_ = false;
        }
        return true;
    case Btn::A:
        if (e.down) {
            if (select) selectA(s, true);
            else pressA(s);
        } else {
            aHeld_ = false;
            if (g_.kind == Gesture::Drag) endGesture();
            if (hold_.down() == kHoldPattern) selectA(s, false);
        }
        return true;
    case Btn::B:
        if (e.down) {
            if (!select) {
                pressB(s);
            } else if (s.refusedWhileLocked()) {
                // The tape is locked: no ring for something that cannot happen.
            } else if (clipAt(s.arr(), s.focus(), tick_)) {
                hold_.begin(kHoldDeleteClip, s.time);   // update() deletes the clip when the ring is full
            } else {
                s.say("no clip here");
            }
        } else if (hold_.down() == kHoldDeleteClip && hold_.release() != 0) {
            s.say("hold to delete the clip");
        }
        return true;
    case Btn::X:
        if (e.down) {
            if (select && !clipAt(s.arr(), s.focus(), tick_)) openToyShelf(s);   // empty tape: the toys
            else if (select) selectClip(s);
            else quantize(s);
        }
        return true;
    case Btn::Y:
        if (e.down) {
            if (select) paste(s);
            else copy(s);
        }
        return true;
    case Btn::Left:
    case Btn::Right:
        if (e.down) moveCursor(s, b == Btn::Left ? -1 : 1, 0);
        return true;
    case Btn::Up:
    case Btn::Down:
        if (e.down) moveCursor(s, 0, b == Btn::Up ? 1 : -1);
        return true;
    case Btn::L1:
    case Btn::R1:
        if (e.down) {
            const int dir = b == Btn::L1 ? -1 : 1;
            if (select) {
                jumpClip(s, dir);
            } else if (const ClipHit p = pattern(s)) {
                // A bar on from a pattern's step would fold back onto the same step: the bar
                // leaves the pattern instead, after its end or a bar before its start.
                const int64_t to = dir > 0 ? p.clip->start + p.clip->length : p.clip->start - bar(s);
                if (to >= 0 && to < tapeTicks(s)) moveTo(s, to, pitch_);
            } else {
                moveTo(s, tick_ + dir * bar(s), pitch_);
            }
        }
        return true;
    default: return false;
    }
}

void NotesRoom::letGo(Studio& s) {
    aHeld_ = selectHeld_ = false;
    toyShelf_ = -1;
    hold_.cancel();
    endGesture();
    stepHeld_ = 0;
    tieHeld_ = false;
    stickLatched_ = false;
    for (int h = 0; h < 4; ++h) {
        acc_[h] = 0.f;
        fresh_[h] = true;
    }
    quiet(s);
}

void NotesRoom::update(Studio& s) {
    const std::string tape = s.host.tapeName();
    if (tape != seenTape_) {
        // Another tape: the cursor starts over at its playhead, and nothing is selected.
        // What was copied is kept: a phrase can be carried from one tape to the next.
        seenTape_ = tape;
        track_ = -1;
        enter(s);
    }
    syncTrack(s);
    // Start, F1, and F2 are the Desk's and never reach button(): one pressed under a held Select
    // (Select + F1, Select + F2) still means the Select was not a tap that lets the selection go.
    if (selectHeld_ && (s.in.pressed & (bit(Btn::Start) | bit(Btn::F1) | bit(Btn::F2)))) selectUsed_ = true;
    switch (hold_.update(s.time)) {
    case kHoldDeleteClip: deleteClip(s); break;
    case kHoldPattern: turnPattern(s); break;
    case kHoldClearLocks: clearStepLocks(s); break;
    case kHoldClearCurve: clearCurve(s); break;
    default: break;
    }
    // A slower tempo makes the tape shorter in ticks: the cursor stays on it.
    const int64_t last = gridFloor(s, tapeTicks(s) - 1);
    if (tick_ > last) tick_ = last;
    // A pattern whose loop got shorter (or one put under the cursor by undo) holds the cursor
    // in its first pass, where its notes are.
    if (const ClipHit p = pattern(s))
        if (g_.kind == Gesture::None && tick_ - p.clip->start >= p.clip->loopLength) tick_ = gridFloor(s, tick_);
    const int g = gridTicks(s);
    if (g != seenGrid_) {
        // A new grid: the cursor goes to the line at or before it.
        seenGrid_ = g;
        endGesture();
        tick_ = gridFloor(s, tick_);
    }
    if (lockMode() && !pattern(s)) page = 0;   // lock mode belongs to patterns
    watchToy(s);
    if (curveMode()) {
        refreshTargets(s);
        if (targets_.empty()) page = 0;
    }
    const int kind = int(rowMap(s).kind());
    if (kind != seenKind_) {
        // The instrument changed between a synth and a drum module, or the rows changed.
        const bool pads = kind == RowMap::Pads || seenKind_ == RowMap::Pads;
        seenKind_ = kind;
        endGesture();
        if (pads) selection_.clear();
        adoptPitch(s, pads && kind != RowMap::Pads);
    }
    if (s.doc.arrangementRevision() != seenRevision_) {
        seenRevision_ = s.doc.arrangementRevision();
        validateSelection(s);
        if (curveMode() && g_.kind == Gesture::None) rideCurve(s);
    }
    // R2 + blue pulls the tape, and the cursor comes along, until the tape has coasted to rest.
    if (s.scrubbing || s.live.scrubbing) {
        tick_ = gridFloor(s, std::min(s.playheadTick(), tapeTicks(s) - 1));
        if (curveMode()) rideCurve(s);
    }
    ensureVisible(s);

    for (int i = 0; i < soundingCount_;) {
        if (s.time < sounding_[i].until) {
            ++i;
            continue;
        }
        s.engine.noteOff(sounding_[i].track, sounding_[i].pitch);
        sounding_[i] = sounding_[--soundingCount_];
    }
    if (lentCount_ > 0 && s.time >= lentUntil_) restoreLocks(s);
}

// ---- sound ----

// A note placed or moved is heard for a moment, with its step's locks when it is in a pattern.
// Not while recording: the recorder would take it down as something played.
void NotesRoom::audition(Studio& s, int pitch, int velocity) {
    if (s.rec.on || pitch < 0 || pitch > 127) return;
    pitch = soundingPitch(s, pitch);
    const int track = s.focus();
    for (int i = 0; i < soundingCount_; ++i) {
        if (sounding_[i].track != track || sounding_[i].pitch != pitch) continue;
        s.engine.noteOff(track, pitch);
        sounding_[i] = sounding_[--soundingCount_];
        break;
    }
    if (soundingCount_ == 8) {
        s.engine.noteOff(sounding_[0].track, sounding_[0].pitch);
        sounding_[0] = sounding_[--soundingCount_];
    }
    if (stopped(s)) lendLocks(s);   // so it sounds as it will there
    s.engine.noteOn(track, pitch, float(clamp(velocity, 1, 127)) / 127.f);
    sounding_[soundingCount_].track = track;
    sounding_[soundingCount_].pitch = pitch;
    sounding_[soundingCount_].until = s.time + kAuditionSeconds;
    ++soundingCount_;
}

void NotesRoom::quiet(Studio& s) {
    for (int i = 0; i < soundingCount_; ++i) s.engine.noteOff(sounding_[i].track, sounding_[i].pitch);
    soundingCount_ = 0;
    restoreLocks(s);
}

int NotesRoom::soundingPitch(const Studio& s, int pitch) const {
    if (drumGrid(s)) return pitch;
    const ClipHit clip = clipAt(s.arr(), s.focus(), tick_);
    if (!clip || clip.clip->follow == FollowMode::Off) return pitch;
    const NoteHit hit = noteUnder(s.arr(), s.focus(), tick_, tick_ + gridTicks(s), pitch);
    if (hit && hit.note().fixed) return pitch;
    return ClipFollower(s.arr(), *clip.clip).pitch(pitch, hit ? hit.tick() : tick_);
}

std::vector<uint32_t> NotesRoom::clipMeant(const Studio& s) const {
    std::vector<uint32_t> out;
    const ClipHit clip = clipAt(s.arr(), s.focus(), tick_);
    if (clip && !clip.clip->drum && !drumGrid(s)) out.push_back(clip.clip->id);
    return out;
}

// ---- PLAY ----

bool NotesRoom::playButton(Studio& s, const BtnEvent& e) {
    const Btn b = e.button;
    // Step entry: L2 ties instead of sustaining.
    if (b == Btn::L2 && s.in.play) {
        if (e.down && stepEntry(s)) {
            tieHeld_ = true;
            tie(s);
            return true;
        }
        if (!e.down && tieHeld_) {
            tieHeld_ = false;
            return true;
        }
    }
    return false;
}

// Step entry: a key (or pad) the play surface has just sounded is written at the cursor. Keys
// held together share the step and are one undo step; the cursor moves on when the last is let
// go.
void NotesRoom::played(Studio& s, int key, int note, bool down) {
    if (!stepEntry(s)) {
        stepHeld_ = 0;
        return;
    }
    syncTrack(s);
    if (down) {
        if (stepHeld_ == 0 || g_.kind != Gesture::Step) {
            if (s.refusedWhileLocked()) return;
            beginGesture(s, Gesture::Step, "step entry");
            lastStep_.clear();
            stepHeld_ = 0;
        }
        ++stepHeld_;
        Note n;
        n.start = int32_t(tick_);
        n.length = int32_t(defSteps_ * gridTicks(s));
        n.pitch = uint8_t(clamp(note, 0, 127));
        n.velocity = uint8_t(defVelocity_);
        if (!drumGrid(s)) {
            // In a clip that follows the chords, the note that will play what the key just did.
            const ClipHit into = clipAt(*g_.base, s.focus(), tick_);
            if (into) writeHeard(*g_.base, *into.clip, tick_, n);
            for (const Note& had : g_.notes) {
                if (had.pitch != n.pitch) continue;
                n.pitch = uint8_t(clamp(note, 0, 127));   // two keys that would be one written note
                n.fixed = true;
                break;
            }
        }
        g_.notes.push_back(n);
        const std::vector<Note> notes = g_.notes;
        gestureApply(s, rewriteNotes(*g_.base, s.focus(), {}, notes, s.doc));
        lastStep_.push_back(refOf(n));
        if (rowMap(s).shows(n.pitch)) pitch_ = n.pitch;
        ensureVisible(s);
    } else if (stepHeld_ > 0 && --stepHeld_ == 0) {
        endGesture();
        stepOn(s, 1);
    }
}

// L2 in step entry: the notes of the last step are held through the cursor's step, and the
// cursor moves on.
void NotesRoom::tie(Studio& s) {
    syncTrack(s);
    endGesture();
    if (lastStep_.empty()) {
        s.say("nothing to tie yet");
        return;
    }
    if (s.refusedWhileLocked()) return;
    const int64_t end = tick_ + gridTicks(s);
    std::vector<NoteRef> lifted;
    std::vector<Note> longer;
    for (const NoteRef& r : lastStep_) {
        const NoteHit hit = noteAt(s.arr(), s.focus(), r);
        if (!hit || r.tick + hit.note().length >= end) continue;
        Note n = onTape(hit);
        n.length = int32_t(end - r.tick);
        lifted.push_back(r);
        longer.push_back(n);
    }
    if (!longer.empty()) s.commit("tie", rewriteNotes(s.arr(), s.focus(), lifted, longer, s.doc));
    s.say("tie");
    stepOn(s, 1);
}

bool NotesRoom::playSticks(Studio& s, const float axes[4]) {
    if (!stepEntry(s)) {
        stickLatched_ = false;
        return false;
    }
    // Step entry: right is a rest, left a step back.
    const float v = axes[0];
    const float mag = std::fabs(v);
    if (mag >= kStickStep) {
        bool fire = false;
        if (!stickLatched_) {
            stickLatched_ = true;
            stickRepeatAt_ = s.time + kStickRepeat;
            fire = true;
        } else if (s.time >= stickRepeatAt_ - 1e-9) {
            stickRepeatAt_ += kStickRepeat;
            fire = true;
        }
        if (fire) stepOn(s, v > 0.f ? 1 : -1);
    } else if (mag < kStickStep - 0.1f) {
        stickLatched_ = false;
    }
    return true;
}

// ---- the parameter band ----

int NotesRoom::Pages::pageCount(const Studio& s) const {
    if (room_.curveMode()) return kCurvePage + 1;
    if (room_.toyMode()) return kToyPage + room_.toyPageCount(s);
    return room_.pattern(s) ? 1 + room_.lockPageCount(s) : 1;
}

CellInfo NotesRoom::Pages::cell(const Studio& s, int page, int row, int hue) const {
    CellInfo c;
    if (page >= kToyPage && page < kCurvePage) return room_.toyCell(s, page - kToyPage, row, hue);
    if (page == kCurvePage) {
        if (row == 0) return room_.curveCell(s, hue);
        page = 0;   // R2 shows the view, or the pattern's shape, here too
    }
    if (row == 1 && room_.clipRowShows(s)) return room_.clipRow_.cell(s, room_.clipMeant(s), hue);
    if (page == 1) {
        // The step page: blue the step's chance, green its ratchet. Grey on a step with no notes.
        if (row != 0 || hue > 1) return c;
        c.name = hue == 0 ? "chance" : "ratchet";
        if (hue == 1) c.steps = kMaxStepRatchet;
        c.inactive = room_.cursorPlay(s).notes == 0;
        return c;
    }
    if (page > 0) {
        int slot = 0, index = 0;
        const ParamInfo* p = room_.lockParam(s, page - 1, row, hue, &slot, &index);
        if (!p) return c;
        c.name = p->name;
        if (p->curve == ParamCurve::Stepped) c.steps = p->steps;
        c.bipolar = p->bipolar;
        return c;
    }
    const bool drum = room_.drumGrid(s);
    if (row == 0) {
        static const char* const kRoll[4] = {"time", "pitch", "length", "velocity"};
        static const char* const kGrid[4] = {"time", "pad", "length", "velocity"};
        c.name = drum ? kGrid[hue & 3] : kRoll[hue & 3];
        return c;
    }
    const bool pat = bool(room_.pattern(s));
    static const char* const kView[4] = {"position", "rows", "grid", "bars"};
    static const char* const kShape[4] = {"step", "rows", "steps", "repeats"};
    c.name = pat ? kShape[hue & 3] : kView[hue & 3];
    if (hue == 0) {
        if (pat) c.steps = kPatternSizeChoices;   // in a pattern: its step's length
    } else if (hue == 1) {
        if (drum) c.name = nullptr;   // the pads are the rows
        else c.steps = 2;
    } else if (hue == 2) {
        if (!pat) c.steps = kGridChoices;         // in a pattern the count turns at a rate: 1 to 64
    } else if (hue == 3) {
        c.steps = pat ? kRepeatPositions : kRollBarChoices;
    }
    return c;
}

float NotesRoom::Pages::norm(const Studio& s, int page, int row, int hue) const {
    const NotesRoom& r = room_;
    if (page >= kToyPage && page < kCurvePage) return r.toyNorm(s, page - kToyPage, row, hue);
    if (page == kCurvePage) {
        if (row == 0 && hue > 0) return r.curveNorm(s, hue);
        page = 0;
    }
    if (row == 1 && r.clipRowShows(s)) return r.clipRow_.norm(s, r.clipMeant(s), hue);
    if (page == 1) {
        const StepPlay play = r.cursorPlay(s);
        if (hue == 0) return float(play.chance) / 100.f;
        return float(clamp(play.ratchet, 1, kMaxStepRatchet) - 1) / float(kMaxStepRatchet - 1);
    }
    if (page > 0) {
        int slot = 0, index = 0;
        if (!r.lockParam(s, page - 1, row, hue, &slot, &index)) return 0.f;
        const float lock = r.lockedValue(s, slot, index);
        return lock >= 0.f ? lock : r.soundValue(s, slot, index);
    }
    if (row == 1) {
        const ClipHit p = r.pattern(s);
        switch (hue) {
        case 0:
            if (p) {
                const int32_t step = patternStep(*p.clip);
                for (int i = 0; i < kPatternSizeChoices; ++i)
                    if (kPatternSizes[i] == step) return float(i) / float(kPatternSizeChoices - 1);
                return 0.f;
            }
            return float(s.tapePos() / double(kTapeFrames));
        case 1: return s.prefs.rollAllTwelve ? 1.f : 0.f;
        case 2:
            if (p) return float(int(p.clip->steps) - kMinPatternSteps) / float(kMaxPatternSteps - kMinPatternSteps);
            return float(gridChoice(r.gridTicks(s))) / float(kGridChoices - 1);
        default:
            if (p) {
                const double passes = double(p.clip->length) / double(std::max<int32_t>(1, p.clip->loopLength));
                return float((clamp(passes, 1.0, double(kRepeatPositions)) - 1.0) / double(kRepeatPositions - 1));
            }
            for (int i = 0; i < kRollBarChoices; ++i)
                if (kRollBars[i] == s.prefs.rollBars) return float(i) / float(kRollBarChoices - 1);
            return 0.f;
        }
    }
    const NoteHit hit = r.under(s);
    switch (hue) {
    case 0: {
        int64_t v0 = 0, v1 = 1;
        r.viewSpan(s, &v0, &v1);
        return float(double(r.tick_ - v0) / double(v1 - v0));
    }
    case 1: {
        const RowMap& map = r.rowMap(s);
        const int h = map.shows(r.pitch_) ? map.half(r.pitch_) : 0;
        return map.rows() > 1 ? float(h > 0 ? h : 0) / float(2 * (map.rows() - 1)) : 0.f;
    }
    case 2: {
        const int len = hit ? hit.note().length : r.pendingLength(s);
        return float(len) / float(16 * r.gridTicks(s));
    }
    default: return float(hit ? hit.note().velocity : r.defVelocity_) / 127.f;
    }
}

std::string NotesRoom::Pages::text(const Studio& s, int page, int row, int hue) const {
    const NotesRoom& r = room_;
    const Arrangement& a = s.arr();
    char buf[48];
    if (page >= kToyPage && page < kCurvePage) return r.toyText(s, page - kToyPage, row, hue);
    if (page == kCurvePage) {
        if (row == 0 && hue > 0) return r.curveText(s, hue);
        page = 0;
    }
    if (row == 1 && r.clipRowShows(s)) return r.clipRow_.text(s, r.clipMeant(s), hue);
    if (page == 1) {
        const StepPlay play = r.cursorPlay(s);
        if (hue == 0) std::snprintf(buf, sizeof buf, "%d %%", play.chance);
        else if (play.ratchet <= 1) std::snprintf(buf, sizeof buf, "off");
        else std::snprintf(buf, sizeof buf, "%d x", play.ratchet);
        return buf;
    }
    if (page > 0) {
        int slot = 0, index = 0;
        const ParamInfo* p = r.lockParam(s, page - 1, row, hue, &slot, &index);
        if (!p) return "";
        const float lock = r.lockedValue(s, slot, index);
        formatParam(*p, lock >= 0.f ? lock : r.soundValue(s, slot, index), buf, sizeof buf);
        return buf;
    }
    if (row == 1) {
        const ClipHit p = r.pattern(s);
        switch (hue) {
        case 0: return p ? gridName(patternStep(*p.clip)) : playheadText(s);
        case 1: return s.prefs.rollAllTwelve ? "12 notes" : "scale";
        case 2:
            if (p) {
                std::snprintf(buf, sizeof buf, "%d steps", int(p.clip->steps));
                return buf;
            }
            return gridName(r.gridTicks(s));
        default:
            if (p) {
                // Whole passes, or whole bars for a length between passes.
                const Clip& c = *p.clip;
                const int64_t loop = std::max<int32_t>(1, c.loopLength), b = r.bar(s);
                if (c.length % loop == 0) {
                    const int n = int(c.length / loop);
                    std::snprintf(buf, sizeof buf, "%d %s", n, n == 1 ? "time" : "times");
                } else if (b > 0 && c.length % b == 0) {
                    const int n = int(c.length / b);
                    std::snprintf(buf, sizeof buf, "%d %s", n, n == 1 ? "bar" : "bars");
                } else {
                    std::snprintf(buf, sizeof buf, "%.1f times", double(c.length) / double(loop));
                }
                return buf;
            }
            std::snprintf(buf, sizeof buf, "%d %s", s.prefs.rollBars, s.prefs.rollBars == 1 ? "bar" : "bars");
            return buf;
        }
    }
    const NoteHit hit = r.under(s);
    switch (hue) {
    case 0: {
        if (r.pattern(s)) {
            std::snprintf(buf, sizeof buf, "step %d", r.cursorStep(s) + 1);
            return buf;
        }
        // Bar, beat, and the grid step within the beat, each from 1.
        const int64_t b = r.bar(s), g = r.gridTicks(s);
        const int64_t beat = int64_t(kPPQ) * 4 / (a.sigDen > 0 ? a.sigDen : 4);
        const int64_t in = r.tick_ % b;
        const int barNo = int(r.tick_ / b) + 1, beatNo = int(in / beat) + 1;
        if (g < beat) std::snprintf(buf, sizeof buf, "%d.%d.%d", barNo, beatNo, int((in % beat) / g) + 1);
        else std::snprintf(buf, sizeof buf, "%d.%d", barNo, beatNo);
        return buf;
    }
    case 1: return r.rowName(s, r.pitch_);
    case 2: {
        const int len = hit ? hit.note().length : r.pendingLength(s);
        const int g = r.gridTicks(s);
        if (len % g == 0) std::snprintf(buf, sizeof buf, "%d %s", len / g, len == g ? "step" : "steps");
        else std::snprintf(buf, sizeof buf, "%.1f steps", double(len) / double(g));
        return buf;
    }
    default:
        std::snprintf(buf, sizeof buf, "%d", hit ? int(hit.note().velocity) : r.defVelocity_);
        return buf;
    }
}

bool NotesRoom::Pages::nudge(Studio& s, int page, int row, int hue, float delta) {
    NotesRoom& r = room_;
    if (delta == 0.f || !(s.dt > 0.f)) return false;
    if (page >= kToyPage && page < kCurvePage)
        return r.nudgeToy(s, page - kToyPage, row, hue, delta * ParamController::kCrossSeconds / s.dt);
    if (row == 1 && r.clipRowShows(s)) return false;
    const bool curves = page == kCurvePage;
    if (curves) {
        if (row == 0 && hue == 1) return r.moveHeight(s, r.height_ + delta);
        if (row == 0 && hue == 3) return r.turnCurve(s, delta, 0);
        page = 0;
    }
    if (page == 1) return hue == 0 && r.turnChance(s, delta);   // the step page: chance
    if (page > 0) {
        // Lock mode: the stick moves the parameter from where it stands on this step.
        int slot = 0, index = 0;
        if (!r.lockParam(s, page - 1, row, hue, &slot, &index)) return false;
        const float lock = r.lockedValue(s, slot, index);
        return r.setLock(s, slot, index, (lock >= 0.f ? lock : r.soundValue(s, slot, index)) + delta);
    }
    // Back from the per-frame share of the range to the stick's speed: -1..1, the square of
    // its deflection.
    const float speed = delta * ParamController::kCrossSeconds / s.dt;
    if (row == 1) {
        if (hue == 2 && r.pattern(s)) {
            // A pattern's count: whole steps at a rate, the first at once.
            if (r.countFresh_) {
                r.countAcc_ = speed > 0.f ? 0.5f : -0.5f;
                r.countFresh_ = false;
            }
            r.countAcc_ += speed * kCountRate * s.dt;
            const int whole = int(r.countAcc_);
            if (whole == 0) return false;
            r.countAcc_ -= float(whole);
            return r.turnSteps(s, whole);
        }
        if (hue != 0 || r.pattern(s)) return false;
        s.scrub(speed, s.prefs.rollBars);   // heard as it is pulled, at the room's own zoom
        return true;
    }
    float& acc = r.acc_[hue & 3];
    if (r.fresh_[hue & 3]) {
        // Half a step in hand, so the first step comes at once at any push.
        acc = speed > 0.f ? 0.5f : -0.5f;
        r.fresh_[hue & 3] = false;
    }
    acc += speed * kRates[hue & 3] * s.dt;
    const int whole = int(acc);
    if (whole == 0) return false;
    acc -= float(whole);
    switch (hue & 3) {
    case 0: return curves ? r.moveCurveCursor(s, whole) : r.moveCursor(s, whole, 0);
    case 1: return r.moveCursor(s, 0, whole);
    case 2: return r.turnLength(s, whole);
    default: return r.turnVelocity(s, whole);
    }
}

bool NotesRoom::Pages::step(Studio& s, int page, int row, int hue, int steps) {
    NotesRoom& r = room_;
    if (steps == 0) return false;
    if (page >= kToyPage && page < kCurvePage) return r.moveToyCell(s, page - kToyPage, row, hue, steps, false);
    if (row == 1 && r.clipRowShows(s)) return r.clipRow_.step(s, r.clipMeant(s), hue, steps);
    if (page == kCurvePage) {
        if (row == 0) {
            const MoveTarget* t = r.curveTarget();
            if (hue == 2) {
                const int was = r.curveAt_;
                r.pickTarget(s, was + steps);
                return r.curveAt_ != was;
            }
            if (hue == 1 && t && t->param->steps > 1) return r.moveHeight(s, r.height_ + float(steps) / float(t->param->steps - 1));
            return hue == 3 && r.turnCurve(s, 0.f, steps);
        }
        page = 0;
    }
    if (page == 1) {
        if (hue == 1) return r.stepRatchet(s, steps);
        if (hue == 0) return r.turnChance(s, 0.01f * float(steps));
        return false;
    }
    if (page > 0) {
        int slot = 0, index = 0;
        const ParamInfo* p = r.lockParam(s, page - 1, row, hue, &slot, &index);
        if (!p) return false;
        const float lock = r.lockedValue(s, slot, index);
        const float v = lock >= 0.f ? lock : r.soundValue(s, slot, index);
        if (p->curve != ParamCurve::Stepped) return r.setLock(s, slot, index, v + 0.005f * float(steps));
        const int n = p->steps;
        int pos = stepOf(v, n) + steps;
        pos = p->wrap ? ((pos % n) + n) % n : clamp(pos, 0, n - 1);
        return r.setLock(s, slot, index, n > 1 ? float(pos) / float(n - 1) : 0.f);
    }
    if (row != 1) return false;
    if (r.pattern(s) && (hue == 0 || hue == 2 || hue == 3)) return r.setPatternShape(s, hue, steps);
    Prefs& p = s.prefs;
    switch (hue) {
    case 1: {
        const bool all = steps > 0;
        if (r.drumGrid(s) || p.rollAllTwelve == all) return false;
        p.rollAllTwelve = all;
        break;
    }
    case 2: {
        const int at = gridChoice(r.tapeGrid(s));
        const int to = clamp(at + steps, 0, kGridChoices - 1);
        if (to == at) return false;
        p.rollGrid = kGrids[to].ticks;
        break;
    }
    case 3: {
        int at = 1;
        for (int i = 0; i < kRollBarChoices; ++i)
            if (kRollBars[i] == p.rollBars) at = i;
        const int to = clamp(at + steps, 0, kRollBarChoices - 1);
        if (kRollBars[to] == p.rollBars) return false;
        p.rollBars = kRollBars[to];
        break;
    }
    default: return false;
    }
    s.host.prefsChanged();   // the view is the player's: kept for the next session, never an undo step
    return true;
}

void NotesRoom::Pages::released(Studio& s, int page, int row, int hue) {
    NotesRoom& r = room_;
    if (page >= kToyPage && page < kCurvePage) {
        r.releasedToy(hue);
        return;
    }
    r.clipRow_.released();
    if (page == kCurvePage) {
        if (row == 0 && hue == 3) {
            r.curveTook_ = false;
            if (r.g_.kind == Gesture::CurveTurn) r.endGesture();
        }
        page = 0;
    }
    if (page > 0) {
        // A lock or a chance turned by the stick is one undo step, closed when it is let go.
        if (r.g_.kind == Gesture::Lock || r.g_.kind == Gesture::Chance) r.endGesture();
        return;
    }
    if (row == 1) {
        if (hue == 0) endScrub(s);
        if (hue == 2) {
            // The count turned by the stick is one undo step too.
            r.countAcc_ = 0.f;
            r.countFresh_ = true;
            if (r.g_.kind == Gesture::Shape) r.endGesture();
        }
        return;
    }
    r.acc_[hue & 3] = 0.f;
    r.fresh_[hue & 3] = true;
    // A length or a velocity turned by the stick is one undo step, closed when it is let go.
    if (hue == 2 && r.g_.kind == Gesture::Length) r.endGesture();
    if (hue == 3 && r.g_.kind == Gesture::Velocity) r.endGesture();
}

// The outline marks the cells that belong to notes right now: length and velocity when the
// cursor is on a note or notes are selected, and time and pitch too while notes are in hand. In
// lock mode it marks the parameters locked on the cursor's step.
void NotesRoom::dressCells(const Studio& s, int row, kit::CellView cells[4]) const {
    if (toyMode()) return;   // the Desk outlines the one the D-pad steps
    if (stepPage()) {
        // A chance below 100 % and a ratchet are what the step page sets: those cells are marked.
        const StepPlay play = cursorPlay(s);
        if (cells[0].used) cells[0].marked = play.notes > 0 && play.chance < 100;
        if (cells[1].used) cells[1].marked = play.notes > 0 && play.ratchet > 1;
        return;
    }
    if (lockMode()) {
        for (int h = 0; h < 4; ++h) {
            int slot = 0, index = 0;
            if (cells[h].used && lockParam(s, page - 1, row, h, &slot, &index))
                cells[h].marked = lockedValue(s, slot, index) >= 0.f;
        }
        return;
    }
    if (curveMode()) {
        if (row != 0) return;
        const MoveTarget* t = curveTarget();
        float held = 0.f;
        const bool recording = t && s.moves && s.rec.on && s.moves->heldValue(s.focus(), t->slot, t->index, &held);
        cells[3].recording = recording;
        cells[3].marked = cells[3].used && !s.play && (recording || curveSel_ || cursorPoint(s) >= 0);
        const bool inHand = g_.kind == Gesture::CurveDrag || g_.kind == Gesture::CurveDraw;
        cells[0].marked = cells[1].marked = cells[1].used && inHand;
        return;
    }
    if (row != 0 || s.play) return;
    const bool onNotes = !selection_.empty() || bool(under(s));
    if (onNotes) {
        cells[2].marked = cells[2].used;
        cells[3].marked = cells[3].used;
    }
    if (g_.kind == Gesture::Drag) {
        cells[0].marked = cells[0].used;
        cells[1].marked = cells[1].used;
    }
}

std::unique_ptr<Room> makeNotesRoom() { return std::unique_ptr<Room>(new NotesRoom()); }

}  // namespace nr
