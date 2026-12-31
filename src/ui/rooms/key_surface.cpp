// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/key_surface.h"

#include <cmath>
#include <cstdio>

#include "model/chord_play.h"
#include "model/edit.h"
#include "model/music.h"
#include "ui/rooms/moves.h"

namespace nr {

namespace {

const Btn kKeyButtons[KeySurface::kKeys] = {Btn::Down, Btn::Left, Btn::Up, Btn::Right,
                                            Btn::B, Btn::Y, Btn::X, Btn::A};

// The value a parameter of the focused instrument has in the document, or -1 when the module
// does not use that parameter.
float docParam(const Studio& s, int track, int index) {
    if (track < 0 || track >= kTracks) return -1.f;
    const ModuleState& m = s.doc.project().sounds[(size_t)track].instrument;
    const ModuleInfo* info = s.registry.find(m.id.c_str());
    if (!info || !paramAt(*info, index)) return -1.f;
    return m.params[(size_t)index];
}

}  // namespace

int KeySurface::keyOf(Btn b) {
    for (int k = 0; k < kKeys; ++k)
        if (kKeyButtons[k] == b) return k;
    return -1;
}

Btn KeySurface::buttonOf(int key) { return kKeyButtons[key & 7]; }

bool KeySurface::pads(const Studio& s) {
    const ModuleState& m = s.doc.project().sounds[(size_t)s.focus()].instrument;
    const ModuleInfo* info = m.id.empty() ? nullptr : s.registry.find(m.id.c_str());
    return info && info->kind == ModuleKind::Drum;
}

int KeySurface::scaleNoteFor(const Studio& s, int key) {
    const Arrangement& a = s.arr();
    const int size = scaleSize(a.scale);
    const int degree = layoutStep(s.prefs.noteLayout, key, size, s.isHeld(Btn::R2));
    const int octave = kBaseOctave + s.doc.project().sounds[(size_t)s.focus()].octave;
    return foldToMidi(scaleNote(a.root, a.scale, degree, octave));
}

int KeySurface::noteFor(const Studio& s, int key) const {
    if (pads(s)) return kPadBase + bank_[s.focus() & 7] * kKeys + (key & 7);
    return scaleNoteFor(s, key);
}

std::string KeySurface::label(const Studio& s, int key) const {
    if (pads(s)) {
        char buf[16];
        std::snprintf(buf, sizeof buf, "%d", bank_[s.focus() & 7] * kKeys + (key & 7) + 1);
        return buf;
    }
    return noteName(scaleNoteFor(s, key), keyPrefersFlats(s.arr().root, s.arr().scale));
}

const ChordEvent* KeySurface::laneChord(const Studio& s) {
    if (pads(s) || !s.doc.project().sounds[(size_t)s.focus()].perform.marks) return nullptr;
    return chordEventAt(s.arr(), s.tickAtFrame(s.tapePos()));
}

void KeySurface::chordMarks(const Studio& s, uint8_t marks[kKeys]) const {
    for (int k = 0; k < kKeys; ++k) marks[k] = 0;
    const ChordEvent* e = laneChord(s);
    if (!e) return;
    const Arrangement& a = s.arr();
    int notes[kMaxChordNotes];
    const int n = chordNotes(e->chord, a.root, a.scale, notes);
    const int root = chordRootPitchClass(e->chord, a.root, a.scale);
    for (int k = 0; k < kKeys; ++k) {
        const int pc = noteFor(s, k) % 12;
        for (int i = 0; i < n; ++i)
            if (notes[i] % 12 == pc) marks[k] = pc == root ? 2 : 1;
    }
}

bool KeySurface::anySounding() const {
    for (int k = 0; k < kKeys; ++k)
        if (sounding_[k]) return true;
    return false;
}

int KeySurface::sounding() const {
    int n = 0;
    for (int k = 0; k < kKeys; ++k) n += sounding_[k] ? 1 : 0;
    return n;
}

void KeySurface::sendHeld(Studio& s, bool strike) {
    s.engine.performNotes(track_, order_, orderCount_, kVelocity, strike);
}

void KeySurface::noteOn(Studio& s, int note) {
    if (note < 0 || note > 127) return;
    if (count_[note] < 255) ++count_[note];
    if (viaPerformer_) {
        if (count_[note] == 1 && orderCount_ < kKeys) {
            order_[orderCount_++] = note;
            sendHeld(s, orderCount_ == 1);   // the first key starts the arpeggio; the rest join it
        }
        return;
    }
    s.engine.noteOn(track_, note, kVelocity);
}

void KeySurface::noteOff(Studio& s, int note) {
    if (note < 0 || note > 127 || count_[note] == 0) return;
    if (--count_[note] > 0) return;
    if (!viaPerformer_) {
        s.engine.noteOff(track_, note);
        return;
    }
    int n = 0;
    for (int i = 0; i < orderCount_; ++i)
        if (order_[i] != note) order_[n++] = order_[i];
    orderCount_ = n;
    sendHeld(s, false);
}

void KeySurface::press(Studio& s, int key) {
    if (key < 0 || key >= kKeys) return;
    if (track_ != s.focus() && anySounding()) releaseAll(s);
    track_ = s.focus();
    // The arpeggio or the phrase, or neither, is decided by the first key and kept until the last is let go.
    if (!anySounding()) {
        const PerformSettings& p = s.doc.project().sounds[(size_t)track_].perform;
        viaPerformer_ = !pads(s) && (p.arp != ArpMode::Off || (p.phrase && s.doc.project().phrases[(size_t)track_].current()));
        orderCount_ = 0;
    }
    if (sounding_[key]) noteOff(s, keyNote_[key]);   // struck again under sustain
    keyNote_[key] = noteFor(s, key);
    down_[key] = true;
    sounding_[key] = true;
    noteOn(s, keyNote_[key]);
}

void KeySurface::release(Studio& s, int key) {
    if (key < 0 || key >= kKeys) return;
    down_[key] = false;
    if (sounding_[key] && !sustain_) {
        noteOff(s, keyNote_[key]);
        sounding_[key] = false;
    }
}

void KeySurface::setSustain(Studio& s, bool on) {
    sustain_ = on;
    if (on) return;
    for (int k = 0; k < kKeys; ++k) {
        if (sounding_[k] && !down_[k]) {
            noteOff(s, keyNote_[k]);
            sounding_[k] = false;
        }
    }
}

void KeySurface::shift(Studio& s, int dir) {
    const int t = s.focus();
    if (pads(s)) {
        bank_[t & 7] = clamp(bank_[t & 7] + dir, 0, kPadBanks - 1);
        return;
    }
    const int oct = clamp(s.doc.project().sounds[(size_t)t].octave + dir, -3, 3);
    s.doc.setSoundOctave(t, oct);
}

void KeySurface::forget() {
    for (int& b : bank_) b = 0;
}

void KeySurface::sticks(Studio& s, float lx, float ly, float rx, float ry) {
    const int t = s.focus();
    const float bend = clamp(lx, -1.f, 1.f) * kBendRange;
    if (bend != bend_) {
        s.engine.setBend(t, bend);
        bend_ = bend;
        perfTrack_ = t;
    }
    const float mod = clamp(ly, 0.f, 1.f);
    if (mod != mod_) {
        s.engine.setMod(t, mod);
        mod_ = mod;
        perfTrack_ = t;
    }
    offX_ = clamp(rx, -1.f, 1.f) * kOffsetRange;
    offY_ = clamp(ry, -1.f, 1.f) * kOffsetRange;
    sendOffsets(s, false);
}

void KeySurface::reapplyOffsets(Studio& s) { sendOffsets(s, true); }

// The offset on parameter `i` where a move is being recorded or played. True when it was dealt with
// here; false leaves it to a plain setParam, as without moves.
bool KeySurface::holdOffset(Studio& s, int i, float off) {
    const int t = s.focus();
    const ModuleInfo* info = moduleIn(s, t, 0);
    const bool taken = takingMoves(s, t) && movable(info, i);
    float base = 0.f;
    const bool played = off != 0.f && movable(info, i) && clipValue(s, t, 0, i, &base);
    const bool want = off != 0.f && (taken || played);
    if (holdTrack_[i] >= 0 && (!want || holdTrack_[i] != t || holdTaken_[i] != taken)) {
        // Centred, or no longer this track's or the recorder's: back to what plays there.
        if (holdTaken_[i] && s.moves) s.moves->letMove(s, 0, i);
        else s.engine.letParam(holdTrack_[i], 0, i);
        holdTrack_[i] = -1;
    }
    if (!want) return false;
    if (!played) base = docParam(s, t, i);
    if (base < 0.f) return false;
    const float v = clamp(base + off, 0.f, 1.f);
    if (holdTrack_[i] < 0 || v != holdSent_[i]) {
        const ParamInfo* p = paramAt(*info, i);
        if (taken) s.moves->moveParam(s, 0, i, v, p->curve == ParamCurve::Stepped, true);
        else s.engine.holdParam(t, 0, i, v);
        holdSent_[i] = v;
    }
    holdTrack_[i] = t;
    holdTaken_[i] = taken;
    return true;
}

void KeySurface::sendOffsets(Studio& s, bool force) {
    const float off[2] = {offX_, offY_};
    float* sent[2] = {&sentX_, &sentY_};
    for (int i = 0; i < 2; ++i) {
        if (holdOffset(s, i, off[i])) continue;
        if (off[i] == 0.f) {
            if (*sent[i] >= 0.f) {
                // Centred: the document's own value again.
                const float v = docParam(s, offTrack_, i);
                if (v >= 0.f) s.engine.setParam(offTrack_, 0, i, v);
                *sent[i] = -1.f;
            }
            continue;
        }
        const int t = s.focus();
        const float base = docParam(s, t, i);
        if (base < 0.f) continue;
        const float v = clamp(base + off[i], 0.f, 1.f);
        if (force || v != *sent[i] || offTrack_ != t) {
            s.engine.setParam(t, 0, i, v);
            *sent[i] = v;
            offTrack_ = t;
        }
    }
}

void KeySurface::releaseAll(Studio& s) {
    if (viaPerformer_) {
        // The arpeggio lets go of the whole set at once.
        if (orderCount_ > 0 && track_ >= 0) s.engine.performNotes(track_, nullptr, 0, 0.f, false);
        orderCount_ = 0;
        viaPerformer_ = false;
        for (int n = 0; n < 128; ++n) count_[n] = 0;
    }
    for (int k = 0; k < kKeys; ++k) {
        if (sounding_[k]) noteOff(s, keyNote_[k]);
        sounding_[k] = false;
        down_[k] = false;
    }
    for (int n = 0; n < 128; ++n) {
        if (count_[n] > 0 && track_ >= 0) s.engine.noteOff(track_, n);
        count_[n] = 0;
    }
    sustain_ = false;
    const int t = perfTrack_ >= 0 ? perfTrack_ : s.focus();
    if (bend_ != 0.f) s.engine.setBend(t, 0.f);
    if (mod_ != 0.f) s.engine.setMod(t, 0.f);
    bend_ = mod_ = 0.f;
    offX_ = offY_ = 0.f;
    sendOffsets(s, false);
}

}  // namespace nr
