// SPDX-License-Identifier: GPL-3.0-or-later
// The performer's phrase looper: keys that play a phrase, and taking a new one down. See
// performer.h.
#include <cmath>

#include "audio/performer.h"
#include "model/edit.h"

namespace nr {


int LivePerformer::phrasesRunning() const {
    int n = 0;
    for (const PhraseKey& k : keys_) n += k.on ? 1 : 0;
    return n;
}

const Phrase* LivePerformer::phraseOf(const Renderer& r) const {
    if (track_ < 0 || !settings().phrase || recTrack_ == track_) return nullptr;
    const Phrase* p = r.snapshot().tracks[(size_t)track_].phrase.get();
    return p && p->count > 0 ? p : nullptr;
}

int32_t LivePerformer::phraseLengthNow(const Phrase& p) const {
    const int beats = kPhraseLengthBeats[settings().phraseLength];
    const int32_t length = beats > 0 ? beats * kPPQ : p.length;
    return length > kPPQ / 4 ? length : kPPQ / 4;
}

double LivePerformer::phraseStart(const PhraseNote& n) const {
    const int grid = kPhraseSnapTicks[settings().phraseSnap];
    return grid > 0 ? (double)(((int)n.start + grid / 2) / grid * grid) : (double)n.start;
}

// The tape's ticks while it runs forwards, else ticks of its own at the tape's tempo. When the
// clock changes, or the tape is moved, everything placed on it moves along, so the phrase goes on
// where it was: on the grid again if the tape has one.
double LivePerformer::phraseClock(const Renderer& r) {
    const double t = r.tapePos() / r.snapshot().framesPerTick;
    const bool locked = r.playing() && forward_;
    const double now = locked ? t : freeTicks_;
    const double delta = now - phraseNow_;
    if (locked != phraseLocked_ || std::fabs(delta) > 1e-6) {
        const int snap = kPhraseSnapTicks[settings().phraseSnap];
        for (PhraseKey& k : keys_) {
            k.origin += delta;
            if (locked && snap > 0) k.origin = std::floor(k.origin / (double)snap + 0.5) * (double)snap;
        }
        for (int i = 0; i < ringingCount_; ++i) ringing_[i].off += delta;
        for (int i = 0; i < pendingCount_; ++i)
            if (pending_[i].voice >= 0) pending_[i].offTick += delta;
        // Round a loop, a note that belonged just before its start is played at its start.
        const Snapshot& s = r.snapshot();
        const bool round = s.loopValid && t >= (double)s.loopIn - 1.0 && t - (double)s.loopIn <= blockTicks_ + 1.0;
        phraseFloor_ = round ? s.loopIn : (int64_t)std::llround(t);
    }
    phraseLocked_ = locked;
    phraseNow_ = now;
    return now;
}

// ---- keys ----

void LivePerformer::phraseHold(Renderer& r, const Phrase& p, bool strike) {
    if (heldCount_ == 0) {
        for (int v = 0; v < kMaxPhraseKeys; ++v)
            if (keys_[v].on && !keys_[v].released) phraseLetGo(r, v);
        return;
    }
    if (strike && heldCount_ >= 2) {
        // A chord: one phrase, from its root, in place of whatever played.
        for (int v = 0; v < kMaxPhraseKeys; ++v)
            if (keys_[v].on) phraseEnd(r, v);
        chordStruck_ = true;
        phraseBegin(r, p, phraseRoot(held_, heldCount_));
        return;
    }
    if (strike) chordStruck_ = false;
    if (chordStruck_) {
        // The chord changed under its button: the rest of the phrase stands on its new root.
        for (PhraseKey& k : keys_)
            if (k.on && !k.released) k.key = uint8_t(phraseRoot(held_, heldCount_));
        return;
    }
    for (int v = 0; v < kMaxPhraseKeys; ++v)
        if (keys_[v].on && !keys_[v].released && !inHeld(keys_[v].key)) phraseLetGo(r, v);
    for (int i = 0; i < heldCount_; ++i) {
        bool playing = false;
        for (const PhraseKey& k : keys_) playing = playing || (k.on && !k.released && k.key == held_[i]);
        if (!playing) phraseBegin(r, p, held_[i]);
    }
}

void LivePerformer::phraseBegin(Renderer& r, const Phrase& p, int key) {
    const double now = phraseClock(r);
    int slot = -1;
    for (int v = 0; v < kMaxPhraseKeys; ++v)
        if (keys_[v].on && keys_[v].key == key) phraseEnd(r, v);   // its last time round, still playing out
    for (int v = 0; v < kMaxPhraseKeys && slot < 0; ++v)
        if (!keys_[v].on) slot = v;
    if (slot < 0) {   // every one busy: one that was let go gives way
        for (int v = 0; v < kMaxPhraseKeys && slot < 0; ++v)
            if (keys_[v].released) slot = v;
        if (slot < 0) return;
        phraseEnd(r, slot);
    }
    PhraseKey& k = keys_[slot];
    k = PhraseKey();
    k.on = true;
    k.key = uint8_t(key);
    const int snap = kPhraseSnapTicks[settings().phraseSnap];
    k.origin = phraseLocked_ && snap > 0 ? std::floor(now / (double)snap + 0.5) * (double)snap : now;
    phraseFloor_ = 0;
    const int64_t tick = (int64_t)std::floor(r.tapePos() / r.snapshot().framesPerTick);
    if (const ChordEvent* e = chordEventAt(*r.snapshot().arrangement, tick)) {
        k.haveChord = true;
        k.degree = e->chord.degree;
    }
    // What the phrase starts with sounds with the key, whichever side of the grid it was struck.
    while (k.next < p.count && phraseStart(p.notes[k.next]) <= 0.0) phrasePlay(r, p, slot, now, now, false);
}

void LivePerformer::phraseLetGo(Renderer& r, int voice) {
    if (settings().phraseFinish) keys_[voice].released = true;
    else phraseEnd(r, voice);
}

void LivePerformer::phraseEnd(Renderer& r, int voice) {
    keys_[voice].on = false;
    int n = 0;
    for (int i = 0; i < ringingCount_; ++i) {
        if (ringing_[i].voice == voice) noteOff(r, ringing_[i].note, false, 0);
        else ringing_[n++] = ringing_[i];
    }
    ringingCount_ = n;
    n = 0;
    for (int i = 0; i < pendingCount_; ++i)
        if (pending_[i].voice != voice) pending_[n++] = pending_[i];
    pendingCount_ = n;
}

// ---- its notes ----

// Hands the key's next note, due at tick `at`, to the queue.
void LivePerformer::phrasePlay(const Renderer& r, const Phrase& p, int voice, double at, double now, bool grid) {
    PhraseKey& k = keys_[voice];
    const PhraseNote& n = p.notes[k.next++];
    const Snapshot& s = r.snapshot();
    const Arrangement& a = *s.arrangement;
    // The lane's chord where the note belongs: the phrase moves as far as it has.
    const int64_t place = phraseLocked_ ? (int64_t)std::floor(at + 0.5) : (int64_t)std::floor(r.tapePos() / s.framesPerTick);
    if (const ChordEvent* e = chordEventAt(a, place)) {
        if (k.haveChord) {
            k.shift = laneShift(k.degree, e->chord.degree, a.scale);
        } else {
            k.haveChord = true;
            k.degree = e->chord.degree;
        }
    }
    const double late = slopFrames();
    const double start = phraseStart(n), left = (double)phraseLengthNow(p) - start;
    double length = (double)n.length < left ? (double)n.length : left;
    if (length < 15.0) length = 15.0;
    Pending q;
    q.note = uint8_t(phraseNote(k.key, n.step + k.shift, n.chroma, a.root, a.scale));
    q.velocity = slopVelocity((float)n.velocity / 127.f);
    q.voice = int8_t(voice);
    q.at = clock_ + late;
    q.grid = grid;
    q.tick = (int64_t)std::llround(at + late / s.framesPerTick);
    if (q.tick < phraseFloor_) q.tick = phraseFloor_;
    q.offTick = (grid ? at : now) + late / s.framesPerTick + length;
    queue(q);
}

void LivePerformer::phraseRing(Renderer& r, const Pending& q) {
    // A note already sounding is struck again and is this key's from here on.
    for (int i = 0; i < ringingCount_; ++i) {
        if (ringing_[i].note != q.note) continue;
        noteOff(r, q.note, q.grid, q.tick);
        ringing_[i] = ringing_[--ringingCount_];
        break;
    }
    if (ringingCount_ >= kMaxRinging) return;
    noteOn(r, q.note, q.velocity, q.grid, q.tick);
    ringing_[ringingCount_].note = q.note;
    ringing_[ringingCount_].voice = q.voice;
    ringing_[ringingCount_].off = q.offTick;
    ++ringingCount_;
}

void LivePerformer::phraseBlock(Renderer& r) {
    const double now = phraseClock(r);
    for (int i = 0; i < ringingCount_;) {
        if (ringing_[i].off <= now + 1e-9) {
            int64_t tick = (int64_t)std::llround(ringing_[i].off);
            if (tick < phraseFloor_) tick = phraseFloor_;
            noteOff(r, ringing_[i].note, phraseLocked_, tick);
            ringing_[i] = ringing_[--ringingCount_];
        } else {
            ++i;
        }
    }
    const Phrase* p = phraseOf(r);
    if (!p) {
        for (int v = 0; v < kMaxPhraseKeys; ++v)
            if (keys_[v].on) phraseEnd(r, v);
        return;
    }
    const double length = (double)phraseLengthNow(*p);
    for (int v = 0; v < kMaxPhraseKeys; ++v) {
        PhraseKey& k = keys_[v];
        if (!k.on) continue;
        // After a long wait only this pass is played.
        if (now - k.origin > 2.0 * length) {
            k.origin += std::floor((now - k.origin) / length) * length;
            k.next = 0;
        }
        for (;;) {
            if (k.next < p->count && phraseStart(p->notes[k.next]) < length) {
                const double at = k.origin + phraseStart(p->notes[k.next]);
                if (at > now + 1e-9) break;
                phrasePlay(r, *p, v, at, now, phraseLocked_);
                continue;
            }
            if (k.origin + length > now + 1e-9) break;
            if (k.released) {   // it has played to its end; what still sounds ends by itself
                k.on = false;
                break;
            }
            k.origin += length;
            k.next = 0;
        }
    }
}

// ---- recording ----

void LivePerformer::recordPhrase(int track, int id, const Renderer& r) {
    if (track < 0) {
        if (recTrack_ >= 0) phraseDone();
        return;
    }
    recTrack_ = track >= 0 && track < kTracks ? track : -1;
    recOn_ = false;
    recNow_ = recQuiet_ = 0.0;
    rec_ = PlayedPhrase();
    rec_.track = recTrack_;
    rec_.id = id;
    const Snapshot& s = r.snapshot();
    recBar_ = (double)((int64_t)kPPQ * 4 * s.sigNum / s.sigDen);
}

// The block just rendered: its live notes began at its start, and it lasted `moved` ticks.
void LivePerformer::phraseListen(const Renderer& r, double moved) {
    const int32_t at = (int32_t)std::llround(recOn_ ? recNow_ : 0.0);
    for (int i = 0; i < r.eventCount(); ++i) {
        const EngineEvent& e = r.event(i);
        if (e.track != recTrack_ || (e.type != EngineEventType::NoteOn && e.type != EngineEventType::NoteOff)) continue;
        for (int k = 0; k < rec_.count; ++k)
            if (rec_.notes[k].pitch == e.note && rec_.notes[k].end < 0) rec_.notes[k].end = at;
        if (e.type != EngineEventType::NoteOn || rec_.count >= kMaxPhraseNotes) continue;
        recOn_ = true;
        PlayedPhrase::Note& n = rec_.notes[rec_.count++];
        n.start = at;
        n.end = -1;
        n.pitch = e.note;
        n.velocity = (uint8_t)clamp((int)(e.velocity * 127.f + 0.5f), 1, 127);
    }
    if (!recOn_) return;
    recNow_ += moved;
    bool held = false;
    for (int k = 0; k < rec_.count; ++k) held = held || rec_.notes[k].end < 0;
    recQuiet_ = held ? 0.0 : recQuiet_ + moved;
    if (recQuiet_ >= recBar_ || recNow_ >= recBar_ * (double)kMaxPhraseBars || (rec_.count >= kMaxPhraseNotes && !held))
        phraseDone();
}

void LivePerformer::phraseDone() {
    const int32_t at = (int32_t)std::llround(recNow_);
    for (int k = 0; k < rec_.count; ++k)
        if (rec_.notes[k].end < 0) rec_.notes[k].end = at;
    recTrack_ = -1;
    recOn_ = false;
    recDone_ = true;   // also with nothing played: whoever asked is told that it is over
}

bool LivePerformer::takePhrase(PlayedPhrase* out) {
    if (!recDone_) return false;
    recDone_ = false;
    *out = rec_;
    return true;
}

}  // namespace nr
