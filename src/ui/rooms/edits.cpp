// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/edits.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "audio/toy_play.h"
#include "core/slots.h"
#include "model/automation.h"
#include "model/pattern.h"
#include "model/toy_clip.h"
#include "ui/rooms/params.h"

namespace nr {

bool mergeRecordedNotes(Document& doc, int track, int64_t rangeStart, int64_t rangeEnd,
                        const std::vector<Note>& notes, std::vector<uint32_t>& takeClips, const char* label,
                        bool overdub) {
    return mergeRecording(doc, track, rangeStart, rangeEnd, notes, {}, takeClips, label, overdub);
}

bool mergeRecording(Document& doc, int track, int64_t rangeStart, int64_t rangeEnd, const std::vector<Note>& notes,
                    const std::vector<RecordedMove>& moves, std::vector<uint32_t>& takeClips, const char* label,
                    bool overdub, bool drums) {
    if (track < 0 || track >= kTracks || (notes.empty() && moves.empty()) || rangeEnd <= rangeStart) return false;
    std::vector<uint32_t> take = takeClips;
    ArrangementPtr next = doc.project().arrangement;
    // Overdub adds to what plays there, and a toy cannot take a note: it becomes the notes it makes.
    if (overdub)
        next = toysUnderToNotes(*next, track, notes, rangeStart, rangeEnd, playsPads(doc.project().sounds[size_t(track)]), doc);
    next = recordTake(*next, track, rangeStart, rangeEnd, notes, take, doc, overdub, drums);
    if (!moves.empty()) next = layMoves(*next, track, rangeStart, rangeEnd, moves, take, doc);
    if (!doc.commit(label, next)) return false;
    takeClips = std::move(take);
    return true;
}

const char* recordHint(const Studio& s, bool punch, bool other) {
    if (s.rec.on) return "stop rec";
    const bool overdub = (s.prefs.recordMode == RecordMode::Overdub) != other;
    // With Select held the mode is the news: said outright (the selection shows a punch).
    if (other) return overdub ? "overdub" : "replace";
    if (overdub) return punch ? "punch over" : "overdub";
    return punch ? "punch" : "rec";
}

bool planPrint(Studio& s, uint32_t clipId, PrintPlan* out) {
    const ClipHit hit = clipById(s.arr(), clipId);
    if (!hit) {
        s.say("no clip here to print");
        return false;
    }
    PrintPlan plan;
    plan.clipId = clipId;
    plan.track = hit.track;
    plan.tickFrom = hit.clip->start;
    plan.tickTo = hit.clip->start + hit.clip->length;
    plan.arrangement = s.doc.project().arrangement;
    if (out) *out = plan;
    return true;
}

bool finishPrint(Studio& s, const PrintPlan& plan, TakeId take) {
    if (take == 0) {
        s.say("nothing to print");
        return false;
    }
    if (s.doc.project().arrangement != plan.arrangement) {
        s.say("print dropped: the tape changed");
        return false;
    }
    const Arrangement& a = s.arr();
    const TakePtr data = s.doc.takes().get(take);
    if (!data) return false;
    Region r;
    r.take = take;
    r.start = ticksToFrames(plan.tickFrom, a.bpm);
    r.offset = 0;
    r.length = data->frames();
    // The effects and the modulation stay live after a print, so their moves stay too, in a clip
    // without notes over the region. The instrument's are in the audio.
    const ClipHit hit = clipById(a, plan.clipId);
    Clip rest;
    if (hit) rest = *hit.clip;
    rest.notes.clear();
    rest.lanes.clear();
    rest.steps = 0;
    rest.toy = nullptr;
    rest.follow = FollowMode::Off;   // no notes are left to follow anything
    rest.written = ChordRef();
    for (size_t i = 0; hit && i < hit.clip->lanes.size(); ++i) {
        const AutoLane& l = hit.clip->lanes[i];
        if (l.curve && l.slot != kSlotInstrument && !l.points.empty()) rest.lanes.push_back(l);
    }
    const ArrangementPtr without = rest.lanes.empty() ? removeClip(a, plan.clipId) : replaceClip(a, plan.clipId, rest, s.doc);
    const ArrangementPtr next = insertRegion(*without, plan.track, r, s.doc);
    if (!s.doc.commit("print", next)) return false;
    s.say(rest.lanes.empty() ? "print" : "print: the effects' moves stay in the clip");
    return true;
}

bool scrubPlayhead(Studio& s, float delta) {
    if (delta == 0.f || !(s.dt > 0.f)) return false;
    // Back from the per-frame step to the stick's speed: -1..1, the square of its deflection.
    s.scrub(delta * ParamController::kCrossSeconds / s.dt);
    return true;
}

void endScrub(Studio& s) { s.endScrub(); }

bool stepPlayhead(Studio& s, int steps) {
    const Arrangement& a = s.arr();
    const int64_t beat = int64_t(kPPQ) * 4 / (a.sigDen > 0 ? a.sigDen : 4);
    const int64_t unit = (steps >= 10 || steps <= -10) ? s.ticksPerBar() * (steps / 10) : beat * steps;
    const int64_t tick = s.playheadTick();
    // Land on the grid: from between two beats, a step goes to the next (or this) beat.
    const int64_t grid = (steps >= 10 || steps <= -10) ? s.ticksPerBar() : beat;
    int64_t base = tick - tick % grid;
    if (unit < 0 && tick != base) base += grid;
    const int64_t to = clamp<int64_t>(base + unit, 0, tapeLengthTicks(a));
    const int64_t frame = s.frameAtTick(to);
    if (frame == (int64_t)std::llround(s.tapePos())) return false;
    s.locate(frame);
    return true;
}

std::string playheadText(const Studio& s) {
    const Arrangement& a = s.arr();
    const int64_t tick = s.playheadTick();
    const int64_t bar = s.ticksPerBar();
    const int64_t beat = int64_t(kPPQ) * 4 / (a.sigDen > 0 ? a.sigDen : 4);
    char buf[48];
    std::snprintf(buf, sizeof buf, "%d.%d bar", int(tick / bar) + 1, int((tick % bar) / beat) + 1);
    return buf;
}

void playheadToBar(Studio& s, int dir) {
    const int64_t bar = s.ticksPerBar();
    const int64_t tick = s.playheadTick();
    const int64_t start = s.barStart(tick);
    int64_t to;
    if (dir > 0) {
        to = start + bar;
    } else {
        // Just past a bar line (a sixteenth or less) counts as being on it: go back one more.
        to = tick - start <= bar / 16 ? start - bar : start;
    }
    to = clamp<int64_t>(to, 0, tapeLengthTicks(s.arr()));
    s.locate(s.frameAtTick(to));
}

ClipHit neighbourClip(const Studio& s, int track, int dir) {
    ClipHit out;
    const Arrangement& a = s.arr();
    if (track < 0 || track >= kTracks) return out;
    const TrackLane& lane = *a.tracks[(size_t)track];
    const int64_t at = s.playheadTick();
    for (size_t i = 0; i < lane.clips.size(); ++i) {
        const std::shared_ptr<const Clip>& c = lane.clips[i];
        if (dir > 0 && c->start > at) {
            out.track = track;
            out.index = (int)i;
            out.clip = c;
            return out;
        }
        if (dir < 0 && c->start < at) {
            // The clip the playhead is inside counts only when the playhead is past its start;
            // a second press goes on to the one before.
            const bool inside = at < c->start + c->length;
            if (inside && at - c->start <= ticksPerBar(a.sigNum, a.sigDen) / 16) continue;
            out.track = track;
            out.index = (int)i;
            out.clip = c;
        }
    }
    return out;
}

}  // namespace nr
