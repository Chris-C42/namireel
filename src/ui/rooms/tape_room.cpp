// SPDX-License-Identifier: GPL-3.0-or-later
// The TAPE room's parameters, selection, and edits. Its picture is in tape_draw.cpp.
#include "ui/rooms/tape_room.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "ui/kit/draw.h"
#include "ui/rooms/desk.h"
#include "ui/rooms/edits.h"
#include "ui/rooms/toy_tape.h"

namespace nr {

namespace {

constexpr int kLoopBars[6] = {1, 2, 4, 8, 16, 32};
constexpr int kLoopChoices = 6;
constexpr double kDefaultTempo = 100.0;
constexpr float kTempoRate = 0.3f;   // full stick: 0.3 / 1.2 of the 40..240 range a second (50 BPM)
constexpr float kRateCatch = 0.03f;  // the tape speed snaps to 1.00 within this much of it

bool hasLoopRange(const Arrangement& a) { return a.loopOut > a.loopIn; }

int nearestLoopChoice(int bars) {
    int best = 0;
    for (int i = 1; i < kLoopChoices; ++i)
        if (std::abs(kLoopBars[i] - bars) < std::abs(kLoopBars[best] - bars)) best = i;
    return best;
}

int zoomChoice(int bars) {
    int best = 0;
    for (int i = 1; i < kZoomChoices; ++i)
        if (std::abs(kZoomBars[i] - bars) < std::abs(kZoomBars[best] - bars)) best = i;
    return best;
}

int tapeBars(const Studio& s) { return int(tapeLengthTicks(s.arr()) / s.ticksPerBar()); }

bool running(const Studio& s) { return s.transport || s.live.playing || s.live.counting; }

bool isDpad(Btn b) { return b == Btn::Up || b == Btn::Down || b == Btn::Left || b == Btn::Right; }

// "bar", "beat", or the note value of a grid step ("1/8").
std::string gridStepName(const Studio& s, int64_t ticks) {
    const Arrangement& a = s.arr();
    const int64_t beat = int64_t(kPPQ) * 4 / (a.sigDen > 0 ? a.sigDen : 4);
    if (ticks == s.ticksPerBar()) return "bar";
    if (ticks == beat) return "beat";
    char buf[24];
    std::snprintf(buf, sizeof buf, "1/%d", int(int64_t(kPPQ) * 4 / (ticks > 0 ? ticks : 1)));
    return buf;
}

// "2 bars", "1 bar", or for a stretch that is not whole bars "2.5 bars".
std::string barsText(const Studio& s, int64_t ticks) {
    const int64_t bar = s.ticksPerBar();
    char buf[32];
    if (ticks % bar == 0) std::snprintf(buf, sizeof buf, "%d %s", int(ticks / bar), ticks == bar ? "bar" : "bars");
    else std::snprintf(buf, sizeof buf, "%.1f bars", double(ticks) / double(bar));
    return buf;
}

TapeRange pointRange(const TapePoint& p) {
    TapeRange r;
    r.tickStart = r.tickEnd = p.tick;
    r.frameStart = r.frameEnd = p.frame;
    return r;
}

}  // namespace

// ---- the parameter band ----

int TapeRoom::Pages::loopChoice(const Studio& s) const {
    const Arrangement& a = s.arr();
    if (!hasLoopRange(a)) return defaultChoice_;
    const int64_t bar = s.ticksPerBar();
    return nearestLoopChoice(int((a.loopOut - a.loopIn + bar / 2) / bar));
}

int TapeRoom::Pages::loopBars(const Studio& s) const { return kLoopBars[loopChoice(s)]; }

CellInfo TapeRoom::Pages::cell(const Studio& s, int, int row, int hue) const {
    if (row == 1 && room_.clipRowShows(s)) return room_.clipRow_.cell(s, room_.clipsMeant(s), hue);
    if (row == 0 && room_.onLane_ && (hue == 1 || hue == 2)) return room_.laneCell(s, hue);
    CellInfo c;
    if (row == 0) {
        static const char* const kNames[4] = {"position", "loop", "speed", "click"};
        c.name = kNames[hue & 3];
        if (hue == 1) c.steps = kLoopChoices;
        if (hue == 2) c.bipolar = true;
    } else if (hue == 0) {
        c.name = "tempo";
    } else if (hue == 1) {
        c.name = "loop start";
        c.steps = tapeBars(s) > 1 ? tapeBars(s) : 2;
    } else if (hue == 2) {
        c.name = "zoom";
        c.steps = kZoomChoices;
    } else {
        c.name = "snap";
        c.steps = 2;
    }
    return c;
}

float TapeRoom::Pages::norm(const Studio& s, int, int row, int hue) const {
    if (row == 1 && room_.clipRowShows(s)) return room_.clipRow_.norm(s, room_.clipsMeant(s), hue);
    if (row == 0 && room_.onLane_ && (hue == 1 || hue == 2)) return room_.laneNorm(s, hue);
    const Arrangement& a = s.arr();
    const Project& p = s.doc.project();
    if (row == 0) {
        switch (hue) {
        case 0: return float(s.tapePos() / double(kTapeFrames));
        case 1: return float(loopChoice(s)) / float(kLoopChoices - 1);
        case 2: return (p.tapeRate - kMinTapeRate) / (kMaxTapeRate - kMinTapeRate);
        default: return p.metronome;
        }
    }
    if (hue == 0) return float(((tempoPending_ ? pendingBpm_ : a.bpm) - kMinBpm) / (kMaxBpm - kMinBpm));
    if (hue == 1 && hasLoopRange(a)) {
        const int bars = tapeBars(s);
        return bars > 1 ? float(a.loopIn / s.ticksPerBar()) / float(bars - 1) : 0.f;
    }
    if (hue == 2) return float(zoomChoice(s.zoomBars)) / float(kZoomChoices - 1);
    if (hue == 3) return s.prefs.tapeSnapFree ? 1.f : 0.f;
    return 0.f;
}

std::string TapeRoom::Pages::text(const Studio& s, int, int row, int hue) const {
    if (row == 1 && room_.clipRowShows(s)) return room_.clipRow_.text(s, room_.clipsMeant(s), hue);
    if (row == 0 && room_.onLane_ && (hue == 1 || hue == 2)) return room_.laneText(s, hue);
    const Arrangement& a = s.arr();
    const Project& p = s.doc.project();
    char buf[48];
    if (row == 0) {
        switch (hue) {
        case 0: return playheadText(s);
        case 1:
            // A loop set from a selection can be any length; say what it really is.
            if (hasLoopRange(a)) return barsText(s, a.loopOut - a.loopIn);
            return barsText(s, int64_t(loopBars(s)) * s.ticksPerBar());
        case 2: std::snprintf(buf, sizeof buf, "%.2f x", double(p.tapeRate)); return buf;
        default:
            if (p.metronome <= 0.f) return "off";
            std::snprintf(buf, sizeof buf, "%d %%", int(p.metronome * 100.f + 0.5f));
            return buf;
        }
    }
    if (hue == 0) {
        std::snprintf(buf, sizeof buf, "%.0f bpm", tempoPending_ ? pendingBpm_ : a.bpm);
        return buf;
    }
    if (hue == 1) {
        if (!hasLoopRange(a)) return "none";
        std::snprintf(buf, sizeof buf, "%d bar", int(a.loopIn / s.ticksPerBar()) + 1);
        return buf;
    }
    if (hue == 2) {
        std::snprintf(buf, sizeof buf, "%d %s", s.zoomBars, s.zoomBars == 1 ? "bar" : "bars");
        return buf;
    }
    // Snap: the step the zoom gives, by name, or "free".
    return s.prefs.tapeSnapFree ? "free" : gridStepName(s, TapeRoom::gridTicks(s));
}

bool TapeRoom::Pages::setLoopBars(Studio& s, int choice) {
    choice = clamp(choice, 0, kLoopChoices - 1);
    const Arrangement& a = s.arr();
    if (!hasLoopRange(a)) {
        if (choice == defaultChoice_) return false;
        defaultChoice_ = choice;
        return true;
    }
    const int64_t len = int64_t(kLoopBars[choice]) * s.ticksPerBar();
    return s.commit("loop length", setLoop(a, a.loop, a.loopIn, a.loopIn + len));
}

bool TapeRoom::Pages::moveLoop(Studio& s, int64_t toBar) {
    const Arrangement& a = s.arr();
    if (!hasLoopRange(a)) return false;
    const int64_t bar = s.ticksPerBar();
    const int64_t len = a.loopOut - a.loopIn;
    const int64_t maxIn = tapeLengthTicks(a) - len;
    int64_t in = clamp<int64_t>(toBar * bar, 0, maxIn > 0 ? maxIn : 0);
    in -= in % bar;
    if (in == a.loopIn) return false;
    return s.commit("loop start", setLoop(a, a.loop, in, in + len));
}

bool TapeRoom::Pages::setRate(Studio& s, float raw) {
    rawRate_ = clamp(raw, kMinTapeRate, kMaxTapeRate);
    // Normal speed catches: with no reset on a button here, it has to be easy to come back to.
    const float rate = std::fabs(rawRate_ - 1.f) < kRateCatch ? 1.f : rawRate_;
    const float before = s.doc.project().tapeRate;
    s.doc.setTapeRate(rate);
    return s.doc.project().tapeRate != before;
}

bool TapeRoom::Pages::commitTempo(Studio& s, double bpm) {
    bpm = clamp(std::floor(bpm + 0.5), kMinBpm, kMaxBpm);
    const Arrangement& a = s.arr();
    if (bpm == a.bpm) return false;
    return s.commit("tempo", setTempo(a, bpm));
}

// The view, not the tape: no undo step. The app remembers it between sessions.
bool TapeRoom::Pages::setZoom(Studio& s, int choice) {
    const int bars = kZoomBars[clamp(choice, 0, kZoomChoices - 1)];
    if (bars == s.zoomBars) return false;
    s.zoomBars = bars;
    s.host.prefsChanged();
    return true;
}

bool TapeRoom::Pages::nudge(Studio& s, int, int row, int hue, float delta) {
    if (row == 1 && room_.clipRowShows(s)) return false;
    const Project& p = s.doc.project();
    if (row == 0) {
        switch (hue) {
        case 0: return scrubPlayhead(s, delta);
        case 2:
            if (std::fabs(rawRate_ - p.tapeRate) > kRateCatch + 0.001f) rawRate_ = p.tapeRate;   // changed elsewhere
            return setRate(s, rawRate_ + delta * (kMaxTapeRate - kMinTapeRate));
        case 3: {
            const float before = p.metronome;
            s.doc.setMetronome(clamp(before + delta, 0.f, 1.f));
            return s.doc.project().metronome != before;
        }
        default: return false;
        }
    }
    if (hue == 0) {
        if (s.tapeLocked) return false;
        if (!tempoPending_) {
            tempoPending_ = true;
            pendingBpm_ = s.arr().bpm;
        }
        pendingBpm_ = clamp(pendingBpm_ + double(delta * kTempoRate) * (kMaxBpm - kMinBpm), kMinBpm, kMaxBpm);
        return true;
    }
    return false;
}

bool TapeRoom::Pages::step(Studio& s, int, int row, int hue, int steps) {
    if (row == 1 && room_.clipRowShows(s)) return room_.clipRow_.step(s, room_.clipsMeant(s), hue, steps);
    if (row == 0 && room_.onLane_ && (hue == 1 || hue == 2)) return room_.laneStep(s, hue, steps);
    const Project& p = s.doc.project();
    const Arrangement& a = s.arr();
    if (row == 0) {
        switch (hue) {
        case 0: return nr::stepPlayhead(s, steps);
        case 1: return setLoopBars(s, loopChoice(s) + steps);
        case 2:
            rawRate_ = p.tapeRate;
            return setRate(s, rawRate_ + 0.005f * float(steps) * (kMaxTapeRate - kMinTapeRate));
        default: {
            const float before = p.metronome;
            s.doc.setMetronome(clamp(before + 0.005f * float(steps), 0.f, 1.f));
            return s.doc.project().metronome != before;
        }
        }
    }
    if (hue == 0) {
        tempoPending_ = false;
        return commitTempo(s, std::floor(a.bpm + 0.5) + double(steps));
    }
    if (hue == 1) return moveLoop(s, a.loopIn / s.ticksPerBar() + steps);
    if (hue == 2) return setZoom(s, zoomChoice(s.zoomBars) + steps);
    if (hue == 3) {
        // The player's, like the zoom: kept for the next session, never an undo step.
        const bool free = steps > 0;
        if (s.prefs.tapeSnapFree == free) return false;
        s.prefs.tapeSnapFree = free;
        s.host.prefsChanged();
        return true;
    }
    return false;
}

bool TapeRoom::Pages::reset(Studio& s, int, int row, int hue) {
    if (row == 0) {
        switch (hue) {
        case 0:
            if (s.tapePos() == 0.0) return false;
            s.locate(0);
            return true;
        case 1: return setLoopBars(s, 1);
        case 2: return setRate(s, 1.f);
        default: {
            const float before = s.doc.project().metronome;
            s.doc.setMetronome(0.f);
            return before != 0.f;
        }
        }
    }
    if (hue == 0) {
        tempoPending_ = false;
        return commitTempo(s, kDefaultTempo);
    }
    if (hue == 1) return moveLoop(s, 0);
    if (hue == 2) return setZoom(s, zoomChoice(kDefaultZoomBars));
    return false;
}

void TapeRoom::Pages::released(Studio& s, int, int row, int hue) {
    room_.clipRow_.released();
    room_.laneRun_.end();
    if (row == 0 && hue == 0) endScrub(s);
    if (row == 1 && hue == 0 && tempoPending_) {
        tempoPending_ = false;
        commitTempo(s, pendingBpm_);
    }
}

// ---- measures ----

TapeRoom::TapeRoom() : pages_(*this) {}

int64_t TapeRoom::gridTicks(const Studio& s) {
    const Arrangement& a = s.arr();
    const int64_t beat = int64_t(kPPQ) * 4 / (a.sigDen > 0 ? a.sigDen : 4);
    const int bars = s.zoomBars > 0 ? s.zoomBars : kDefaultZoomBars;
    if (bars >= 8) return s.ticksPerBar();
    if (bars == 4) return beat;
    // Closer in, halves and quarters of a beat, as long as the beat divides.
    if (bars == 2) return beat % 2 == 0 ? beat / 2 : beat;
    return beat % 4 == 0 ? beat / 4 : beat;
}

TapePoint TapeRoom::playhead(const Studio& s) {
    TapePoint p;
    p.frame = clamp<int64_t>(int64_t(std::llround(s.tapePos())), 0, kTapeFrames);
    // To the nearest tick, not the one before: a playhead put on a bar line stands a fraction
    // of a tick either side of it once it is counted in frames.
    p.tick = clamp<int64_t>(framesToTicks(p.frame, s.arr().bpm), 0, tapeLengthTicks(s.arr()));
    return p;
}

TapePoint TapeRoom::edge(const Studio& s) const {
    TapePoint p = playhead(s);
    if (s.prefs.tapeSnapFree) return p;
    const int64_t g = gridTicks(s);
    p.tick = clamp<int64_t>(((p.tick + g / 2) / g) * g, 0, tapeLengthTicks(s.arr()));
    p.frame = s.frameAtTick(p.tick);
    return p;
}

int64_t TapeRoom::markerSlack(const Studio& s) const {
    // About six pixels of tape at the zoom: what looks like "on the marker".
    const int bars = s.zoomBars > 0 ? s.zoomBars : kDefaultZoomBars;
    return int64_t(bars) * s.ticksPerBar() * 6 / 932;
}

PieceHit TapeRoom::pieceMeant(const Studio& s) const {
    const Arrangement& a = s.arr();
    if (holdButton_ != Btn::Count && meant_) {
        // Still on the tape, and still on its track: as it is now.
        if (meant_.kind == PieceKind::Clip) {
            const ClipHit hit = clipById(a, meant_.id);
            if (hit && hit.track == meant_.track) {
                PieceHit out = meant_;
                out.range = rangeFromTicks(a, hit.clip->start, hit.clip->start + hit.clip->length);
                return out;
            }
        } else {
            const RegionHit hit = regionById(a, meant_.id);
            if (hit && hit.track == meant_.track) {
                PieceHit out = meant_;
                out.range = rangeFromFrames(a, hit.region->start, hit.region->start + hit.region->length);
                return out;
            }
        }
        return PieceHit();   // it has gone meanwhile: nothing is meant
    }
    const TapePoint at = playhead(s);
    return pieceAt(a, s.focus(), at.tick, at.frame);
}

// ---- the selection ----

void TapeRoom::stretch(Studio& s) {
    const Arrangement& a = s.arr();
    const TapePoint head = edge(s);
    const int track = row(s);   // the chord lane is row -1
    lastEdge_ = head;
    lastFocus_ = track;

    TapeSelection sel;
    sel.chords = std::min(anchorTrack_, track) < 0;
    sel.trackFrom = std::max(0, std::min(anchorTrack_, track));
    sel.trackTo = std::max(anchorTrack_, track);   // -1, before the first, with the lane alone
    if (head.frame != anchor_.frame || head.tick != anchor_.tick) {
        // On the grid the ticks are exact; free, the frames are.
        sel.range = s.prefs.tapeSnapFree ? rangeFromFrames(a, anchor_.frame, head.frame)
                                         : rangeFromTicks(a, anchor_.tick, head.tick);
        sel.on = sel.range.frameEnd > sel.range.frameStart;
    } else if (track != anchorTrack_) {
        // Over tracks only: the span of the piece it started on, or failing that one grid step.
        const PieceHit piece = pieceAt(a, anchorTrack_, anchor_.tick, anchor_.frame);
        const ChordEvent* under = anchorTrack_ < 0 ? chordEventAt(a, anchor_.tick) : nullptr;
        if (piece) {
            sel.range = piece.range;
        } else if (under) {
            sel.range = rangeFromTicks(a, under->start, under->start + under->length);
        } else {
            const int64_t g = gridTicks(s);
            const int64_t from = anchor_.tick - anchor_.tick % g;
            sel.range = rangeFromTicks(a, from, from + g);
        }
        sel.on = sel.range.frameEnd > sel.range.frameStart;
    }
    if (sel.on || track != anchorTrack_ || head.frame != anchor_.frame) selectMoved_ = true;
    s.tapeSel = sel;
}

void TapeRoom::letSelectionGo(Studio& s) { s.tapeSel = TapeSelection(); }

void TapeRoom::watchTape(Studio& s) {
    if (s.tapeSerial != seenTape_) {
        seenTape_ = s.tapeSerial;
        seenBpm_ = s.arr().bpm;
        letSelectionGo(s);
        hold_.cancel();
        onLane_ = false;
        pick_ = 0;
        laneRun_.end();
        // What was copied comes along to the next tape, as in NOTES, but only the notes: audio
        // belongs to the takes of the tape it was recorded on.
        for (Clipboard& lane : clipboard_.lanes) {
            lane.regions.clear();
            lane.kinds &= ~unsigned(kRangeRegions);
        }
        return;
    }
    if (s.arr().bpm != seenBpm_) {
        // The tempo moved the bars under the selection: it keeps its bars.
        seenBpm_ = s.arr().bpm;
        if (s.tapeSel.on) {
            s.tapeSel.range = rangeFromTicks(s.arr(), s.tapeSel.range.tickStart, s.tapeSel.range.tickEnd);
            if (s.tapeSel.range.frameEnd <= s.tapeSel.range.frameStart) letSelectionGo(s);
        }
    }
}

// ---- moves ----

void TapeRoom::stepPlayhead(Studio& s, int dir) {
    const int64_t g = gridTicks(s);
    const int64_t tick = playhead(s).tick;
    const int64_t base = tick - tick % g;
    int64_t to;
    if (dir > 0) to = base + g;
    // Just past a line (as a running tape is, the moment after it) counts as being on it.
    else to = tick - base <= g / 16 ? base - g : base;
    to = clamp<int64_t>(to, 0, tapeLengthTicks(s.arr()));
    s.locate(s.frameAtTick(to));
}

void TapeRoom::jumpMarker(Studio& s, int dir) {
    const Arrangement& a = s.arr();
    const int64_t tick = playhead(s).tick;
    if (dir < 0) {
        // A running tape is past a marker the moment it reaches it: give it a little room.
        const int64_t from = running(s) ? tick - s.ticksPerBar() / 8 : tick;
        const int64_t m = markerBefore(a, from);
        if (m < 0 && tick == 0) {
            s.say("the start of the tape");
            return;
        }
        s.locate(s.frameAtTick(m < 0 ? 0 : m));   // before the first marker lies the start of the tape
        return;
    }
    const int64_t m = markerAfter(a, tick);
    if (m < 0) {
        s.say(a.markers.empty() ? "no markers yet" : "no marker after this");
        return;
    }
    s.locate(s.frameAtTick(m));
}

// ---- edits ----

void TapeRoom::toggleLoop(Studio& s) {
    const Arrangement& a = s.arr();
    if (s.tapeSel.on) {
        // The selection becomes the loop; pressed again on the same stretch, the loop goes off.
        const TapeRange& r = s.tapeSel.range;
        if (a.loop && a.loopIn == r.tickStart && a.loopOut == r.tickEnd) {
            if (s.commit("loop off", setLoop(a, false, a.loopIn, a.loopOut))) s.say("loop off");
        } else if (s.commit("loop selection", setLoop(a, true, r.tickStart, r.tickEnd))) {
            s.say("loop on: " + barsText(s, r.tickEnd - r.tickStart));
        }
        return;
    }
    if (a.loop) {
        if (s.commit("loop off", setLoop(a, false, a.loopIn, a.loopOut))) s.say("loop off");
        return;
    }
    const int64_t in = s.barStart(playhead(s).tick);
    const int64_t len = int64_t(pages_.loopBars(s)) * s.ticksPerBar();
    if (s.commit("loop on", setLoop(a, true, in, in + len))) s.say("loop on: " + barsText(s, len));
}

// Y, and the tap of B. Nothing on the tape changes, so it works while the tape is locked.
bool TapeRoom::copy(Studio& s, bool announce) {
    const Arrangement& a = s.arr();
    TapeClipboard cb;
    ChordClipboard chords = chordsMeant(s);
    const char* what = "selection";
    if (s.tapeSel.on) {
        if (s.tapeSel.tracks()) cb = copyTracks(a, s.tapeSel.trackFrom, s.tapeSel.trackTo, s.tapeSel.range);
        if (cb.empty() && chords.empty()) {
            if (announce) s.say("nothing in the selection");
            return false;
        }
        if (cb.empty()) cb.clear();
    } else if (onLane_) {
        if (chords.empty()) {
            if (announce) s.say("no chord here to copy");
            return false;
        }
        what = "chord";
    } else {
        const PieceHit piece = pieceMeant(s);
        if (!piece) {
            if (announce) s.say("nothing here to copy");
            return false;
        }
        cb.lanes.push_back(copyPiece(a, piece));
        what = piece.kind == PieceKind::Clip ? "clip" : "region";
    }
    clipboard_ = std::move(cb);
    chordHand_ = std::move(chords);
    if (announce) s.say(std::string("copy ") + what);
    return true;
}

// B held: what a copy takes, taken off the tape as well. There is no other erase: a lift that
// is never dropped is one.
void TapeRoom::lift(Studio& s) {
    if (s.refusedWhileLocked()) return;
    const Arrangement& a = s.arr();
    if (s.tapeSel.on) {
        if (!copy(s, false)) {
            s.say("nothing in the selection");
            return;
        }
        const TapeSelection sel = s.tapeSel;
        ArrangementPtr next = s.doc.project().arrangement;
        if (sel.tracks()) next = eraseTracks(*next, sel.trackFrom, sel.trackTo, sel.range, s.doc);
        if (sel.chords) next = eraseChordRange(*next, sel.range.tickStart, sel.range.tickEnd);
        if (s.commit("lift selection", next)) {
            s.say("lift selection");
            letSelectionGo(s);   // what it held is in hand now
        }
        return;
    }
    if (onLane_) {
        liftChord(s);
        return;
    }
    const PieceHit piece = pieceMeant(s);
    if (!piece || !copy(s, false)) {
        s.say("nothing here to lift");
        return;
    }
    const char* label = piece.kind == PieceKind::Clip ? "lift clip" : "lift region";
    if (s.commit(label, removePiece(a, piece))) s.say(label);
}

// Select + Y. A tap lands only on free tape; held, it replaces what is in the way.
void TapeRoom::drop(Studio& s, bool over) {
    if (clipboard_.empty() && chordHand_.empty()) {
        s.say("nothing copied yet");
        return;
    }
    if (chordHand_.empty() && onLane_) {
        s.say("what is in hand goes on a track");
        return;
    }
    if (s.refusedWhileLocked()) return;
    const Arrangement& a = s.arr();
    const TapePoint p = playhead(s);
    const TapeRange at = pointRange(p);
    const int track = s.focus();
    const bool free = dropLandsFree(a, track, at, clipboard_) && chordsLandFree(a, p.tick, chordHand_);
    if (!free && !over) {
        s.say("in the way: hold to drop over it");
        return;
    }
    const ArrangementPtr tracks = dropTracks(a, track, at, clipboard_, s.doc);
    if (!s.commit(free ? "drop" : "drop over", dropChords(*tracks, p.tick, chordHand_))) {
        s.say("no room to drop here");
        return;
    }
    const int lanes = int(clipboard_.lanes.size());
    if (track + lanes > kTracks) {
        char buf[48];
        std::snprintf(buf, sizeof buf, "drop: %d of %d tracks fit", kTracks - track, lanes);
        s.say(buf);
    } else {
        s.say(free ? "drop" : "drop over");
    }
    // The playhead goes to the end of what was dropped, so drops follow one another.
    if (!running(s)) {
        const int64_t ticks = std::max(clipboard_.ticks(), chordHand_.ticks);
        const int64_t to = ticks > 0 ? s.frameAtTick(p.tick + ticks) : p.frame + clipboard_.frames();
        s.locate(std::min(to, kTapeFrames));
        // Select is still down: the move was the drop's, not a stretch of the selection.
        if (selectHeld_) anchor_ = lastEdge_ = edge(s);
    }
}

void TapeRoom::split(Studio& s) {
    if (s.refusedWhileLocked()) return;
    const Arrangement& a = s.arr();
    if (s.tapeSel.on) {
        ArrangementPtr next = s.doc.project().arrangement;
        for (int t = s.tapeSel.trackFrom; t <= s.tapeSel.trackTo; ++t)
            next = splitAtEdges(*next, t, s.tapeSel.range, kRangeBoth, s.doc);
        if (s.tapeSel.chords) next = splitLane(*splitLane(*next, s.tapeSel.range.tickStart), s.tapeSel.range.tickEnd);
        if (s.commit("split", next)) s.say("split at the edges");
        else s.say("nothing to cut at the edges");
        return;
    }
    const TapePoint at = playhead(s);
    if (onLane_) {
        if (laneIndex(s) < 0) s.say("no chord here to split");
        else if (s.commit("split chord", splitLane(a, at.tick))) s.say("split chord");
        else s.say("already cut here");
        return;
    }
    const PieceHit piece = pieceAt(a, s.focus(), at.tick, at.frame);
    if (!piece) {
        s.say("nothing here to split");
        return;
    }
    if (s.commit("split", splitPiece(a, piece, at.tick, at.frame, s.doc))) s.say("split");
    else s.say("already cut here");
}

void TapeRoom::join(Studio& s) {
    if (s.refusedWhileLocked()) return;
    if (onLane_ && !s.tapeSel.on) {
        s.say("chords join by their length: white");
        return;
    }
    const Arrangement& a = s.arr();
    JoinCount total;
    ArrangementPtr next = s.doc.project().arrangement;
    if (s.tapeSel.on) {
        for (int t = s.tapeSel.trackFrom; t <= s.tapeSel.trackTo; ++t) {
            JoinCount n;
            next = joinInRange(*next, t, s.tapeSel.range, kRangeBoth, &n);
            total.joined += n.joined;
            total.refused += n.refused;
        }
    } else {
        const TapePoint at = playhead(s);
        next = joinAt(a, s.focus(), at.tick, at.frame, &total);
    }
    if (total.joined > 0 && s.commit("join", next)) s.say("join");
    else if (total.refused > 0) s.say("two recordings: bounce to make one");
    else if (!toysMeant(s).empty()) s.say("a toy joins its own pieces only");
    else s.say("nothing to join here");
}

void TapeRoom::print(Studio& s) {
    const PieceHit piece = pieceMeant(s);
    if (piece.kind == PieceKind::Clip) s.host.printClip(piece.id);
    else s.say("no clip here to print");
}

// Select + X held: what is heard in the selection (or, with none, under the loop) on the other
// tracks becomes audio on this one.
void TapeRoom::bounce(Studio& s) {
    const Arrangement& a = s.arr();
    int64_t from = 0, to = 0;
    if (s.tapeSel.on) {
        from = s.tapeSel.range.frameStart;
        to = s.tapeSel.range.frameEnd;
    } else if (a.loop && hasLoopRange(a)) {
        from = s.frameAtTick(a.loopIn);
        to = s.frameAtTick(a.loopOut);
    } else {
        s.say("select or loop what to bounce");
        return;
    }
    s.host.bounce(s.focus(), from, to);
}

// Select + B: what is heard in the selection, on the tracks it covers, becomes a new sample for
// the samplers. It renders in the background; the keyboard names it meanwhile.
void TapeRoom::sample(Studio& s) {
    if (!s.tapeSel.on) {
        s.say("select what to sample");
        return;
    }
    const TapeSelection& sel = s.tapeSel;
    if (!sel.tracks()) {
        s.say("select tracks to sample");
        return;
    }
    const std::string name = s.host.sampleTape(sel.trackFrom, sel.trackTo, sel.range.frameStart, sel.range.frameEnd);
    if (name.empty()) return;   // the host said why
    offered_ = name;
    naming_.open("name the sample", name);
}

// While the keyboard is up it has every button that reaches the room. R1 keeps the sample under
// the name typed (a name that is taken is refused, and the keyboard stays); L1 lets it go.
bool TapeRoom::namingButton(Studio& s, const BtnEvent& e) {
    switch (naming_.button(e.button, e.down, s.time)) {
    case kit::Keyboard::Result::Done:
        if (s.host.keepSample(naming_.text())) naming_.close();
        break;
    case kit::Keyboard::Result::Cancelled:
        s.host.dropSample();
        naming_.close();
        break;
    default: break;
    }
    return true;
}

void TapeRoom::addMarkerHere(Studio& s) {
    if (s.refusedWhileLocked()) return;
    const Arrangement& a = s.arr();
    const int64_t tick = playhead(s).tick;
    if (markerNear(a, tick, markerSlack(s)) >= 0) {
        s.say("a marker is here: hold to delete");
        return;
    }
    if (!s.commit("marker", addMarker(a, tick))) return;
    char buf[32];
    std::snprintf(buf, sizeof buf, "marker %d", markerNear(s.arr(), tick) + 1);
    s.say(buf);
}

void TapeRoom::deleteMarkerHere(Studio& s) {
    if (s.refusedWhileLocked()) return;
    const Arrangement& a = s.arr();
    const int at = markerNear(a, playhead(s).tick, markerSlack(s));
    if (at < 0) {
        s.say("no marker here");
        return;
    }
    if (s.commit("delete marker", removeMarker(a, a.markers[size_t(at)]))) s.say("delete marker");
}

// ---- toys ----

// A toy keeps every other edit of this room; these are the three that are its own. Without a toy
// under the playhead or in the selection the buttons do under R2 what they do without it.
bool TapeRoom::toyButton(Studio& s, const BtnEvent& e) {
    if (!e.down || !s.altRow || s.isHeld(Btn::Select)) return false;
    if (onLane_ && !s.tapeSel.on) return false;   // on the chord lane the buttons are the lane's
    if (e.button != Btn::A && e.button != Btn::X && e.button != Btn::Y) return false;
    std::vector<uint32_t> toys = toysMeant(s);
    if (toys.empty()) return false;
    if (e.button == Btn::A) {
        rerollToys(s, toys);
    } else if (e.button == Btn::X) {
        varyToys(s, toys);
    } else if (!s.refusedWhileLocked()) {
        meantToys_ = std::move(toys);
        meant_ = PieceHit();
        holdButton_ = Btn::Y;
        tapOnly_ = kNone;
        hold_.begin(kToyNotes, s.time);
    }
    return true;
}

// ---- holds ----

const char* TapeRoom::holdLabel(int what) const {
    switch (what) {
    case kLift: return "lift";
    case kPrint: return "print";
    case kBounce: return "bounce";
    case kMarker: return "delete marker";
    case kDrop: return "drop over";
    case kToyNotes: return "to notes";
    case kPlace: return "place over";
    default: return "";
    }
}

void TapeRoom::fire(Studio& s, int what) {
    switch (what) {
    case kLift: lift(s); break;
    case kPrint: print(s); break;
    case kBounce: bounce(s); break;
    case kMarker: deleteMarkerHere(s); break;
    case kDrop: drop(s, true); break;
    case kToyNotes: toysToNotes(s, meantToys_); break;
    case kPlace: placeChord(s, true); break;
    default: break;
    }
}

// ---- buttons, EDIT ----

void TapeRoom::enter(Studio& s) {
    hold_.cancel();
    holdButton_ = Btn::Count;
    tapOnly_ = kNone;
    selectHeld_ = false;
    ownFocusChange_ = false;
    onLane_ = false;
    watchTape(s);
}

bool TapeRoom::button(Studio& s, const BtnEvent& e) {
    if (naming_.isOpen()) return namingButton(s, e);
    const Btn b = e.button;
    // With Select held the buttons have their second meanings, and using one means the
    // Select press was not a tap.
    const bool select = s.isHeld(Btn::Select) && b != Btn::Select;
    if (select && e.down && !isDpad(b)) selectUsed_ = true;

    // One thing at a time: another button pressed during a hold calls the hold off. Letting go
    // of Select does not: what the button means was settled when it went down, and the two
    // come up in either order.
    if (e.down && holdButton_ != Btn::Count && b != holdButton_) {
        hold_.cancel();
        holdButton_ = Btn::Count;
        tapOnly_ = kNone;
    }

    // The release of a button that began a hold, or stood to: the tap, unless the hold has
    // already done its work.
    if (!e.down && b == holdButton_) {
        const int tapped = tapOnly_ != kNone ? tapOnly_ : hold_.release();
        hold_.cancel();
        tapOnly_ = kNone;
        switch (tapped) {
        case kLift: copy(s, true); break;   // the piece the press meant (pieceMeant)
        case kPrint: split(s); break;
        case kBounce: join(s); break;
        case kMarker: addMarkerHere(s); break;
        case kDrop: drop(s, false); break;
        case kToyNotes: s.say("hold to turn the toy into notes"); break;
        case kPlace: placeChord(s, false); break;
        default: break;
        }
        holdButton_ = Btn::Count;
        return true;
    }

    if (toyButton(s, e)) return true;

    // Begins the hold for `what` when holding would do something; otherwise the button still
    // waits for its release, and that is the tap.
    auto begin = [&](int what, bool canFire) {
        // The piece under the playhead now is the one this press means, to its end.
        const TapePoint at = playhead(s);
        meant_ = s.tapeSel.on || onLane_ ? PieceHit() : pieceAt(s.arr(), s.focus(), at.tick, at.frame);
        meantChord_ = onLane_ && !s.tapeSel.on ? at.tick : -1;
        holdButton_ = b;
        tapOnly_ = canFire ? int(kNone) : what;
        if (canFire) hold_.begin(what, s.time);
        else hold_.cancel();
    };

    const Arrangement& a = s.arr();
    switch (b) {
    case Btn::Select:
        if (e.down) {
            selectHeld_ = true;
            selectMoved_ = selectUsed_ = false;
            selectAt_ = e.time;
            anchor_ = lastEdge_ = edge(s);
            anchorTrack_ = lastFocus_ = row(s);
            if (s.isHeld(Btn::R2)) selectUsed_ = true;   // the clips' settings, not a tap
        } else {
            // A tap, with nothing done under it, lets the selection go.
            if (selectHeld_ && !selectMoved_ && !selectUsed_ && e.time - selectAt_ < Desk::kTapSeconds) letSelectionGo(s);
            selectHeld_ = false;
        }
        return true;
    case Btn::Left:
    case Btn::Right:
        if (e.down) {
            stepPlayhead(s, b == Btn::Left ? -1 : 1);
            if (selectHeld_) stretch(s);
        }
        return true;
    case Btn::Up:
    case Btn::Down:
        if (e.down && (onLane_ || (b == Btn::Up && s.focus() == 0))) {
            // Above the first track is the chord lane. The focus stays where it is.
            onLane_ = b == Btn::Up;
            laneRun_.end();
            if (selectHeld_) stretch(s);
        } else if (e.down) {
            const int before = s.focus();
            s.doc.setFocusTrack(before + (b == Btn::Up ? -1 : 1));
            // The Desk tells every room to let go when the focus changes; this change is the
            // room's own, and a selection being stretched over tracks must outlive it.
            if (s.focus() != before) ownFocusChange_ = true;
            if (selectHeld_) stretch(s);
        }
        return true;
    case Btn::L1:
    case Btn::R1:
        if (e.down) {
            const int dir = b == Btn::L1 ? -1 : 1;
            if (select) {
                jumpMarker(s, dir);   // a jump, not a stretch: the selection starts from there
                anchor_ = lastEdge_ = edge(s);
            } else {
                playheadToBar(s, dir);
            }
        }
        return true;
    case Btn::A:
        if (!e.down) return true;
        if (select) {
            begin(kMarker, markerNear(a, playhead(s).tick, markerSlack(s)) >= 0);
        } else if (onLane_) {
            if (s.tapeSel.on) begin(kPlace, laneBlocked(s));
            else if (laneIndex(s) >= 0) openClock(s);
            else placeChord(s, false);
        } else {
            toggleLoop(s);
        }
        return true;
    case Btn::B:
        if (!e.down) return true;
        if (select) {
            sample(s);
            return true;
        }
        {
            const TapePoint at = playhead(s);
            const bool here = onLane_ ? laneIndex(s) >= 0 : bool(pieceAt(a, s.focus(), at.tick, at.frame));
            begin(kLift, s.tapeSel.on || here);
        }
        return true;
    case Btn::X:
        if (!e.down) return true;
        if (select) begin(kBounce, !onLane_ && (s.tapeSel.on || (a.loop && hasLoopRange(a))));
        else begin(kPrint, !onLane_ && bool(clipAt(a, s.focus(), playhead(s).tick)));
        return true;
    case Btn::Y:
        if (!e.down) return true;
        if (select) {
            // The ring only where a drop would cover something: on free tape the tap does it.
            const bool blocked =
                (!clipboard_.empty() && !dropLandsFree(a, s.focus(), pointRange(playhead(s)), clipboard_)) ||
                !chordsLandFree(a, playhead(s).tick, chordHand_);
            begin(kDrop, blocked);
        } else {
            copy(s, true);
        }
        return true;
    case Btn::L3:
    case Btn::R3:
        if (e.down) stickReset(s, b == Btn::L3, select);
        return true;
    default: return false;
    }
}

// The stick clicks put a value of their own stick back: the left stick's click the playhead
// (to the start of the tape) and, with Select, the loop length; the right stick's click the
// tape speed (to 1.00) and, with Select, the click level (off). They change what the stick and
// the colour reset already change, with the same undo: a loop length is a step, the rest are
// not. Nothing is lost, so no hold.
void TapeRoom::stickReset(Studio& s, bool left, bool select) {
    const Project& p = s.doc.project();
    if (left && !select) {
        if (pages_.reset(s, 0, 0, 0)) s.say("the start of the tape");
        else s.say("already at the start");
    } else if (!left && !select) {
        if (pages_.reset(s, 0, 0, 2)) s.say("speed 1.00 x");
        else s.say("speed is 1.00 x");
    } else if (left) {
        if (s.refusedWhileLocked()) return;   // the loop is part of the tape
        const bool changed = pages_.reset(s, 0, 0, 1);
        const std::string len = pages_.text(s, 0, 0, 1);
        s.say(changed ? "loop length " + len : "loop length is " + len);
    } else {
        const bool was = p.metronome > 0.f;
        pages_.reset(s, 0, 0, 3);
        s.say(was ? "click off" : "click is off");
    }
}

void TapeRoom::letGo(Studio& s) {
    if (ownFocusChange_) {
        ownFocusChange_ = false;   // the D-pad moved the focus: nothing was interrupted
        return;
    }
    // Another track focused from elsewhere takes the cursor off the lane. (A borrowed PLAY or the
    // sheet does not.)
    if (s.focus() != 0) onLane_ = false;
    laneRun_.end();
    clipRow_.released();
    ear_.quiet(s);
    if (naming_.isOpen()) {
        // Leaving the room (the slider, Menu, another track) keeps the sample: under the name
        // typed if it can have it, or the one it was offered with.
        if (!s.host.keepSample(naming_.text()) && !s.host.keepSample(offered_)) s.host.dropSample();
        naming_.close();
    }
    hold_.cancel();
    holdButton_ = Btn::Count;
    tapOnly_ = kNone;
    selectHeld_ = false;
}

void TapeRoom::update(Studio& s) {
    watchTape(s);
    ear_.update(s);
    ownFocusChange_ = false;
    // Start, F1, and F2 are the Desk's and never reach button(): one pressed under a held Select
    // (Select + F1 punches in the other record mode) still means the Select was not a tap that
    // lets the selection go.
    if (selectHeld_ && (s.in.pressed & (bit(Btn::Start) | bit(Btn::F1) | bit(Btn::F2)))) selectUsed_ = true;
    if (naming_.isOpen()) {
        naming_.update(s.time);
        // The stretch turned out silent: there is nothing to name (the host said so).
        if (!s.host.makingSample()) naming_.close();
    }
    const int done = hold_.update(s.time);
    if (done != kNone) fire(s, done);
    // The stick pulls the tape under a held Select: the selection follows it. A running tape
    // does not stretch it by itself, or a tap of Select while it plays could leave a sliver.
    if (selectHeld_ && !running(s)) {
        const TapePoint head = edge(s);
        if (head.frame != lastEdge_.frame || head.tick != lastEdge_.tick || row(s) != lastFocus_) stretch(s);
    }
}

// ---- hints ----

void TapeRoom::hints(const Studio& s, std::vector<kit::Hint>& out) const {
    using namespace kit;
    if (naming_.isOpen()) {
        naming_.hints(out);
        return;
    }
    const int holding = hold_.holding();
    if (holding != kNone) {
        // Only the hold: what it will do, with the key lit.
        const char* key = holdButton_ == Btn::B ? "B" : (holdButton_ == Btn::X ? "X" : (holdButton_ == Btn::Y ? "Y" : "A"));
        out.push_back(holdHint(key, "keep holding", holdLabel(holding), true));
        return;
    }
    if (clipRowShows(s)) {
        out.push_back(stickHint(1.f, 0.f, "follow chords"));
        out.push_back(stickHint(0.f, 1.f, "written on"));
        out.push_back(capHint2("SEL", "R2", s.tapeSel.on ? "the clips selected" : "the clip here", true));
        return;
    }
    if (s.isHeld(Btn::Select)) {
        out.push_back(dpadHint(kArmUp | kArmDown | kArmLeft | kArmRight, "select", true));
        out.push_back(capHint("R2", "follow"));
        out.push_back(holdHint("Y", "drop", "over"));
        out.push_back(holdHint("X", "join", "bounce"));
        out.push_back(holdHint("A", "marker", "delete"));
        if (s.tapeSel.on) out.push_back(capHint("B", "sample"));
        out.push_back(capHint2("L1", "R1", "marker"));
        out.push_back(capHint("L3", "loop 2 bars"));
        out.push_back(capHint("R3", "click off"));
        return;
    }
    if (onLane_) {
        const bool chord = laneIndex(s) >= 0;
        out.push_back(dpadHint(kArmLeft | kArmRight, gridStepName(s, gridTicks(s)).c_str()));
        out.push_back(dpadHint(kArmDown, "tracks"));
        out.push_back(s.tapeSel.on ? holdHint("A", "place", "over") : capHint("A", chord ? "clock" : "place"));
        out.push_back(stickHint(0.f, 1.f, chord ? "chord" : "which"));
        if (chord) out.push_back(stickHint(1.f, 0.f, "length"));
        out.push_back(holdHint("B", "copy", "lift"));
        out.push_back(capHint("X", "split"));
        out.push_back(capHint("SEL", s.tapeSel.on ? "let go" : "select"));
        return;
    }
    if (s.altRow && !(onLane_ && !s.tapeSel.on) && !toysMeant(s).empty()) {
        out.push_back(capHint("A", "re-roll"));
        out.push_back(capHint("X", "vary"));
        out.push_back(holdHint("Y", "", "to notes"));
        out.push_back(capHint("R2", "more", true));
        return;
    }
    // Each caption fits a short string, so the bar is built without touching the heap.
    out.push_back(dpadHint(kArmLeft | kArmRight, gridStepName(s, gridTicks(s)).c_str()));
    out.push_back(dpadHint(kArmUp | kArmDown, "track"));
    out.push_back(capHint("A", s.tapeSel.on ? "loop it" : (s.arr().loop ? "loop off" : "loop")));
    out.push_back(holdHint("B", "copy", "lift"));
    out.push_back(holdHint("X", "split", "print"));
    out.push_back(capHint("SEL", s.tapeSel.on ? "let go" : "select"));
    out.push_back(capHint("R2", "more", s.altRow));
    // The stick clicks last: they are the first to go when the bar is full.
    out.push_back(capHint("L3", "to start"));
    out.push_back(capHint("R3", "speed 1"));
}

std::unique_ptr<Room> makeTapeRoom() { return std::unique_ptr<Room>(new TapeRoom()); }

}  // namespace nr
