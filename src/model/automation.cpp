// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/automation.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "core/slots.h"
#include "model/pattern.h"

namespace nr {

namespace {

// Index of the first point after a tick.
template <typename T>
size_t firstAfter(const std::vector<AutoPoint>& p, T tick) {
    size_t lo = 0, hi = p.size();
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (T(p[mid].tick) <= tick) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

template <typename T>
float valueOf(const AutoLane& lane, T tick) {
    const std::vector<AutoPoint>& p = lane.points;
    if (p.empty()) return kNoLock;
    const size_t i = firstAfter(p, tick);
    if (i == 0) return p.front().value;
    if (i == p.size()) return p.back().value;
    const AutoPoint& a = p[i - 1];
    const AutoPoint& b = p[i];
    if (lane.hold || a.value == b.value || a.value < 0.f || b.value < 0.f) return a.value;
    const double f = (double(tick) - double(a.tick)) / double(b.tick - a.tick);
    return float(double(a.value) + (double(b.value) - double(a.value)) * f);
}

void addPoint(std::vector<AutoPoint>& p, int64_t tick, float value) {
    const AutoPoint q = {int32_t(tick), value};
    if (!p.empty() && p.back().tick == q.tick) {
        if (p.back().value == value) return;
        // Of three points at one tick only the first and the last say anything.
        if (p.size() > 1 && p[p.size() - 2].tick == q.tick) p.pop_back();
        if (p.back().value == value && p.back().tick == q.tick) return;
    }
    p.push_back(q);
}

// A lane with everything but its points.
AutoLane like(const AutoLane& lane) {
    AutoLane out;
    out.slot = lane.slot;
    out.param = lane.param;
    out.curve = lane.curve;
    out.hold = lane.hold;
    out.module = lane.module;
    return out;
}

}  // namespace

// ---- reading a lane ----

float laneValueAt(const AutoLane& lane, int64_t tick) { return valueOf(lane, tick); }
float laneValueAtTime(const AutoLane& lane, double tick) { return valueOf(lane, tick); }

float laneValueBefore(const AutoLane& lane, int64_t tick) {
    const std::vector<AutoPoint>& p = lane.points;
    size_t i = firstAfter(p, tick - 1);   // the first point at the tick or later
    if (i < p.size() && int64_t(p[i].tick) == tick && !(lane.hold && i > 0)) return p[i].value;
    return i > 0 && lane.hold ? p[i - 1].value : laneValueAt(lane, tick);
}

int64_t clipContent(const Clip& c) {
    return c.loopLength > 0 && int64_t(c.loopLength) < c.length ? int64_t(c.loopLength) : c.length;
}

int64_t clipLocal(const Clip& c, int64_t tapeTick) {
    const int64_t content = clipContent(c);
    if (content <= 0) return 0;
    const int64_t m = (tapeTick - c.start) % content;
    return m < 0 ? m + content : m;
}

// ---- a clip's curves ----

bool isCurve(const Clip& c, const AutoLane& lane) { return lane.curve || (lane.slot <= kSlotFx2 && !isPattern(c)); }

bool curveAwake(const AutoLane& lane, const std::string& module) { return lane.module.empty() || lane.module == module; }

const std::string& slotModule(const Sound& s, int slot) {
    switch (slot) {
    case kSlotFx1: return s.fx[0].id;
    case kSlotFx2: return s.fx[1].id;
    case kSlotMod: return s.mod.id;
    case kSlotModB: return s.modB.id;
    default: return s.instrument.id;
    }
}

const AutoLane* findCurve(const Clip& c, int slot, int param, const std::string& module) {
    for (const AutoLane& l : c.lanes)
        if (l.slot == slot && l.param == param && !l.points.empty() && isCurve(c, l) && curveAwake(l, module)) return &l;
    return nullptr;
}

int curveCount(const Clip& c) {
    int n = 0;
    for (const AutoLane& l : c.lanes)
        if (!l.points.empty() && isCurve(c, l)) ++n;
    return n;
}

Clip withCurve(const Clip& c, AutoLane lane) {
    Clip out = c;
    lane.curve = true;
    size_t at = out.lanes.size();
    for (size_t i = 0; i < out.lanes.size(); ++i) {
        const AutoLane& l = out.lanes[i];
        if (l.slot == lane.slot && l.param == lane.param && isCurve(c, l) && curveAwake(l, lane.module)) {
            at = i;
            break;
        }
    }
    if (lane.points.empty()) {
        if (at < out.lanes.size()) out.lanes.erase(out.lanes.begin() + long(at));
    } else if (at < out.lanes.size()) {
        out.lanes[at] = std::move(lane);
    } else {
        out.lanes.push_back(std::move(lane));
    }
    return out;
}

AutoLane newCurve(int slot, int param, bool hold, const std::string& module) {
    AutoLane l;
    l.slot = uint8_t(clamp(slot, 0, kSoundSlots - 1));
    l.param = uint8_t(clamp(param, 0, kParamsPerModule - 1));
    l.curve = true;
    l.hold = hold;
    l.module = module;
    return l;
}

// ---- changing a curve ----

AutoLane laySpan(const AutoLane& lane, int64_t a, int64_t b, const std::vector<AutoPoint>& points, int64_t content) {
    if (b < a || points.empty()) return lane;
    AutoLane out = like(lane);
    const bool had = !lane.points.empty();
    for (const AutoPoint& p : lane.points)
        if (int64_t(p.tick) < a) addPoint(out.points, p.tick, p.value);
    // What sounded up to the edge still does: the old value there, then the jump.
    if (had && a > 0) addPoint(out.points, a, laneValueBefore(lane, a));
    if (had) addPoint(out.points, a, points.front().value);
    for (const AutoPoint& p : points) addPoint(out.points, clamp<int64_t>(p.tick, a, b), p.value);
    if (had && b < content) {
        addPoint(out.points, b, points.back().value);
        addPoint(out.points, b, laneValueAt(lane, b));
        for (const AutoPoint& p : lane.points)
            if (int64_t(p.tick) > b) addPoint(out.points, p.tick, p.value);
    }
    return out;
}

AutoLane drawSpan(const AutoLane& lane, int64_t a, int64_t b, const std::vector<AutoPoint>& points) {
    AutoLane out = like(lane);
    for (const AutoPoint& p : lane.points)
        if (int64_t(p.tick) < a) out.points.push_back(p);
    for (const AutoPoint& p : points) addPoint(out.points, clamp<int64_t>(p.tick, a, b), p.value);
    for (const AutoPoint& p : lane.points)
        if (int64_t(p.tick) > b) out.points.push_back(p);
    return out;
}

AutoLane sliceLane(const AutoLane& lane, int64_t a, int64_t b) {
    AutoLane out = like(lane);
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

// Played as a loop, the result gives the values the original gave from tick r on.
AutoLane rotateLane(const AutoLane& lane, int64_t r, int64_t loopLength) {
    AutoLane out = like(lane);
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

void thinPoints(std::vector<AutoPoint>& points, float tolerance, bool hold) {
    const size_t n = points.size();
    if (n < 2) return;
    std::vector<uint8_t> keep(n, 0);
    if (hold) {
        // A selector: only the points where it changes.
        keep[0] = 1;
        for (size_t i = 1; i < n; ++i) keep[i] = points[i].value != points[i - 1].value;
    } else {
        // Each run between two jumps by itself: the point furthest from the line between the ends
        // stays, and the two halves are looked at the same way (Ramer, Douglas, and Peucker, with
        // the distance measured in value alone).
        std::vector<std::pair<size_t, size_t>> todo;
        for (size_t from = 0; from < n;) {
            size_t to = from;
            while (to + 1 < n && points[to + 1].tick != points[to].tick && points[to + 1].value >= 0.f && points[to].value >= 0.f) ++to;
            keep[from] = keep[to] = 1;
            if (to > from + 1) todo.push_back({from, to});
            from = to + 1;
        }
        while (!todo.empty()) {
            const std::pair<size_t, size_t> run = todo.back();
            todo.pop_back();
            const AutoPoint &p = points[run.first], &q = points[run.second];
            double worst = double(tolerance);
            size_t at = 0;
            for (size_t i = run.first + 1; i < run.second; ++i) {
                const double f = double(points[i].tick - p.tick) / double(q.tick - p.tick);
                const double line = double(p.value) + (double(q.value) - double(p.value)) * f;
                const double off = std::fabs(double(points[i].value) - line);
                if (off > worst) {
                    worst = off;
                    at = i;
                }
            }
            if (at == 0) continue;
            keep[at] = 1;
            if (at > run.first + 1) todo.push_back({run.first, at});
            if (run.second > at + 1) todo.push_back({at, run.second});
        }
    }
    size_t kept = 0;
    for (size_t i = 0; i < n; ++i)
        if (keep[i]) points[kept++] = points[i];
    points.resize(kept);
}

// ---- recording ----

namespace {

bool isOwn(const std::vector<uint32_t>& own, uint32_t id) { return std::find(own.begin(), own.end(), id) != own.end(); }

// Clips over [from, to) of a track where there are none, on whole bars inside [lo, hi).
ArrangementPtr groundFor(ArrangementPtr a, int track, int64_t from, int64_t to, int64_t lo, int64_t hi,
                         std::vector<uint32_t>& takeClips, IdSource& ids) {
    const int64_t barRaw = ticksPerBar(a->sigNum, a->sigDen > 0 ? a->sigDen : 4);
    const int64_t bar = barRaw > 0 ? barRaw : int64_t(kPPQ) * 4;
    int64_t at = from;
    while (at < to) {
        const TrackLane& lane = *a->tracks[size_t(track)];
        const Clip* left = nullptr;
        const Clip* right = nullptr;
        const Clip* here = nullptr;
        for (const std::shared_ptr<const Clip>& c : lane.clips) {
            if (c->start + c->length <= at) left = c.get();
            else if (c->start <= at) here = c.get();
            else {
                right = c.get();
                break;
            }
        }
        if (here) {
            at = here->start + here->length;
            continue;
        }
        const int64_t leftEnd = left ? left->start + left->length : 0;
        const int64_t stop = right ? std::min(right->start, to) : to;
        const int64_t g0 = std::max(std::max(at - at % bar, leftEnd), lo);
        const int64_t g1 = std::min(std::min(((stop - 1) / bar + 1) * bar, right ? right->start : hi), hi);
        if (g1 <= g0) return a;
        if (left && leftEnd == g0 && isOwn(takeClips, left->id) && left->loopLength <= 0) {
            a = resizeClip(*a, left->id, left->start, g1 - left->start, ids);
        } else {
            Clip c;
            c.id = ids.newId();
            c.start = g0;
            c.length = g1 - g0;
            takeClips.push_back(c.id);
            a = insertClip(*a, track, c, ids);
        }
        at = g1;
    }
    return a;
}

}  // namespace

ArrangementPtr layMoves(const Arrangement& a, int track, int64_t rangeStart, int64_t rangeEnd,
                        const std::vector<RecordedMove>& moves, std::vector<uint32_t>& takeClips, IdSource& ids) {
    ArrangementPtr out = std::make_shared<Arrangement>(a);
    if (track < 0 || track >= kTracks || !a.tracks[size_t(track)]) return out;
    const int64_t lo = std::max<int64_t>(rangeStart, 0), hi = std::min(rangeEnd, tapeLengthTicks(a));
    for (const RecordedMove& m : moves) {
        const int64_t from = std::max(m.from, lo), to = std::min(m.to, hi);
        if (m.points.empty() || to <= from || m.slot >= kSoundSlots || m.param >= kParamsPerModule) continue;
        AutoLane whole = newCurve(m.slot, m.param, m.hold, m.module);
        whole.points = m.points;
        thinPoints(whole.points, kThinTolerance, m.hold);
        out = groundFor(out, track, from, to, lo, hi, takeClips, ids);

        std::vector<std::shared_ptr<const Clip>> under;
        for (const std::shared_ptr<const Clip>& c : out->tracks[size_t(track)]->clips)
            if (c->start < to && c->start + c->length > from) under.push_back(c);
        for (const std::shared_ptr<const Clip>& cp : under) {
            const Clip& c = *cp;
            const int64_t content = clipContent(c);
            const int64_t s0 = std::max(from, c.start), s1 = std::min(to, c.start + c.length);
            const AutoLane* old = findCurve(c, m.slot, m.param, m.module);
            AutoLane lane = newCurve(m.slot, m.param, m.hold, m.module);
            if (old) lane.points = old->points;
            // A pass of the clip's loop at a time: the later ones land over the earlier.
            for (int64_t s = s0; s < s1;) {
                const int64_t pass = c.start + (s - c.start) / content * content;
                const int64_t e = std::min(s1, pass + content);
                std::vector<AutoPoint> part = sliceLane(whole, s, e).points;
                for (AutoPoint& p : part) p.tick = int32_t(p.tick + (s - pass));
                lane = laySpan(lane, s - pass, e - pass, part, content);
                s = e;
            }
            out = replaceClip(*out, c.id, withCurve(c, std::move(lane)), ids);
        }
    }
    return out;
}

}  // namespace nr
