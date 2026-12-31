// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/recorder.h"

#include <algorithm>
#include <cmath>

#include "core/slots.h"

#include "ui/rooms/clip_row.h"
#include "ui/rooms/edits.h"
#include "ui/rooms/moves.h"

namespace nr {

void Recorder::start(Studio& s, bool otherMode, What what) {
    if (on_) return;
    what_ = what;
    const Arrangement& a = s.arr();
    track_ = s.focus();
    const bool overdub = (s.prefs.recordMode == RecordMode::Overdub) != otherMode;
    mode_ = overdub ? RecordMode::Overdub : RecordMode::Replace;
    loop_ = a.loop && a.loopOut > a.loopIn;
    double pos = s.tapePos();
    if (loop_) {
        loopIn_ = a.loopIn;
        loopOut_ = a.loopOut;
        const int64_t inF = s.frameAtTick(loopIn_), outF = s.frameAtTick(loopOut_);
        if (pos < (double)inF || pos >= (double)outF) {
            s.locate(inF);
            pos = (double)inF;
        }
    }
    // A punch: in the TAPE room, with a selection, only its stretch of tape is recorded.
    punch_ = s.room == RoomId::Tape && s.tapeSel.on && s.tapeSel.range.tickEnd > s.tapeSel.range.tickStart;
    bool leadIn = false;   // the tape plays up to the punch from where it is
    if (punch_) {
        punchIn_ = s.tapeSel.range.tickStart;
        punchOut_ = s.tapeSel.range.tickEnd;
        if (!loop_) {
            const int64_t inF = s.frameAtTick(punchIn_), outF = s.frameAtTick(punchOut_);
            const bool before = pos < (double)inF;
            if (s.transport) {
                if (pos >= (double)outF) {
                    s.say("the tape is past the selection");
                    punch_ = false;
                    return;
                }
                if (before) {
                    pos = (double)inF;
                    leadIn = true;
                }
            } else if (before && clamp(s.prefs.countIn, 0, 2) == 0) {
                pos = (double)inF;
                leadIn = true;
            } else {
                // The count leads in to the selection's start, as to any record point.
                s.locate(inF);
                pos = (double)inF;
            }
        }
    }
    fromFrame_ = (int64_t)pos;
    startTick_ = punch_ && !loop_ && (int64_t)pos == s.frameAtTick(punchIn_) ? punchIn_ : s.tickAtFrame(pos);
    for (Held& h : held_) h = Held();
    notes_.clear();
    moved_.clear();
    movedBefore_.clear();
    takeClips_.clear();
    passes_ = 0;
    stopping_ = false;
    counting_ = false;
    countClick_ = beforePoint_ = sifting_ = landed_ = false;
    punchSeen_ = false;
    strikes_.clear();
    change_ = Change();
    chordFirst_ = true;
    strikeAt_ = -1.0;
    on_ = true;
    if (leadIn) {
        // No count: the tape itself leads in. Notes are sifted at the point as after a pre-roll.
        beforePoint_ = sifting_ = true;
        if (!s.transport) {
            s.endScrub();
            s.engine.play();
            s.transport = true;
        }
    } else if (!s.transport) {
        s.endScrub();
        const int bars = clamp(s.prefs.countIn, 0, 2);
        const int64_t lead = s.frameAtTick(int64_t(bars) * s.ticksPerBar());
        // A pre-roll needs tape before the point and a tape that runs forwards to reach it.
        const bool room = fromFrame_ >= lead && s.doc.project().tapeRate > 0.f;
        if (bars > 0 && s.prefs.countStyle == CountStyle::PreRoll && room) {
            // The tape plays the bars before the point; tick() and event() watch for the point.
            s.locate(fromFrame_ - lead);
            s.engine.play();
            countClick_ = beforePoint_ = sifting_ = true;
        } else if (bars > 0) {
            // Bars of clicks first; the engine starts the tape itself on the downbeat and says
            // so with a Started event. The count is always heard, whatever the click level.
            const float level = s.doc.project().metronome;
            s.engine.countIn(level > 0.f ? level : kClickLevel, bars);
            counting_ = true;
        } else {
            s.engine.play();
        }
        s.transport = true;
    }
}

void Recorder::requestStop(Studio& s, int64_t atFrame) {
    if (!on_ || stopping_) return;
    if (counting_ || beforePoint_) {
        // Nothing has been recorded yet: call it off, with the tape back at the point.
        s.engine.stop();
        s.transport = false;
        if (beforePoint_) s.locate(fromFrame_);
        abort();
        return;
    }
    stopping_ = true;
    stopFrame_ = atFrame >= 0 ? atFrame : (int64_t)s.tapePos();
}

void Recorder::tick(Studio& s) {
    if (!on_) return;
    if (what_ == What::Chords && !stopping_) takeChords(s);
    // Overdub: a hand that has come to rest has let go.
    for (Hand& h : hands_) {
        if (!overdub() || h.spring || h.letting || counting() || s.time - h.movedAt < kMoveRest) continue;
        s.engine.letParam(track_, h.move.slot, h.move.param);
        h.letting = true;
    }
    // The punch's end: once everything heard before it has come in, recording stops there by
    // itself and the tape plays on.
    if (punch_ && !loop_ && !stopping_ && !counting_ && !beforePoint_) {
        const int64_t outF = s.frameAtTick(punchOut_);
        // Until the engine has been seen playing before the end, the position it reports may
        // still be where the tape stood when F1 was pressed.
        if (!punchSeen_) punchSeen_ = s.live.playing && s.live.tapeFrame < outF;
        if (punchSeen_ && s.live.tapeFrame - latency_ - kReactionFrames >= outF) {
            stopping_ = true;
            stopFrame_ = outF;
            s.say("punch out");
        }
    }
    if (!sifting_) return;
    const int64_t at = s.live.tapeFrame;
    // Until the engine has gone back for the pre-roll, the position it reports is still the
    // point itself, which must not be taken for having arrived.
    if (!landed_) {
        if (!s.live.playing || at >= fromFrame_) return;
        landed_ = true;
    }
    // A click that has begun plays out at the level it began with, so the count's click can
    // be handed back any time in the last beat before the point: the point itself then clicks
    // (or not) as recording does.
    const Arrangement& a = s.arr();
    const int64_t beat = s.frameAtTick(int64_t(kPPQ) * 4 / (a.sigDen > 0 ? a.sigDen : 4));
    if (countClick_ && at >= fromFrame_ - beat / 2) countClick_ = false;
    if (beforePoint_ && at >= fromFrame_) beforePoint_ = false;
    // Past the point by more than a note can be late: everything from here on was heard
    // after it.
    if (at - latency_ - kReactionFrames >= fromFrame_) sifting_ = false;
}

float Recorder::clickLevel(const Studio& s) const {
    const float level = s.doc.project().metronome;
    if (on_ && (countClick_ || s.prefs.recordClick) && level <= 0.f) return kClickLevel;
    return level;
}

int64_t Recorder::heardTick(const Studio& s, int64_t frame) const {
    const int64_t meant = frame - latency_ - kReactionFrames;
    int64_t tick = s.tickAtFrame((double)(meant > 0 ? meant : 0));
    if (loop_) tick = clamp<int64_t>(tick, loopIn_, loopOut_ - 1);
    return tick;
}

int64_t Recorder::gridTick(const EngineEvent& e) const {
    const int64_t tick = e.tick > 0 ? e.tick : 0;
    return loop_ ? clamp<int64_t>(tick, loopIn_, loopOut_ - 1) : tick;
}

void Recorder::addNote(int64_t start, int64_t end, int pitch, uint8_t velocity) {
    int64_t len = end - start;
    if (len < kMinRecordedNote) len = kMinRecordedNote;
    if (loop_ && start + len > loopOut_) len = std::max<int64_t>(loopOut_ - start, 1);
    if (punch_ && start + len > punchOut_) len = std::max<int64_t>(punchOut_ - start, 1);
    Note n;
    n.start = (int32_t)start;
    n.length = (int32_t)std::min<int64_t>(len, 1 << 30);
    n.pitch = (uint8_t)pitch;
    n.velocity = velocity;
    notes_.push_back(n);
}

void Recorder::closeHeld(int64_t endTick) {
    for (int p = 0; p < 128; ++p) {
        Held& h = held_[p];
        if (!h.on) continue;
        int64_t end = endTick;
        if (end <= h.tick) end = loop_ ? loopOut_ : h.tick + kMinRecordedNote;
        addNote(h.tick, end, p, h.velocity);
        h.on = false;
    }
}

// Record quantize: starts are pulled to the player's grid, with its swing and by its
// strength; lengths stay as played. In a loop, a note that lands on the loop's end belongs to
// its first beat.
void Recorder::quantize(const Studio& s) {
    QuantizeSpec q;
    q.grid = s.prefs.recordQuantize;
    q.swing = s.prefs.recordSwing;
    q.strength = s.prefs.recordStrength;
    if (q.grid <= 0 || !(q.strength > 0.f)) return;
    const int64_t bar = s.ticksPerBar();
    for (Note& n : notes_) {
        int64_t start = quantizedTick((int64_t)n.start, q, bar);
        if (loop_) {
            if (start >= loopOut_) start = loopIn_ + (start - loopOut_);
            start = clamp<int64_t>(start, loopIn_, loopOut_ - 1);
            if (start + n.length > loopOut_) n.length = (int32_t)std::max<int64_t>(loopOut_ - start, 1);
        }
        n.start = (int32_t)(start > 0 ? start : 0);
    }
}

void Recorder::mergePass(Studio& s) {
    quantize(s);
    int64_t from = loopIn_, to = loopOut_;
    if (punch_) {
        from = std::max(from, punchIn_);
        to = std::min(to, punchOut_);
    }
    if (layDown(s, from, to)) ++passes_;
}

// What the pass holds goes onto the tape, as one undo step.
bool Recorder::layDown(Studio& s, int64_t from, int64_t to) {
    if (s.doc.arrangementRevision() != movedRevision_) movedBefore_.clear();
    std::vector<RecordedMove> moves;
    if (!notes_.empty()) moves = movedBefore_;
    moves.insert(moves.end(), moved_.begin(), moved_.end());
    movedBefore_.insert(movedBefore_.end(), moved_.begin(), moved_.end());
    const bool changed = mergeRecording(s.doc, track_, from, to, notes_, moves, takeClips_, "record", overdub(),
                                        trackPlaysPads(s, track_));
    movedRevision_ = s.doc.arrangementRevision();
    notes_.clear();
    moved_.clear();
    return changed;
}

void Recorder::event(Studio& s, const EngineEvent& e) {
    if (!on_) return;
    switch (e.type) {
    case EngineEventType::Started:
        counting_ = false;   // the downbeat after a count-in: recording proper begins
        break;
    case EngineEventType::NoteOn: {
        if (what_ != What::Notes) return;   // the sound, or the chords, are being recorded, not the notes
        if (e.track != track_ || stopping_ || counting_) return;
        // An arpeggio step on the grid is where it was heard: nobody reacted to anything.
        int64_t tick = e.onGrid ? gridTick(e) : heardTick(s, e.frame);
        if (sifting_) {
            // A pre-roll is running up to the point, or has only just passed it. Where the
            // player heard this note decides: well before the point it is not recorded; a
            // shade early, it was meant for the point and starts there.
            const int64_t meant = e.frame - latency_ - kReactionFrames;
            const int64_t heard = e.onGrid ? e.tick : s.tickAtFrame((double)(meant > 0 ? meant : 0));
            if (heard < startTick_ - kEarlyTicks) return;
            if (heard < startTick_) tick = startTick_;
        }
        if (punch_) {
            // Heard before the punch (but for a shade early, which was meant for its start) or
            // after it: not recorded.
            if (tick < punchIn_ - kEarlyTicks || tick >= punchOut_) return;
            if (tick < punchIn_) tick = punchIn_;
        }
        Held& h = held_[e.note & 127];
        if (h.on) addNote(h.tick, tick, e.note & 127, h.velocity);   // struck again
        h.on = true;
        h.tick = tick;
        h.velocity = (uint8_t)clamp((int)std::lround(e.velocity * 127.f), 1, 127);
        break;
    }
    case EngineEventType::NoteOff: {
        if (e.track != track_) return;
        Held& h = held_[e.note & 127];
        if (!h.on) return;
        int64_t end = e.onGrid ? gridTick(e) : heardTick(s, e.frame);
        if (loop_ && end < h.tick) end = loopOut_;
        if (punch_ && end > punchOut_) end = punchOut_;
        addNote(h.tick, end, e.note & 127, h.velocity);
        h.on = false;
        break;
    }
    case EngineEventType::LoopWrapped:
        countClick_ = beforePoint_ = sifting_ = false;   // a wrap is past any record point
        if (loop_ && !stopping_ && what_ == What::Notes) {
            closeHeld(loopOut_);   // a note held across the wrap ends with the pass
            letHands(s, loopOut_, true);
            mergePass(s);
        } else if (loop_ && !stopping_ && what_ == What::Chords) {
            layChords(s, punch_ ? std::min(loopOut_, punchOut_) : loopOut_);
        }
        break;
    case EngineEventType::ParamHeld:
    case EngineEventType::ParamLet: handEvent(s, e); break;
    case EngineEventType::ReachedEnd: requestStop(s, e.frame); break;
    default: break;
    }
}

void Recorder::finish(Studio& s) {
    if (!on_ || !stopping_) return;
    ++stops_;
    int64_t endTick = s.tickAtFrame((double)stopFrame_);
    if (what_ == What::Sound) {
        // Nothing of its own to lay down: the TakeRecorder sees the stop and does the rest.
    } else if (what_ == What::Chords) {
        if (change_.on && s.time - change_.at >= kChordRest) addStrike(s, change_.tick, change_.chord);
        if (loop_) endTick = clamp<int64_t>(endTick, loopIn_, loopOut_);
        layChords(s, chordsEnd(s, endTick));
    } else if (loop_) {
        endTick = clamp<int64_t>(endTick, loopIn_, loopOut_);
        closeHeld(endTick);
        letHands(s, endTick, false);
        mergePass(s);
    } else {
        closeHeld(endTick);
        letHands(s, endTick, false);
        quantize(s);
        // The take covers the bars its notes are in (recordTake), inside the punch if there is
        // one, anywhere on the tape if not.
        const int64_t from = punch_ ? punchIn_ : 0;
        const int64_t to = punch_ ? punchOut_ : tapeLengthTicks(s.arr());
        layDown(s, from, to);
    }
    on_ = false;
    stopping_ = false;
    punch_ = false;
    countClick_ = beforePoint_ = sifting_ = false;
}

void Recorder::abort() {
    on_ = false;
    stopping_ = false;
    counting_ = false;
    punch_ = false;
    countClick_ = beforePoint_ = sifting_ = false;
    notes_.clear();
    moved_.clear();
    strikes_.clear();
    change_ = Change();
    for (const Hand& h : hands_) handBack_.push_back({h.move.slot, h.move.param});
    hands_.clear();
    for (Held& h : held_) h = Held();
}

// ---- chords ----

int64_t Recorder::beatOf(const Studio& s, int64_t tick) const {
    const Arrangement& a = s.arr();
    const int64_t beat = int64_t(kPPQ) * 4 / (a.sigDen > 0 ? a.sigDen : 4);
    tick = (tick + beat / 2) / beat * beat;
    if (loop_ && tick < loopIn_) tick = loopIn_;
    if (punch_ && tick < punchIn_) tick = punchIn_;
    return tick;
}

void Recorder::addStrike(const Studio& s, int64_t tick, const Chord& chord) {
    ChordStrike k;
    k.tick = beatOf(s, tick);
    k.chord = chord;
    strikes_.push_back(k);
}

void Recorder::takeChords(Studio& s) {
    const ChordPlayed& p = s.chordPlayed;
    const bool mine = p.sounding && p.track == track_;
    if (counting()) {
        chordSerial_ = p.serial;
        return;
    }
    if (chordFirst_) {
        chordFirst_ = false;
        chordSerial_ = p.serial;
        if (mine) {
            addStrike(s, startTick_, p.chord);
            strikeTick_ = startTick_;
            strikeAt_ = s.time;
        }
        return;
    }
    if (p.serial != chordSerial_) {
        chordSerial_ = p.serial;
        if (change_.on && s.time - change_.at >= kChordRest) addStrike(s, change_.tick, change_.chord);
        change_.on = false;
        if (!mine) return;
        int64_t tick = heardTick(s, (int64_t)s.tapePos());
        if (tick < startTick_ && !loop_) tick = startTick_;
        if (punch_ && (tick < punchIn_ - kEarlyTicks || tick >= punchOut_)) return;
        if (p.strike) {
            addStrike(s, tick, p.chord);
            strikeTick_ = tick;
            strikeAt_ = s.time;
        } else if (s.time - strikeAt_ < kChordRest) {
            addStrike(s, strikeTick_, p.chord);   // the fingers of one chord coming down together
        } else {
            change_.on = true;
            change_.tick = tick;
            change_.at = s.time;
            change_.chord = p.chord;
        }
        return;
    }
    if (!change_.on) return;
    const bool lasted = s.time - change_.at >= kChordRest;
    if (lasted) addStrike(s, change_.tick, change_.chord);
    if (lasted || !mine) change_.on = false;
}

// Where the last chord of a recording ends: the bar line nearest to the stop, or the first one after
// the chord began.
int64_t Recorder::chordsEnd(const Studio& s, int64_t stopTick) const {
    const int64_t bar = s.ticksPerBar();
    int64_t end = (stopTick + bar / 2) / bar * bar;
    if (!strikes_.empty() && end <= strikes_.back().tick) end = (strikes_.back().tick / bar + 1) * bar;
    if (loop_) end = std::min(end, loopOut_);
    if (punch_) end = std::min(end, punchOut_);
    return end;
}

void Recorder::layChords(Studio& s, int64_t endTick) {
    // A chord that belongs to the beat the loop comes round to is the next pass's first.
    std::vector<ChordStrike> next;
    if (loop_)
        for (const ChordStrike& k : strikes_)
            if (k.tick >= loopOut_) {
                next.assign(1, k);
                next[0].tick = loopIn_;
            }
    if (!strikes_.empty()) {
        const ArrangementPtr laid = recordChords(s.arr(), strikes_, endTick, overdub() || passes_ > 0);
        const bool onward = passes_ > 0 && s.doc.arrangementRevision() == chordRevision_;
        if (onward ? s.doc.amend(laid) : s.doc.commit("record chords", laid)) ++passes_;
        chordRevision_ = s.doc.arrangementRevision();
    }
    strikes_ = std::move(next);
}

// ---- moves ----

Recorder::Hand* Recorder::handOn(int slot, int index) {
    for (Hand& h : hands_)
        if (h.move.slot == slot && h.move.param == index) return &h;
    return nullptr;
}

void Recorder::moveParam(Studio& s, int slot, int index, float value, bool selector, bool spring) {
    if (!takesMoves(track_) || slot < 0 || slot >= kSoundSlots || index < 0 || index >= kParamsPerModule) return;
    value = clamp(value, 0.f, 1.f);
    Hand* h = handOn(slot, index);
    if (!h) {
        hands_.emplace_back();
        h = &hands_.back();
        h->move.slot = uint8_t(slot);
        h->move.param = uint8_t(index);
        h->move.hold = selector;
        const Sound& sound = s.doc.project().sounds[size_t(track_)];
        h->move.module = slotModule(sound, slot);
        h->start = moduleSlot(sound, slot).params[size_t(index)];
        clipValue(s, track_, slot, index, &h->start);
        // Taken up again in the moment before it was handed back: it is the hand's after all.
        for (size_t i = 0; i < handBack_.size();)
            if (handBack_[i].first == slot && handBack_[i].second == index) handBack_.erase(handBack_.begin() + long(i));
            else ++i;
        const ModuleInfo* info = moduleIn(s, track_, slot);
        if (const ParamInfo* p = info ? paramAt(*info, index) : nullptr) s.say(std::string("rec move: ") + p->name);
    } else if (h->value == value && !h->letting) {
        h->spring = spring;
        if (!spring) h->movedAt = s.time;
        return;
    }
    handTrack_ = track_;
    h->value = value;
    h->spring = spring;
    h->letting = false;
    h->movedAt = s.time;
    s.engine.holdParam(track_, slot, index, value);
}

void Recorder::letMove(Studio& s, int slot, int index) {
    Hand* h = handOn(slot, index);
    if (!h || h->letting) return;
    s.engine.letParam(track_, slot, index);
    h->letting = true;
}

bool Recorder::heldValue(int track, int slot, int index, float* value) const {
    if (track != track_) return false;
    for (const Hand& h : hands_) {
        if (h.move.slot != slot || h.move.param != index) continue;
        *value = h.value;
        return true;
    }
    return false;
}

// Where the engine says a hand's value took effect. Placed as a note there would be; before the
// point where the recording begins it waits at the point.
void Recorder::handEvent(Studio& s, const EngineEvent& e) {
    if (e.track != track_ || stopping_ || what_ != What::Notes) return;
    Hand* h = handOn(e.slot, e.note);
    if (!h) return;
    int64_t tick = counting() ? startTick_ : std::max(heardTick(s, e.frame), sifting_ ? startTick_ : int64_t(0));
    if (punch_) tick = clamp(tick, punchIn_, punchOut_);
    std::vector<AutoPoint>& p = h->move.points;
    if (e.type == EngineEventType::ParamLet) {
        if (!h->letting) return;   // taken up again before the engine got to letting go
        closeHand(*h, std::max(tick, p.empty() ? tick : int64_t(p.back().tick)));
        hands_.erase(hands_.begin() + (h - hands_.data()));
        return;
    }
    if (!h->open) {
        h->open = true;
        h->move.from = tick;
        // Until here the parameter was where the hand found it. A stick leaves it gradually; a choice
        // changes, and so does anything already moved when the recording began.
        p.push_back({int32_t(tick), h->start});
        if (h->move.hold || counting()) {
            p.push_back({int32_t(tick), e.velocity});
            return;
        }
        ++tick;
    }
    if (!p.empty()) {
        tick = std::max<int64_t>(tick, p.back().tick);
        // The hand had been still: the value held until just now, and did not slide here.
        const int64_t still = int64_t(0.05 * double(kSampleRate) / s.framesPerTick());
        if (!h->move.hold && tick - p.back().tick > still) p.push_back({int32_t(tick - 1), p.back().value});
        if (p.back().tick == tick) {
            p.back().value = e.velocity;
            return;
        }
    }
    p.push_back({int32_t(tick), e.velocity});
}

// The stretch a hand has moved so far is finished at a tick.
void Recorder::closeHand(Hand& h, int64_t endTick) {
    if (!h.open || h.move.points.empty()) return;
    if (loop_ && endTick > loopOut_) endTick = loopOut_;
    if (punch_ && endTick > punchOut_) endTick = punchOut_;
    h.move.to = endTick;
    if (endTick > h.move.from) {
        if (h.move.points.back().tick < endTick) h.move.points.push_back({int32_t(endTick), h.move.points.back().value});
        moved_.push_back(h.move);
    }
    h.move.points.clear();
    h.open = false;
}

// The end of a pass (`wrapped`) or of the recording. A hand still moving as the loop comes round goes
// on into the next pass from where it is; the others are handed back to the clip.
void Recorder::letHands(Studio& s, int64_t endTick, bool wrapped) {
    size_t kept = 0;
    for (size_t i = 0; i < hands_.size(); ++i) {
        Hand& h = hands_[i];
        closeHand(h, endTick);
        if (wrapped && !h.letting && (h.spring || s.time - h.movedAt < kMoveRest)) {
            h.open = true;
            h.move.from = punch_ ? clamp(loopIn_, punchIn_, punchOut_) : loopIn_;
            h.move.points.assign(1, AutoPoint{int32_t(h.move.from), h.value});
            if (kept != i) hands_[kept] = std::move(h);
            ++kept;
            continue;
        }
        handBack_.push_back({h.move.slot, h.move.param});
    }
    hands_.erase(hands_.begin() + long(kept), hands_.end());
}

void Recorder::afterSync(Studio& s) {
    for (const std::pair<int, int>& p : handBack_) s.engine.letParam(handTrack_, p.first, p.second);
    handBack_.clear();
}

RecordView Recorder::view(int64_t nowTick) const {
    RecordView v;
    v.on = on_;
    v.overdub = on_ && overdub();
    v.counting = counting();
    v.preroll = prerolling();
    v.punch = on_ && punch_;
    v.track = track_;
    v.fromFrame = fromFrame_;
    v.loop = loop_;
    v.passes = passes_;
    if (!on_) return v;
    v.chordLane = what_ == What::Chords;
    if (v.chordLane && !strikes_.empty())
        v.chords = struckChords(strikes_, std::max(nowTick, strikes_.back().tick + kPPQ / 4));
    v.notes = notes_;
    for (int p = 0; p < 128; ++p) {
        const Held& h = held_[p];
        if (!h.on) continue;
        Note n;
        n.start = (int32_t)h.tick;
        n.length = (int32_t)std::max<int64_t>(nowTick - h.tick, 1);
        n.pitch = (uint8_t)p;
        n.velocity = h.velocity;
        v.notes.push_back(n);
    }
    v.moves = moved_;
    for (const Hand& h : hands_) {
        if (!h.open || h.move.points.empty()) continue;
        v.moves.push_back(h.move);
        RecordedMove& m = v.moves.back();
        m.to = std::max<int64_t>(nowTick, m.points.back().tick);
        if (m.to > m.points.back().tick) m.points.push_back({int32_t(m.to), h.value});
    }
    return v;
}

}  // namespace nr
