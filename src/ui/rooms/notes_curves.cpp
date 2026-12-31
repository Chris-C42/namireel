// SPDX-License-Identifier: GPL-3.0-or-later
// The NOTES room's move editor (model/automation.h, wave 11): one parameter's curve in the clip under
// the cursor, in a strip below the notes.
//
// It is a page of the room of its own (kCurvePage), turned on and off by a tap of R3, as L3 turns
// lock mode on in a pattern. The four colours are the cursor's time, its height, the parameter the
// strip shows, and the value of the point under the cursor. The cursor rides along the curve as
// it moves in time; green takes it off the curve, to where A puts a point. A picks a point up and
// drags it, X held draws, B deletes, and Select stretches a selection of the curve, which A drags,
// orange raises and lowers, Y copies, and B deletes.
//
// Everything is worked on in the ticks the clip repeats (clipLocal): in a clip that loops, and in a
// pattern, a point put anywhere is a point of the loop. Each gesture is one undo step, worked from
// the curve as it was when it began (NotesRoom::Gesture).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/slots.h"
#include "model/pattern.h"
#include "ui/kit/draw.h"
#include "ui/rooms/desk.h"
#include "ui/rooms/notes_room.h"

namespace nr {

namespace {

constexpr float kHeightStep = 0.05f;   // a D-pad press up or down

float snapped(const MoveTarget& t, float v) {
    v = clamp(v, 0.f, 1.f);
    if (!t.selector() || t.param->steps < 2) return v;
    return float(stepOf(v, t.param->steps)) / float(t.param->steps - 1);
}

// The point a cursor step holds: the first at or after `from` and before `to`, the later one where
// two share a tick (the one that sounds there on). The clip's last step holds a point at its very
// end too. -1 when there is none.
int pointIn(const AutoLane& lane, int64_t from, int64_t to, int64_t content) {
    const std::vector<AutoPoint>& p = lane.points;
    for (size_t i = 0; i < p.size(); ++i) {
        const int64_t t = p[i].tick;
        if (t < from || p[i].value < 0.f) continue;
        if (t >= to && !(to >= content && t <= content)) break;
        while (i + 1 < p.size() && p[i + 1].tick == p[i].tick && p[i + 1].value >= 0.f) ++i;
        return int(i);
    }
    return -1;
}

const char* const kSlotNames[kSoundSlots] = {"instrument", "fx 1", "fx 2", "mod a", "mod b"};

}  // namespace

// ---- which parameter ----

const MoveTarget* NotesRoom::curveTarget() const {
    return curveAt_ >= 0 && curveAt_ < int(targets_.size()) ? &targets_[size_t(curveAt_)] : nullptr;
}

std::string NotesRoom::curveModule(const Studio& s) const {
    const MoveTarget* t = curveTarget();
    return t ? slotModule(s.doc.project().sounds[size_t(s.focus())], t->slot) : std::string();
}

const AutoLane* NotesRoom::curveLane(const Studio& s, const Clip& c) const {
    const MoveTarget* t = curveTarget();
    if (!t) return nullptr;
    return findCurve(c, t->slot, t->index, slotModule(s.doc.project().sounds[size_t(s.focus())], t->slot));
}

// The list again (the sound may have changed), staying on the same parameter where it still is. The
// first time on a track: a move the clip already has, or the first parameter.
void NotesRoom::refreshTargets(const Studio& s) {
    const int track = s.focus() & 7;
    moveTargets(s, s.focus(), targets_);
    int at = -1;
    for (size_t i = 0; i < targets_.size() && at < 0; ++i)
        if (targets_[i].slot == curveSlot_[track] && targets_[i].index == curveParam_[track]) at = int(i);
    if (at < 0) {
        const ClipHit clip = clipAt(s.arr(), s.focus(), tick_);
        for (size_t i = 0; clip && i < targets_.size() && at < 0; ++i) {
            curveAt_ = int(i);
            if (curveLane(s, *clip.clip)) at = int(i);
        }
        if (at < 0 && !targets_.empty()) at = 0;
    }
    curveAt_ = at;
    if (const MoveTarget* t = curveTarget()) {
        curveSlot_[track] = t->slot;
        curveParam_[track] = t->index;
    }
}

void NotesRoom::pickTarget(Studio& s, int at) {
    if (targets_.empty()) return;
    at = clamp(at, 0, int(targets_.size()) - 1);
    if (at == curveAt_) return;
    endGesture();
    curveSel_ = false;
    curveAt_ = at;
    curveSlot_[s.focus() & 7] = targets_[size_t(at)].slot;
    curveParam_[s.focus() & 7] = targets_[size_t(at)].index;
    rideCurve(s);
}

// L1 / R1: the first parameter of the page before or after, as the pages of SOUND turn.
void NotesRoom::turnCurvePage(Studio& s, int dir) {
    const MoveTarget* t = curveTarget();
    if (!t) return;
    auto pageOf = [](const MoveTarget& m) { return m.slot * kPagesPerModule + m.index / 8; };
    const int now = pageOf(*t);
    int at = curveAt_;
    if (dir > 0) {
        while (at < int(targets_.size()) && pageOf(targets_[size_t(at)]) == now) ++at;
        if (at >= int(targets_.size())) return;
    } else {
        while (at >= 0 && pageOf(targets_[size_t(at)]) == now) --at;
        if (at < 0) return;
        const int before = pageOf(targets_[size_t(at)]);
        while (at > 0 && pageOf(targets_[size_t(at - 1)]) == before) --at;
    }
    pickTarget(s, at);
    const MoveTarget& m = targets_[size_t(curveAt_)];
    char buf[64];
    std::snprintf(buf, sizeof buf, "%s: %s %s", kSlotNames[m.slot], m.info->name, m.info->pages[m.index / 8].name);
    s.say(buf);
}

// Select + L1 / R1: the next parameter this clip already moves, round the list.
void NotesRoom::nextMove(Studio& s, int dir) {
    const ClipHit clip = clipAt(s.arr(), s.focus(), tick_);
    const int n = int(targets_.size());
    const int was = curveAt_;
    for (int k = 1; clip && k <= n; ++k) {
        curveAt_ = ((was + dir * k) % n + n) % n;
        const bool has = curveLane(s, *clip.clip) != nullptr;
        const int at = curveAt_;
        curveAt_ = was;
        if (!has) continue;
        if (at == was) break;
        pickTarget(s, at);
        return;
    }
    s.say(clip && curveLane(s, *clip.clip) ? "the only move in this clip" : "no other moves in this clip");
}

void NotesRoom::toggleCurveMode(Studio& s) {
    syncTrack(s);
    endGesture();
    curveSel_ = false;
    if (curveMode()) {
        page = 0;
        s.say("moves off");
        return;
    }
    refreshTargets(s);
    if (targets_.empty()) {
        s.say("no sound on this track to move");
        return;
    }
    selection_.clear();
    page = kCurvePage;
    rideCurve(s);
    s.say("moves");
}

// ---- the cursor ----

float NotesRoom::curveValue(const Studio& s) const {
    const MoveTarget* t = curveTarget();
    if (!t) return 0.f;
    const float own = moduleSlot(s.doc.project().sounds[size_t(s.focus())], t->slot).params[size_t(t->index)];
    const ClipHit clip = clipAt(s.arr(), s.focus(), tick_);
    const AutoLane* lane = clip ? curveLane(s, *clip.clip) : nullptr;
    const float v = lane ? laneValueAt(*lane, clipLocal(*clip.clip, tick_)) : kNoLock;
    return v >= 0.f ? v : own;
}

void NotesRoom::rideCurve(const Studio& s) { height_ = curveValue(s); }

int NotesRoom::cursorPoint(const Studio& s) const {
    const ClipHit clip = clipAt(s.arr(), s.focus(), tick_);
    const AutoLane* lane = clip ? curveLane(s, *clip.clip) : nullptr;
    if (!lane) return -1;
    const int64_t at = clipLocal(*clip.clip, tick_);
    return pointIn(*lane, at, at + gridTicks(s), clipContent(*clip.clip));
}

// The selection inside what the clip under the cursor repeats: false when there is none there.
bool NotesRoom::curveStretch(const Studio& s, int64_t* a, int64_t* b) const {
    const ClipHit clip = clipAt(s.arr(), s.focus(), tick_);
    if (!curveSel_ || !clip) return false;
    const Clip& c = *clip.clip;
    const int64_t content = clipContent(c), from = std::max(curveFrom_, c.start), to = std::min(curveTo_, c.start + c.length);
    if (to <= from) return false;
    *a = clipLocal(c, from);
    *b = std::min(*a + (to - from), content);
    return true;
}

bool NotesRoom::moveCurveCursor(Studio& s, int steps) {
    syncTrack(s);
    const int64_t to = stepped(s, tick_, steps);
    if (to == tick_) return false;
    if (curveGesture()) {
        // What is in hand stays in its clip, and in one pass of its loop.
        const ClipHit clip = clipById(*curveBase_, g_.pattern);
        if (!clip) return false;
        const int64_t start = clip.clip->start + (tick_ - clip.clip->start) / curveContent_ * curveContent_;
        const int64_t local = to - start;
        if (local < 0 || local >= curveContent_) return false;
        if (g_.kind == Gesture::CurveDraw) {
            // A column for every step passed, on the straight line between the two heights.
            const int64_t g = gridTicks(s);
            const int dir = to > tick_ ? 1 : -1;
            for (int64_t t = tick_ + dir * g; dir > 0 ? t < to : t > to; t += dir * g) drawColumn(t - start, height_);
            tick_ = to;
            drawColumn(local, height_);
            applyDraw(s);
        } else if (g_.kind == Gesture::CurveDrag) {
            const int64_t d = g_.dTick + (to - tick_);
            for (int i : curveHeld_) {
                const int64_t t = curveLane0_.points[size_t(i)].tick + d;
                if (t < 0 || t > curveContent_) return false;
            }
            if (g_.amount) {   // the selection goes with its points
                curveFrom_ += to - tick_;
                curveTo_ += to - tick_;
            }
            tick_ = to;
            g_.dTick = d;
            applyHeld(s);
        } else {
            return false;
        }
    } else {
        tick_ = to;
        rideCurve(s);
        if (selectHeld_) {
            curveSel_ = selectMoved_ = true;
            curveFrom_ = std::min(anchorTick_, tick_);
            curveTo_ = std::max(anchorTick_, tick_) + gridTicks(s);
        }
    }
    follow(s);
    ensureVisible(s);
    return true;
}

// Green: the cursor's height, and what is in hand with it.
bool NotesRoom::moveHeight(Studio& s, float to) {
    const MoveTarget* t = curveTarget();
    if (!t) return false;
    to = snapped(*t, to);
    if (to == height_) return false;
    height_ = to;
    if (g_.kind == Gesture::CurveDrag) {
        applyHeld(s);
    } else if (g_.kind == Gesture::CurveDraw) {
        const ClipHit clip = clipById(*curveBase_, g_.pattern);
        if (clip) drawColumn(clipLocal(*clip.clip, tick_), height_);
        applyDraw(s);
    }
    return true;
}

// ---- gestures ----

// Starts one on the clip under the cursor, or on a clip made for it as a note there would make one.
bool NotesRoom::beginCurve(Studio& s, Gesture::Kind kind, const char* label) {
    const MoveTarget* t = curveTarget();
    if (!t || s.refusedWhileLocked()) return false;
    beginGesture(s, kind, label);
    curveBase_ = g_.base;
    ClipHit clip = clipAt(*curveBase_, s.focus(), tick_);
    if (!clip) {
        Note n;
        n.start = int32_t(tick_);
        n.length = 1;
        NoteRef r;
        r.tick = tick_;
        r.pitch = n.pitch;
        const ArrangementPtr with = rewriteNotes(*curveBase_, s.focus(), {}, {n}, s.doc);
        curveBase_ = rewriteNotes(*with, s.focus(), {r}, {}, s.doc);
        clip = clipAt(*curveBase_, s.focus(), tick_);
    }
    if (!clip) {
        endGesture();
        return false;
    }
    g_.pattern = clip.clip->id;
    curveContent_ = std::max<int64_t>(clipContent(*clip.clip), 1);
    const AutoLane* lane = curveLane(s, *clip.clip);
    curveLane0_ = newCurve(t->slot, t->index, t->selector(), curveModule(s));
    if (lane) curveLane0_.points = lane->points;
    curveHeld_.clear();
    curveDrawn_.clear();
    height0_ = height_;
    return true;
}

bool NotesRoom::curveGesture() const { return g_.kind >= Gesture::CurveDrag; }

bool NotesRoom::applyCurve(Studio& s, AutoLane lane) {
    const ClipHit clip = clipById(*curveBase_, g_.pattern);
    if (!clip) {
        endGesture();
        return false;
    }
    return gestureApply(s, replaceClip(*curveBase_, g_.pattern, withCurve(*clip.clip, std::move(lane)), s.doc));
}

// The points in hand where the hand has them: each moved by the same time and the same value.
void NotesRoom::applyHeld(Studio& s) {
    const MoveTarget* t = curveTarget();
    if (!t || curveHeld_.empty()) return;
    const float up = height_ - height0_;
    AutoLane lane = curveLane0_;
    if (g_.dTick == 0) {
        for (int i : curveHeld_) lane.points[size_t(i)].value = snapped(*t, lane.points[size_t(i)].value + up);
        applyCurve(s, std::move(lane));
        return;
    }
    std::vector<AutoPoint> moved;
    size_t k = 0, kept = 0;
    for (size_t i = 0; i < lane.points.size(); ++i) {
        AutoPoint p = lane.points[i];
        if (k < curveHeld_.size() && size_t(curveHeld_[k]) == i) {
            ++k;
            p.tick = int32_t(p.tick + g_.dTick);
            p.value = snapped(*t, p.value + up);
            moved.push_back(p);
        } else {
            lane.points[kept++] = p;
        }
    }
    lane.points.resize(kept);
    applyCurve(s, drawSpan(lane, moved.front().tick, moved.back().tick, moved));
}

void NotesRoom::drawColumn(int64_t local, float value) {
    size_t i = 0;
    while (i < curveDrawn_.size() && curveDrawn_[i].tick < local) ++i;
    if (i < curveDrawn_.size() && curveDrawn_[i].tick == local) curveDrawn_[i].value = value;
    else curveDrawn_.insert(curveDrawn_.begin() + long(i), AutoPoint{int32_t(local), value});
}

void NotesRoom::applyDraw(Studio& s) {
    if (curveDrawn_.empty()) return;
    std::vector<AutoPoint> p = curveDrawn_;
    // Drawn on the clip's last step, the curve goes on to its end.
    if (p.back().tick + gridTicks(s) >= curveContent_) p.push_back({int32_t(curveContent_), p.back().value});
    const int64_t a = p.front().tick, b = p.back().tick;
    thinPoints(p, 0.0005f, curveLane0_.hold);
    applyCurve(s, drawSpan(curveLane0_, a, b, p));
}

// Orange: the points selected, or the one under the cursor; where there is none, a new one on the
// curve. While F1 records, the parameter itself, recorded at the playhead.
bool NotesRoom::turnCurve(Studio& s, float delta, int steps) {
    syncTrack(s);
    const MoveTarget* t = curveTarget();
    if (!t) return false;
    const float unit = t->selector() && t->param->steps > 1 ? 1.f / float(t->param->steps - 1) : 0.005f;
    const float by = steps != 0 ? unit * float(steps) : delta;
    if (takingMoves(s, s.focus())) {
        float now = moduleSlot(s.doc.project().sounds[size_t(s.focus())], t->slot).params[size_t(t->index)];
        playedValue(s, s.focus(), t->slot, t->index, &now);
        s.moves->moveParam(s, t->slot, t->index, snapped(*t, now + by), t->selector(), false);
        curveTook_ = steps == 0;
        return true;
    }
    if (curveTook_) return false;   // F1 stopped under the stick: nothing more until it is let go
    if (g_.kind != Gesture::CurveTurn) {
        const float at = curveValue(s);
        int64_t a = 0, b = 0;
        const bool stretch = curveStretch(s, &a, &b);
        if (!beginCurve(s, Gesture::CurveTurn, "bend a move")) return false;
        std::vector<AutoPoint>& p = curveLane0_.points;
        if (stretch) {
            for (size_t i = 0; i < p.size(); ++i)
                if (p[i].tick >= a && p[i].tick <= b && p[i].value >= 0.f) curveHeld_.push_back(int(i));
        } else {
            const ClipHit clip = clipById(*curveBase_, g_.pattern);
            const int64_t local = clipLocal(*clip.clip, tick_);
            int i = pointIn(curveLane0_, local, local + gridTicks(s), curveContent_);
            if (i < 0) {
                i = 0;
                while (i < int(p.size()) && p[size_t(i)].tick <= local) ++i;
                p.insert(p.begin() + long(i), AutoPoint{int32_t(local), at});
            }
            curveHeld_.push_back(i);
        }
        if (curveHeld_.empty()) {
            endGesture();
            s.say("no points there");
            return false;
        }
        height0_ = height_ = curveLane0_.points[size_t(curveHeld_[0])].value;
        curveTurned_ = 0.f;
    }
    // The amount is kept to what still changes something, so the stick answers at once when it
    // turns back.
    float lo = 1.f, hi = 0.f;
    for (int i : curveHeld_) {
        lo = std::min(lo, curveLane0_.points[size_t(i)].value);
        hi = std::max(hi, curveLane0_.points[size_t(i)].value);
    }
    const float turned = clamp(curveTurned_ + by, -hi, 1.f - lo);
    if (turned == curveTurned_) return false;
    curveTurned_ = turned;
    AutoLane lane = curveLane0_;
    for (int i : curveHeld_) {
        float& v = lane.points[size_t(i)].value;
        v = snapped(*t, v + turned);
    }
    height_ = lane.points[size_t(curveHeld_[0])].value;
    applyCurve(s, std::move(lane));
    return true;
}

// ---- the buttons ----

void NotesRoom::curvePressA(Studio& s) {
    syncTrack(s);
    int64_t a = 0, b = 0;
    const bool stretch = curveStretch(s, &a, &b);
    aHeld_ = true;
    if (!beginCurve(s, Gesture::CurveDrag, "move point")) return;
    std::vector<AutoPoint>& p = curveLane0_.points;
    if (stretch) {
        for (size_t i = 0; i < p.size(); ++i)
            if (p[i].tick >= a && p[i].tick <= b && p[i].value >= 0.f) curveHeld_.push_back(int(i));
        if (curveHeld_.empty()) {
            endGesture();
            s.say("no points there");
            return;
        }
        g_.label = curveHeld_.size() == 1 ? "move point" : "move points";
        g_.amount = 1;
        return;
    }
    const ClipHit clip = clipById(*curveBase_, g_.pattern);
    const int64_t local = clipLocal(*clip.clip, tick_);
    const int at = pointIn(curveLane0_, local, local + gridTicks(s), curveContent_);
    if (at >= 0) {
        curveHeld_.push_back(at);
        height0_ = height_ = p[size_t(at)].value;
        return;
    }
    // A new point where the cursor is, in hand for as long as A is held.
    g_.label = "add point";
    size_t i = 0;
    while (i < p.size() && p[i].tick <= local) ++i;
    p.insert(p.begin() + long(i), AutoPoint{int32_t(local), snapped(*curveTarget(), height_)});
    curveHeld_.push_back(int(i));
    applyHeld(s);
}

void NotesRoom::curveDelete(Studio& s) {
    syncTrack(s);
    endGesture();
    int64_t a = 0, b = 0;
    const bool stretch = curveStretch(s, &a, &b);
    const int at = cursorPoint(s);
    if (!stretch && at < 0) {
        s.say("no point here");
        return;
    }
    if (!beginCurve(s, Gesture::CurveDrag, "delete point")) return;
    AutoLane lane = curveLane0_;
    size_t kept = 0;
    for (size_t i = 0; i < lane.points.size(); ++i) {
        const AutoPoint p = lane.points[i];
        if (stretch ? p.tick >= a && p.tick <= b : int(i) == at) continue;
        lane.points[kept++] = p;
    }
    const int gone = int(lane.points.size() - kept);
    lane.points.resize(kept);
    if (gone != 1) g_.label = "delete points";
    const bool done = gone > 0 && applyCurve(s, std::move(lane));
    endGesture();
    char buf[40];
    std::snprintf(buf, sizeof buf, "delete %d %s", gone, gone == 1 ? "point" : "points");
    s.say(done ? buf : "no points there");
    curveSel_ = false;
    rideCurve(s);
}

void NotesRoom::curveCopy(Studio& s) {
    syncTrack(s);
    endGesture();
    const ClipHit clip = clipAt(s.arr(), s.focus(), tick_);
    const AutoLane* lane = clip ? curveLane(s, *clip.clip) : nullptr;
    if (!lane) {
        s.say("nothing moves it here");
        return;
    }
    int64_t a = 0, b = clipContent(*clip.clip);
    const bool stretch = curveStretch(s, &a, &b);
    curveClip_ = sliceLane(*lane, a, b).points;
    curveSpan_ = b - a;
    s.say(stretch ? "copy the stretch" : "copy the move");
}

void NotesRoom::curvePaste(Studio& s) {
    syncTrack(s);
    endGesture();
    if (curveClip_.empty()) {
        s.say("no move copied yet");
        return;
    }
    if (!beginCurve(s, Gesture::CurveDraw, "paste move")) return;
    const ClipHit clip = clipById(*curveBase_, g_.pattern);
    const int64_t local = clipLocal(*clip.clip, tick_), end = std::min(local + curveSpan_, curveContent_);
    AutoLane from = curveLane0_;
    from.points = curveClip_;
    std::vector<AutoPoint> p = sliceLane(from, 0, end - local).points;
    for (AutoPoint& q : p) {
        q.tick = int32_t(q.tick + local);
        if (q.value >= 0.f) q.value = snapped(*curveTarget(), q.value);
    }
    const int64_t start = tick_ - local;
    const bool done = applyCurve(s, laySpan(curveLane0_, local, end, p, curveContent_));
    endGesture();
    s.say(done ? "paste move" : "it is already so");
    // What was pasted is selected, and the cursor stands after it for the next.
    curveSel_ = true;
    curveFrom_ = start + local;
    curveTo_ = start + end;
    tick_ = gridFloor(s, std::min(start + end, tapeTicks(s) - 1));
    seenRevision_ = s.doc.arrangementRevision();
    rideCurve(s);
    follow(s);
    ensureVisible(s);
}

// Select + B held: the parameter's whole move goes from the clip.
void NotesRoom::clearCurve(Studio& s) {
    syncTrack(s);
    endGesture();
    if (!beginCurve(s, Gesture::CurveDraw, "clear move")) return;
    AutoLane lane = curveLane0_;
    lane.points.clear();
    const bool done = applyCurve(s, std::move(lane));
    endGesture();
    curveSel_ = false;
    if (done) {
        char buf[48];
        std::snprintf(buf, sizeof buf, "clear %s", curveTarget()->param->name);
        s.say(buf);
    }
    rideCurve(s);
}

bool NotesRoom::curveButton(Studio& s, const BtnEvent& e) {
    const Btn b = e.button;
    const bool select = s.isHeld(Btn::Select) && b != Btn::Select;
    switch (b) {
    case Btn::Select:
        if (e.down) {
            syncTrack(s);
            endGesture();
            selectHeld_ = true;
            selectMoved_ = selectUsed_ = false;
            selectAt_ = e.time;
            anchorTick_ = tick_;
        } else {
            if (selectHeld_ && !selectMoved_ && !selectUsed_ && e.time - selectAt_ < Desk::kTapSeconds) curveSel_ = false;
            selectHeld_ = false;
        }
        return true;
    case Btn::A:
        if (e.down) {
            if (!select) curvePressA(s);
        } else {
            aHeld_ = false;
            if (g_.kind == Gesture::CurveDrag) endGesture();
        }
        return true;
    case Btn::B:
        if (e.down) {
            const ClipHit clip = clipAt(s.arr(), s.focus(), tick_);
            if (!select) curveDelete(s);
            else if (s.refusedWhileLocked()) return true;
            else if (clip && curveLane(s, *clip.clip)) hold_.begin(kHoldClearCurve, s.time);   // update() clears when the ring is full
            else s.say("nothing moves it here");
        } else if (hold_.down() == kHoldClearCurve && hold_.release() != 0) {
            s.say("hold to clear the move");
        }
        return true;
    case Btn::X:
        if (e.down && select) {
            const ClipHit clip = clipAt(s.arr(), s.focus(), tick_);
            endGesture();
            if (!clip) {
                s.say("no clip here");
                return true;
            }
            curveSel_ = true;
            curveFrom_ = tick_ - clipLocal(*clip.clip, tick_);
            curveTo_ = curveFrom_ + clipContent(*clip.clip);
            s.say("the whole move");
        } else if (e.down) {
            syncTrack(s);
            curveSel_ = false;
            if (!beginCurve(s, Gesture::CurveDraw, "draw a move")) return true;
            height_ = snapped(*curveTarget(), height_);
            const ClipHit clip = clipById(*curveBase_, g_.pattern);
            drawColumn(clipLocal(*clip.clip, tick_), height_);
            applyDraw(s);
        } else if (g_.kind == Gesture::CurveDraw) {
            endGesture();
        }
        return true;
    case Btn::Y:
        if (e.down) {
            if (select) curvePaste(s);
            else curveCopy(s);
        }
        return true;
    case Btn::Left:
    case Btn::Right:
        if (e.down) moveCurveCursor(s, b == Btn::Left ? -1 : 1);
        return true;
    case Btn::Up:
    case Btn::Down:
        if (e.down && curveTarget()) {
            const MoveTarget& t = *curveTarget();
            const float unit = t.selector() && t.param->steps > 1 ? 1.f / float(t.param->steps - 1) : kHeightStep;
            moveHeight(s, height_ + (b == Btn::Up ? unit : -unit));
        }
        return true;
    case Btn::L1:
    case Btn::R1:
        if (e.down) {
            if (select) nextMove(s, b == Btn::L1 ? -1 : 1);
            else turnCurvePage(s, b == Btn::L1 ? -1 : 1);
        }
        return true;
    default: return false;
    }
}

// ---- the parameter band ----

CellInfo NotesRoom::curveCell(const Studio& s, int hue) const {
    CellInfo c;
    static const char* const kNames[4] = {"time", "height", "move", "value"};
    const MoveTarget* t = curveTarget();
    if (hue > 0 && !t) return c;
    c.name = kNames[hue & 3];
    if (hue == 2) c.steps = std::max(2, int(targets_.size()));
    if ((hue == 1 || hue == 3) && t->selector()) c.steps = std::max(2, int(t->param->steps));
    if (hue == 1 || hue == 3) c.bipolar = t->param->bipolar;
    return c;
}

float NotesRoom::curveNorm(const Studio& s, int hue) const {
    if (hue == 1) return height_;
    if (hue == 2) return targets_.size() > 1 ? float(curveAt_) / float(targets_.size() - 1) : 0.f;
    const MoveTarget* t = curveTarget();
    float v = 0.f;
    if (t && takingMoves(s, s.focus()) && playedValue(s, s.focus(), t->slot, t->index, &v)) return v;
    return curveValue(s);
}

std::string NotesRoom::curveText(const Studio& s, int hue) const {
    const MoveTarget* t = curveTarget();
    if (!t) return "";
    if (hue == 2) return t->param->name;
    char buf[48];
    formatParam(*t->param, curveNorm(s, hue), buf, sizeof buf);
    return buf;
}

// ---- the picture ----

void NotesRoom::drawCurve(Canvas& c, Studio& s, float x0, float x1, float top, float bottom, int64_t view0, int64_t view1,
                          double pxPerTick, int touched) {
    const Theme& t = theme();
    const MoveTarget* target = curveTarget();
    if (!target) return;
    const TrackLane& lane = *s.arr().tracks[size_t(s.focus())];
    const std::string& module = slotModule(s.doc.project().sounds[size_t(s.focus())], target->slot);
    const float own = moduleSlot(s.doc.project().sounds[size_t(s.focus())], target->slot).params[size_t(target->index)];
    auto X = [&](int64_t tick) { return float(double(x0) + double(tick - view0) * pxPerTick); };
    const float y0 = top + 20.f, y1 = bottom - 6.f;   // the value's range; the name sits above it
    auto Y = [&](float v) { return y1 - clamp(v, 0.f, 1.f) * (y1 - y0); };
    const Color blue = hueColor(Hue::Blue), green = hueColor(Hue::Green), white = hueColor(Hue::White), orange = hueColor(Hue::Orange);
    const int64_t g = gridTicks(s);
    const float stepW = float(double(g) * pxPerTick);

    c.fillRect(x0, top, x1 - x0, bottom - top, t.panel);
    // Beats (in a pattern every fourth step), and the middle of the range.
    c.beginPath();
    const ClipHit pat = pattern(s);
    const int64_t beat = pat ? 4 * g : int64_t(kPPQ) * 4 / (s.arr().sigDen > 0 ? s.arr().sigDen : 4);
    for (int64_t at = view0 + beat; at < view1; at += beat) {
        c.moveTo(X(at), top);
        c.lineTo(X(at), bottom);
    }
    c.moveTo(x0, Y(0.5f));
    c.lineTo(x1, Y(0.5f));
    c.stroke(mix(t.panel, t.body, target->param->bipolar ? 0.9f : 0.6f), 1.f, Cap::Butt);

    // The stretch selected, and the cursor's column.
    if (curveSel_) {
        const float a = std::max(X(curveFrom_), x0), b = std::min(X(curveTo_), x1);
        if (b > a) c.fillRect(a, top, b - a, bottom - top, t.neutral.alpha(0.13f));
    }
    if (tick_ >= view0 && tick_ < view1) c.fillRect(X(tick_), top, stepW, bottom - top, blue.alpha(touched == 0 ? 0.24f : 0.16f));

    // Each clip in view, once for every pass of its loop: the sound's own value where nothing moves
    // the parameter, a move that sleeps, or the curve with its points.
    const float clipTop = top + 1.f;
    int64_t covered = view0;
    const AutoLane* asleep = nullptr;
    for (const std::shared_ptr<const Clip>& cp : lane.clips) {
        const Clip& clip = *cp;
        const int64_t end = clip.start + clip.length;
        if (end <= view0) continue;
        if (clip.start >= view1) break;
        if (clip.start > covered) c.fillRect(X(covered), top, X(clip.start) - X(covered), bottom - top, t.background.alpha(0.62f));
        covered = std::max(covered, end);
        const float cx0 = std::max(X(clip.start), x0), cx1 = std::min(X(end), x1);
        c.line(cx0, clipTop, cx1, clipTop, mix(t.neutral, t.background, 0.3f), stroke::kHair, Cap::Butt);

        const AutoLane* curve = curveLane(s, clip);
        const AutoLane* dim = nullptr;
        for (const AutoLane& l : clip.lanes)
            if (!curve && l.slot == target->slot && l.param == target->index && l.curve && !l.points.empty() && !curveAwake(l, module)) dim = &l;
        if (dim) asleep = dim;
        if (!curve) {
            c.beginPath();
            for (float x = cx0; x < cx1; x += 14.f) {
                c.moveTo(x, Y(own));
                c.lineTo(std::min(x + 7.f, cx1), Y(own));
            }
            c.stroke(mix(t.body, t.neutral, 0.35f), stroke::kHair, Cap::Butt);
        }
        const AutoLane* shown = curve ? curve : dim;
        if (!shown) continue;
        const int64_t content = std::max<int64_t>(clipContent(clip), 1);
        const std::vector<AutoPoint>& p = shown->points;
        const int64_t firstPass = std::max<int64_t>(0, (view0 - clip.start) / content);
        // The line, then its points: two strokes, however many there are.
        c.beginPath();
        for (int64_t base = clip.start + firstPass * content; base < std::min(end, view1); base += content) {
            const int64_t stop = std::min(std::min(base + content, end), view1), from = std::max(base, view0);
            if (stop <= from) continue;
            float v = laneValueAt(*shown, from - base);
            bool pen = v >= 0.f;
            if (pen) c.moveTo(X(from), Y(v));
            for (const AutoPoint& q : p) {
                const int64_t at = base + q.tick;
                if (at <= from || at > stop) continue;
                if (q.value < 0.f) {
                    if (pen) c.lineTo(X(at), Y(v));
                    pen = false;
                    continue;
                }
                if (!pen) c.moveTo(X(at), Y(q.value));
                else if (shown->hold) c.lineTo(X(at), Y(v));
                if (pen || shown->hold) c.lineTo(X(at), Y(q.value));
                v = q.value;
                pen = true;
            }
            if (pen) c.lineTo(X(stop), Y(laneValueBefore(*shown, stop - base)));
        }
        c.stroke(curve ? t.neutral : mix(t.body, t.neutral, 0.2f), curve ? stroke::kLine : stroke::kHair, Cap::Round);
        if (!curve) continue;
        c.beginPath();
        bool any = false;
        for (const AutoPoint& q : p) {
            const int64_t at = clip.start + q.tick;
            if (q.value < 0.f || at < view0 || at > view1 || q.tick > content) continue;
            const float px = X(at);
            c.moveTo(px - 3.5f, Y(q.value));
            c.lineTo(px + 3.5f, Y(q.value));
            any = true;
        }
        if (any) c.stroke(white, 7.f, Cap::Butt);
        // A pattern's locks on the same parameter: they win on their steps.
        if (target->slot <= kSlotFx2 && isPattern(clip)) {
            const int32_t step = patternStep(clip);
            bool locks = false;
            for (int i = 0; i < clip.steps; ++i) {
                const float lv = lockAt(clip, i, target->slot, target->index);
                if (lv < 0.f) continue;
                if (!locks) c.beginPath();
                locks = true;
                c.moveTo(X(clip.start + int64_t(i) * step) + 1.f, Y(lv));
                c.lineTo(X(clip.start + int64_t(i + 1) * step) - 1.f, Y(lv));
            }
            if (locks) c.stroke(mix(t.neutral, t.background, 0.35f), 6.f, Cap::Butt);
        }
    }
    if (covered < view1) c.fillRect(X(covered), top, x1 - X(covered), bottom - top, t.background.alpha(0.62f));

    // What a hand is recording of it.
    if (s.rec.on && s.rec.track == s.focus()) {
        for (const RecordedMove& m : s.rec.moves) {
            if (m.slot != target->slot || m.param != target->index || m.points.empty()) continue;
            c.beginPath();
            float px = -1.f, v = 0.f;
            for (const AutoPoint& q : m.points) {
                int64_t at = q.tick;
                if (pat && at >= pat.clip->start) at = pat.clip->start + clipLocal(*pat.clip, at);
                if (at < view0 || at > view1) continue;
                const float x = X(at);
                if (px < 0.f || x < px) c.moveTo(x, Y(q.value));
                else {
                    if (m.hold) c.lineTo(x, Y(v));
                    c.lineTo(x, Y(q.value));
                }
                px = x;
                v = q.value;
            }
            if (px >= 0.f) c.stroke(t.record, 3.f, Cap::Round);
        }
    }

    // The playhead, with a dot where the parameter is.
    {
        int64_t now = s.playheadTick();
        bool show = now >= view0 && now <= view1;
        if (pat) {
            show = now >= pat.clip->start && now < pat.clip->start + pat.clip->length;
            if (show) now = pat.clip->start + clipLocal(*pat.clip, now);
        }
        if (show) {
            c.line(X(now), top, X(now), bottom, t.neutral, 2.f, Cap::Butt);
            float v = 0.f;
            if (playedValue(s, s.focus(), target->slot, target->index, &v)) c.fillCircle(X(now), Y(v), 5.f, orange);
        }
    }

    // The cursor: its height across the column, ringed when a point is under it.
    if (tick_ >= view0 && tick_ < view1 && !s.play) {
        const float cx = X(tick_), hy = Y(height_);
        c.line(cx, hy, cx + std::max(stepW, 10.f), hy, green, touched == 1 ? 4.f : 3.f, Cap::Butt);
        const int at = cursorPoint(s);
        const ClipHit clip = clipAt(s.arr(), s.focus(), tick_);
        const AutoLane* curve = clip ? curveLane(s, *clip.clip) : nullptr;
        if (at >= 0 && curve) {
            const int64_t local = clipLocal(*clip.clip, tick_);
            c.strokeCircle(X(tick_ - local + curve->points[size_t(at)].tick), Y(curve->points[size_t(at)].value), 8.f, orange,
                           touched == 3 ? 3.f : 2.f);
        }
    }

    // The gutter: the range's ends, and the height in the parameter's own words.
    char buf[48];
    const float hy = Y(height_);
    if (hy - y0 > 16.f) {
        formatParam(*target->param, 1.f, buf, sizeof buf);
        c.text(x0 - 10.f, y0 + 1.f, buf, Font::Medium, 11.f, kit::dim(), AlignRight | AlignMiddle, 0.3f);
    }
    if (y1 - hy > 16.f) {
        formatParam(*target->param, 0.f, buf, sizeof buf);
        c.text(x0 - 10.f, y1 - 1.f, buf, Font::Medium, 11.f, kit::dim(), AlignRight | AlignMiddle, 0.3f);
    }
    formatParam(*target->param, height_, buf, sizeof buf);
    c.text(x0 - 10.f, hy + 1.f, buf, Font::SemiBold, 13.f, green, AlignRight | AlignMiddle, 0.3f);

    // The name, over the curve's top left: the slot, the module, its page, the parameter.
    char name[128];
    std::snprintf(name, sizeof name, "%s  %s %s  ", kSlotNames[target->slot], target->info->name, target->info->pages[target->index / 8].name);
    for (char* q = name; *q; ++q)
        if (*q >= 'a' && *q <= 'z') *q = char(*q - 'a' + 'A');
    const float ny = top + 14.f;
    c.text(x0 + 8.f, ny, name, Font::Medium, 11.f, kit::dim(), AlignLeft | AlignBaseline, 1.2f);
    const float w = c.textWidth(name, Font::Medium, 11.f, 1.2f);
    std::snprintf(buf, sizeof buf, "%s", target->param->name);
    for (char* q = buf; *q; ++q)
        if (*q >= 'a' && *q <= 'z') *q = char(*q - 'a' + 'A');
    c.text(x0 + 8.f + w, ny, buf, Font::SemiBold, 12.f, white, AlignLeft | AlignBaseline, 1.2f);
    if (asleep) {
        const ModuleInfo* made = s.registry.find(asleep->module.c_str());
        std::snprintf(name, sizeof name, "asleep: a move made for %s", made ? made->name : asleep->module.c_str());
        c.text(x1 - 8.f, ny, name, Font::Medium, 12.f, kit::dim(), AlignRight | AlignBaseline, 0.3f);
    }
}

void NotesRoom::curveHints(const Studio& s, std::vector<kit::Hint>& out) const {
    using namespace kit;
    if (s.isHeld(Btn::Select)) {
        out.push_back(dpadHint(kArmLeft | kArmRight, "select", true));
        out.push_back(capHint("X", "all"));
        out.push_back(capHint("Y", "paste"));
        out.push_back(hold_.holding() == kHoldClearCurve ? holdHint("B", "keep holding", "clear move", true) : holdHint("B", "", "clear move"));
        out.push_back(capHint2("L1", "R1", "next move"));
        return;
    }
    if (g_.kind == Gesture::CurveDraw || g_.kind == Gesture::CurveDrag) {
        const bool draw = g_.kind == Gesture::CurveDraw;
        out.push_back(capHint(draw ? "X" : "A", draw ? "drawing" : "holding", true));
        out.push_back(stickHint(0.7f, 0.7f, draw ? "draw" : "drag", true));
        out.push_back(dpadHint(kArmUp | kArmDown | kArmLeft | kArmRight, draw ? "draw" : "drag", true));
        return;
    }
    if (takingMoves(s, s.focus())) {
        out.push_back(stickHint(0.f, 1.f, "right: record it"));
        out.push_back(capHint2("L1", "R1", "page"));
        out.push_back(capHint("R3", "moves off"));
        return;
    }
    if (curveSel_) {
        out.push_back(capHint("A", "hold: move"));
        out.push_back(capHint("B", "delete"));
        out.push_back(capHint("Y", "copy"));
        out.push_back(capHint("SELECT", "tap: let go"));
        out.push_back(capHint("R3", "moves off"));
        return;
    }
    out.push_back(capHint("A", cursorPoint(s) >= 0 ? "hold: drag" : "point"));
    out.push_back(capHint("X", "hold: draw"));
    out.push_back(capHint("B", "delete"));
    out.push_back(capHint("R3", "moves off"));
    out.push_back(capHint2("L1", "R1", "page"));
    out.push_back(capHint("Y", "copy"));
    out.push_back(capHint("SELECT", "select"));
    out.push_back(capHint("R2", pattern(s) ? "shape" : "view", s.altRow));
}

}  // namespace nr
