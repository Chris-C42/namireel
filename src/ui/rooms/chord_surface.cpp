// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/chord_surface.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "model/edit.h"
#include "ui/kit/draw.h"
#include "ui/rooms/edits.h"
#include "ui/rooms/key_surface.h"

namespace nr {

namespace {

// What the eight buttons do with Select held, in play order (Down, Left, Up, Right, B, Y, X, A).
const char* const kLayerNames[8] = {"PLAY", "PREV", "LIST", "NEXT", "DEL", "LATCH", "REPL", "KEEP"};
enum LayerKey { kAudition = 0, kPrev = 1, kList = 2, kNext = 3, kDelKey = 4, kLatch = 5, kReplace = 6, kKeep = 7 };

const Sound& focusSound(const Studio& s) { return s.doc.project().sounds[size_t(s.focus())]; }

std::string nameOf(const Chord& c, const Studio& s) { return chordName(c, s.arr().root, s.arr().scale); }

}  // namespace

// ---- which surface ----

bool ChordSurface::on(const Studio& s) {
    return focusSound(s).surface == PlaySurface::Chords && !KeySurface::pads(s);
}

void ChordSurface::stepSurface(Studio& s, int dir) {
    const int t = s.focus();
    if (KeySurface::pads(s)) {
        s.say("drums play pads");
        return;
    }
    // Two surfaces for now, so either way goes to the other one.
    (void)dir;
    const bool chords = focusSound(s).surface == PlaySurface::Chords;
    s.doc.setSoundSurface(t, chords ? PlaySurface::Keys : PlaySurface::Chords);
    char buf[32];
    std::snprintf(buf, sizeof buf, "track %d: %s", t + 1, chords ? "keys" : "chords");
    s.say(buf);
}

// ---- what a button plays ----

uint8_t ChordSurface::shoulders(const Studio& s) const {
    // L2 held to borrow PLAY from EDIT is not a seventh, nor an L2 that turned the arpeggio.
    return shoulderExtensions(s.isHeld(Btn::L1), s.isHeld(Btn::R1), l2(s), s.isHeld(Btn::R2));
}

bool ChordSurface::l2(const Studio& s) const { return s.isHeld(Btn::L2) && s.in.play && !l2Muted_; }

int ChordSurface::cueIndex(const Studio& s) const {
    const int n = int(s.arr().progression.size());
    return n > 0 ? clamp(cue_, 0, n - 1) : -1;
}

Chord ChordSurface::chordFor(const Studio& s, int key) const {
    const Arrangement& a = s.arr();
    const ChordBend bend = bendOfDirection(stick_[freeStick(key)].settled);
    const int cue = list_ ? cueIndex(s) : -1;
    if (cue >= 0) return bentChord(a.progression[size_t(cue)], bend, shoulders(s), a.root, a.scale);
    Chord c = playedChord(chordButtonDegree(key, scaleSize(a.scale)), bend, shoulders(s), a.root, a.scale);
    c.octave = focusSound(s).octave;
    return c;
}

// ---- sound ----

void ChordSurface::sound(Studio& s, const Chord& c, bool strike) {
    const Arrangement& a = s.arr();
    chord_ = c;
    haveChord_ = true;
    noteCount_ = chordNotes(c, a.root, a.scale, notes_);
    track_ = refTrack_ = s.focus();
    octave_ = focusSound(s).octave;
    shownAt_ = s.time;   // a strike, a bend, an extension, a voicing or octave step: the banner shows
    s.engine.performNotes(track_, notes_, noteCount_, kVelocity, strike);
    sounding_ = true;
    ++s.chordPlayed.serial;
    s.chordPlayed.sounding = true;
    s.chordPlayed.strike = strike;
    s.chordPlayed.track = track_;
    s.chordPlayed.chord = c;
}

void ChordSurface::silence(Studio& s) {
    if (sounding_ && track_ >= 0) s.engine.performNotes(track_, nullptr, 0, 0.f, false);
    sounding_ = false;
    s.chordPlayed.sounding = false;
    latched_ = false;
    auditioning_ = false;
    heldKey_ = -1;
}

void ChordSurface::strike(Studio& s, int key, Room& room, ChordBend bend) {
    const Arrangement& a = s.arr();
    const uint8_t ext = shoulders(s);
    const int cue = list_ ? cueIndex(s) : -1;
    if (list_ && cue < 0) s.say("the list is empty: Select + A keeps a chord");
    if (cue >= 0) {
        // List mode: the kept chord as it was kept, voicing and all, and the list steps on.
        base_ = a.progression[size_t(cue)];
        place_ = cue;
        cue_ = (cue + 1) % int(a.progression.size());
    } else {
        base_ = Chord();
        base_.degree = int8_t(chordButtonDegree(key, scaleSize(a.scale)));
        base_.octave = focusSound(s).octave;
        Chord c = bentChord(base_, bend, ext, a.root, a.scale);
        if (focusSound(s).perform.lead && haveChord_ && refTrack_ == s.focus() && noteCount_ > 0) {
            // The inversion closest to what sounded last, searched an octave or so either way.
            int prev[kMaxChordNotes];
            for (int i = 0; i < noteCount_; ++i) prev[i] = notes_[i];
            int notes[kMaxChordNotes];
            const int n = chordNotes(c, a.root, a.scale, notes);
            base_.voicing = int8_t(leadVoicing(c, a.root, a.scale, prev, noteCount_, chord_.voicing, std::max(4, n + 1)));
        } else {
            base_.voicing = int8_t(clamp(offset_, -kMaxVoicingSteps, kMaxVoicingSteps));
        }
    }
    bendUsed_ = bend;
    extUsed_ = ext;
    sound(s, bentChord(base_, bend, ext, a.root, a.scale), true);
    heldKey_ = key;
    latched_ = false;
    auditioning_ = false;
    // NOTES step entry writes what each button played.
    keyNoteCount_[key] = noteCount_;
    for (int i = 0; i < noteCount_; ++i) {
        keyNotes_[key][i] = notes_[i];
        room.played(s, key, notes_[i], true);
    }
}

void ChordSurface::restate(Studio& s) {
    const Arrangement& a = s.arr();
    sound(s, bentChord(base_, bendUsed_, extUsed_, a.root, a.scale), false);
}

// ---- buttons ----

void ChordSurface::press(Studio& s, int key, Room& room) {
    // A press already waiting goes first, as it is.
    if (pendingKey_ >= 0 && pendingKey_ != key) {
        const int k = pendingKey_;
        pendingKey_ = -1;
        strike(s, k, room, bendOfDirection(stick_[freeStick(k)].raw));
    }
    down_[key] = true;
    const Stick& st = stick_[freeStick(key)];
    // Where the free stick points this very moment: if that is not where it has settled, it is
    // on its way somewhere, and the chord waits for it.
    int now = st.settled;
    if (owned_) {
        const float x = freeStick(key) == 0 ? s.in.lx : s.in.rx, y = freeStick(key) == 0 ? s.in.ly : s.in.ry;
        now = stickDirection(x, y, st.raw);
    }
    if (now != st.settled) {
        pendingKey_ = key;
        pendingAt_ = s.time;
        return;
    }
    strike(s, key, room, bendOfDirection(st.settled));
}

void ChordSurface::release(Studio& s, int key, Room& room) {
    if (!down_[key]) return;
    down_[key] = false;
    if (key == pendingKey_) {
        pendingKey_ = -1;
        strike(s, key, room, bendOfDirection(stick_[freeStick(key)].raw));
    }
    for (int i = 0; i < keyNoteCount_[key]; ++i) room.played(s, key, keyNotes_[key][i], false);
    keyNoteCount_[key] = 0;
    if (key != heldKey_) return;   // a chord the next one already replaced
    heldKey_ = -1;
    if (focusSound(s).perform.latch) {
        latched_ = true;
        return;
    }
    silence(s);
}

void ChordSurface::edge(Studio& s, const BtnEvent& e, Room& room) {
    const Btn b = e.button;
    const int key = KeySurface::keyOf(b);
    const bool select = s.isHeld(Btn::Select);
    if (key >= 0) {
        if (e.down) {
            if (select) {
                layerDown_[key] = true;
                layerPress(s, key);
            } else {
                press(s, key, room);
            }
        } else if (layerDown_[key]) {
            layerDown_[key] = false;
            layerRelease(s, key);
        } else {
            release(s, key, room);
        }
        return;
    }
    if (!e.down) return;
    if (b == Btn::L3 || b == Btn::R3) {
        const int dir = b == Btn::L3 ? -1 : 1;
        if (s.isHeld(b == Btn::L3 ? Btn::R3 : Btn::L3)) {
            // Both clicks together: voicing lead or fixed. The step the first click made is
            // taken back, so the pair changes nothing else.
            undoClick(s);
            toggleLead(s);
            return;
        }
        click_.valid = true;
        click_.offset = offset_;
        click_.base = base_;
        click_.chord = chord_;
        click_.octave = focusSound(s).octave;
        if (select) octaveStep(s, dir);
        else voicingStep(s, dir);
    }
    // The shoulders are read as held state: update() sees them change.
}

void ChordSurface::undoClick(Studio& s) {
    if (!click_.valid) return;
    click_.valid = false;
    offset_ = click_.offset;
    if (focusSound(s).octave != click_.octave) {
        s.doc.setSoundOctave(s.focus(), click_.octave);
        octave_ = click_.octave;
    }
    if (!haveChord_) return;
    const Arrangement& a = s.arr();
    base_ = click_.base;
    chord_ = click_.chord;
    if (sounding_) restate(s);
    else noteCount_ = chordNotes(chord_, a.root, a.scale, notes_);
}

void ChordSurface::toggleLead(Studio& s) {
    PerformSettings p = focusSound(s).perform;
    p.lead = !p.lead;
    s.doc.setSoundPerform(s.focus(), p);
    s.say(p.lead ? "voicing: lead" : "voicing: fixed");
}

void ChordSurface::layerPress(Studio& s, int key) {
    const Arrangement& a = s.arr();
    const int n = int(a.progression.size());
    PerformSettings p = focusSound(s).perform;
    char buf[64];
    switch (key) {
    case kPrev:
    case kNext:
        if (n == 0) {
            s.say("the list is empty: Select + A keeps a chord");
            break;
        }
        place_ = clamp(place_ + (key == kNext ? 1 : -1), 0, n - 1);
        cue_ = place_;
        break;
    case kAudition:
        if (n == 0) {
            s.say("the list is empty: Select + A keeps a chord");
            break;
        }
        place_ = clamp(place_, 0, n - 1);
        base_ = a.progression[size_t(place_)];
        bendUsed_ = ChordBend::None;
        extUsed_ = 0;
        sound(s, base_, true);
        heldKey_ = -1;
        latched_ = false;
        auditioning_ = true;
        break;
    case kList:
        // The tap is list mode (layerRelease); held, the clock face opens on the chord at the place.
        if (n > 0) hold_.begin(kShape, s.time);
        else toggleList(s);
        break;
    case kKeep: keep(s, false); break;
    case kReplace: keep(s, true); break;
    case kDelKey:
        if (n == 0) {
            s.say("the list is empty");
            break;
        }
        hold_.begin(kDelete, s.time);
        break;
    case kLatch:
        p.latch = !p.latch;
        s.doc.setSoundPerform(s.focus(), p);
        if (!p.latch && latched_) silence(s);
        std::snprintf(buf, sizeof buf, "latch: %s", p.latch ? "on" : "off");
        s.say(buf);
        break;
    default: break;
    }
}

void ChordSurface::layerRelease(Studio& s, int key) {
    if (key == kAudition && auditioning_) {
        if (focusSound(s).perform.latch) latched_ = true;
        else silence(s);
        auditioning_ = false;
    } else if (key == kDelKey) {
        if (hold_.release() == kDelete) s.say("hold to delete");
    } else if (key == kList && hold_.down() == kShape) {
        if (hold_.release() == kShape) toggleList(s);
    }
}

void ChordSurface::toggleList(Studio& s) {
    const int n = int(s.arr().progression.size());
    list_ = !list_;
    cue_ = clamp(place_, 0, n > 0 ? n - 1 : 0);
    if (list_ && n == 0) s.say("list: on, but it is empty");
    else s.say(list_ ? "list: the buttons play it in order" : "list: off");
}

void ChordSurface::voicingStep(Studio& s, int dir) {
    shownAt_ = s.time;
    offset_ = clamp(offset_ + dir, -8, 8);
    if (!haveChord_) {
        s.say(dir > 0 ? "voicing up" : "voicing down");
        return;
    }
    const Arrangement& a = s.arr();
    const int v = clamp(int(chord_.voicing) + dir, -kMaxVoicingSteps, kMaxVoicingSteps);
    // A chord shaped on the clock keeps its shape: each nudge goes with the note it moves.
    base_ = withVoicing(base_, a.root, a.scale, v);
    chord_ = withVoicing(chord_, a.root, a.scale, v);
    if (sounding_) {
        restate(s);
    } else {
        // Nothing sounds: the next chord leads from here.
        noteCount_ = chordNotes(chord_, a.root, a.scale, notes_);
    }
    s.say(dir > 0 ? "voicing up" : "voicing down");
}

void ChordSurface::octaveStep(Studio& s, int dir) {
    const int t = s.focus();
    const int was = focusSound(s).octave;
    const int oct = clamp(was + dir, -3, 3);
    if (oct == was) {
        s.say(dir > 0 ? "octave: as high as it goes" : "octave: as low as it goes");
        return;
    }
    s.doc.setSoundOctave(t, oct);
    followOctave(s);
    char buf[24];
    std::snprintf(buf, sizeof buf, oct == 0 ? "octave 0" : "octave %+d", oct);
    s.say(buf);
}

void ChordSurface::followOctave(Studio& s) {
    const int oct = focusSound(s).octave;
    if (oct == octave_) return;
    const int d = oct - octave_;
    octave_ = oct;
    if (!haveChord_ || refTrack_ != s.focus()) return;
    // The sounding (or last) chord moves with the track's octave, wherever it was changed:
    // Select + L3 / R3, or the perform page's octave cell.
    const Arrangement& a = s.arr();
    base_.octave = int8_t(base_.octave + d);
    chord_.octave = int8_t(chord_.octave + d);
    if (sounding_) restate(s);
    else noteCount_ = chordNotes(chord_, a.root, a.scale, notes_);
}

// ---- the progression list ----

void ChordSurface::keep(Studio& s, bool replace) {
    const Arrangement& a = s.arr();
    const int n = int(a.progression.size());
    if (!haveChord_) {
        s.say("play a chord first");
        return;
    }
    if (replace && n == 0) {
        s.say("nothing to replace: the list is empty");
        return;
    }
    std::vector<Chord> list = a.progression;
    std::string label;
    int at = 0;
    if (replace) {
        at = clamp(place_, 0, n - 1);
        list[size_t(at)] = chord_;
        label = "replace with " + nameOf(chord_, s);
    } else {
        at = n == 0 ? 0 : clamp(place_, 0, n - 1) + 1;
        list.insert(list.begin() + at, chord_);
        label = "keep " + nameOf(chord_, s);
    }
    if (!s.commit(label.c_str(), setProgression(a, list))) return;
    place_ = at;
    cue_ = place_;
    char buf[48];
    std::snprintf(buf, sizeof buf, "%s: %d / %d", replace ? "replaced" : "kept", place_ + 1, int(list.size()));
    s.say(buf);
}

void ChordSurface::removePlace(Studio& s) {
    const Arrangement& a = s.arr();
    const int n = int(a.progression.size());
    if (n == 0) return;
    const int at = clamp(place_, 0, n - 1);
    std::vector<Chord> list = a.progression;
    const std::string label = "delete " + nameOf(list[size_t(at)], s);
    list.erase(list.begin() + at);
    if (!s.commit(label.c_str(), setProgression(a, list))) return;
    place_ = clamp(at, 0, std::max(0, int(list.size()) - 1));
    cue_ = place_;
    s.say(label);
}

// ---- each frame ----

void ChordSurface::sticks(Studio& s, const float* axes) {
    owned_ = axes != nullptr;
    for (int i = 0; i < 2; ++i) {
        Stick& k = stick_[i];
        const int d = axes ? stickDirection(axes[i * 2], axes[i * 2 + 1], k.raw) : -1;
        if (d != k.raw) {
            k.raw = d;
            k.since = s.time;
        }
        if (k.settled != k.raw && s.time - k.since >= kSettleSeconds - 1e-9) k.settled = k.raw;
    }
}

void ChordSurface::update(Studio& s, Room& room) {
    if (l2Muted_ && !s.isHeld(Btn::L2)) l2Muted_ = false;
    // Select held (the list's layer): the banner stays, and its second counts from the release.
    if (s.isHeld(Btn::Select)) shownAt_ = s.time;
    if (!s.isHeld(Btn::L3) && !s.isHeld(Btn::R3)) click_.valid = false;
    const int n = int(s.arr().progression.size());
    place_ = clamp(place_, 0, n > 0 ? n - 1 : 0);
    cue_ = clamp(cue_, 0, n > 0 ? n - 1 : 0);
    if (refTrack_ != s.focus()) haveChord_ = false;   // voice leading starts afresh on another track
    followOctave(s);

    switch (hold_.update(s.time)) {
    case kDelete: removePlace(s); break;
    case kShape:
        s.clockAsked.of = ClockRequest::Of::Kept;
        s.clockAsked.at = place_;
        break;
    default: break;
    }
    if (!s.play || !on(s)) return;

    if (pendingKey_ >= 0) {
        const Stick& st = stick_[freeStick(pendingKey_)];
        if (st.raw == st.settled || s.time - pendingAt_ >= kSettleSeconds - 1e-9) {
            const int k = pendingKey_;
            pendingKey_ = -1;
            strike(s, k, room, bendOfDirection(st.raw));
        }
    }
    // A chord whose button is held follows the stick and the shoulders. Not while Select is
    // held: then the sticks and R2 belong to the perform page.
    if (heldKey_ >= 0 && down_[heldKey_] && sounding_ && !s.isHeld(Btn::Select)) {
        const ChordBend bend = bendOfDirection(stick_[freeStick(heldKey_)].settled);
        const uint8_t ext = shoulders(s);
        if (bend != bendUsed_ || ext != extUsed_) {
            bendUsed_ = bend;
            extUsed_ = ext;
            restate(s);
        }
    }
}

void ChordSurface::releaseAll(Studio& s) {
    silence(s);
    pendingKey_ = -1;
    for (int k = 0; k < kKeys; ++k) {
        down_[k] = false;
        layerDown_[k] = false;
        keyNoteCount_[k] = 0;
    }
    hold_.cancel();
}

void ChordSurface::forget() {
    place_ = cue_ = 0;
    list_ = false;
    haveChord_ = false;
    noteCount_ = 0;
    offset_ = 0;
    refTrack_ = -1;
    for (Stick& k : stick_) k = Stick();
}

// ---- the hint bar ----

void ChordSurface::playKeys(const Studio& s, kit::PlayKeys& keys) const {
    const Arrangement& a = s.arr();
    char buf[24];
    if (s.isHeld(Btn::Select)) {
        const bool latch = focusSound(s).perform.latch;
        for (int k = 0; k < kKeys; ++k) {
            keys.names[k] = kLayerNames[k];
            keys.held[k] = layerDown_[k] || (k == kList && list_) || (k == kLatch && latch);
        }
    } else {
        for (int k = 0; k < kKeys; ++k) {
            keys.names[k] = capChordName(chordFor(s, k), a.root, a.scale, buf, int(sizeof buf));
            keys.held[k] = down_[k];
        }
    }
    const int octave = focusSound(s).octave;
    if (octave == 0) std::snprintf(buf, sizeof buf, "0");
    else std::snprintf(buf, sizeof buf, "%+d", octave);
    keys.shiftName = "oct";
    keys.shiftText = buf;
    keys.sustain = false;
}

void ChordSurface::hints(const Studio& s, std::vector<kit::Hint>& out) const {
    using namespace kit;
    // In TAPE with a selection, a recording is a punch into it (app/recorder.h).
    const bool punch = s.room == RoomId::Tape && s.tapeSel.on;
    if (s.isHeld(Btn::Select)) {
        // The diamonds say what the eight buttons do; these are the rest.
        Hint shape = dpadHint(kArmUp, "list");   // its hold opens the clock face on the chord shown
        shape.held = "clock";
        shape.lit = hold_.down() == kShape;
        if (!s.arr().progression.empty()) out.push_back(shape);
        out.push_back(capHint2("L1", "R1", "keys"));
        out.push_back(capHint("L2", "arp on/off", focusSound(s).perform.arp != ArpMode::Off));   // lit while on
        out.push_back(capHint("R2", s.isHeld(Btn::R2) ? "row 2" : "more", s.isHeld(Btn::R2)));   // a tap: the page with the phrase and the lane
        out.push_back(stickHint(0.f, 0.f, "perform"));
        out.push_back(capHint2("L3", "R3", "octave"));
        Hint del = faceHint(4, "");   // B: its tap does nothing, its hold deletes
        del.held = "delete";
        del.lit = hold_.down() == kDelete;
        out.push_back(del);
        out.push_back(capHint("F2", "redo"));
        if (!s.rec.on) out.push_back(capHint("F1", recordHint(s, punch, true)));   // a take the other way
        return;
    }
    out.push_back(capHint2("L1", "R1", "+6 +7", s.isHeld(Btn::L1) || s.isHeld(Btn::R1)));
    out.push_back(capHint2("L2", "R2", "+M7 +9", l2(s) || s.isHeld(Btn::R2)));
    // The stick the held chord bends, else whichever is pushed.
    int dir = -1;
    if (heldKey_ >= 0) dir = stick_[freeStick(heldKey_)].settled;
    if (dir < 0) dir = stick_[1].settled >= 0 ? stick_[1].settled : stick_[0].settled;
    const float turn = float(dir) * 0.7853982f;
    out.push_back(stickHint(dir >= 0 ? std::sin(turn) : 0.f, dir >= 0 ? std::cos(turn) : 0.f,
                            dir >= 0 ? bendName(bendOfDirection(dir)) : "bend", dir >= 0));
    out.push_back(capHint2("L3", "R3", "voicing"));
    out.push_back(capHint("SELECT", "list"));
    out.push_back(capHint("START", s.transport ? "stop" : "play"));
    out.push_back(capHint("F1", recordHint(s, punch, false), s.rec.on));
}

// ---- the banner ----

void ChordSurface::drawKeyboard(Canvas& c, float x, float y, int step, bool outlines) const {
    const Theme& t = theme();
    // Three octaves from the C at or below the lowest note, moved up if the top would not fit.
    int lo = 48;
    if (noteCount_ > 0) {
        lo = notes_[0] - ((notes_[0] % 12) + 12) % 12;
        while (notes_[noteCount_ - 1] >= lo + 36 && lo + 12 <= notes_[0]) lo += 12;
    }
    const float ww = 16.f, wh = 64.f, bw = 10.f, bh = 40.f;
    static const int kWhite[7] = {0, 2, 4, 5, 7, 9, 11};
    static const int kBlackAfter[5] = {0, 1, 3, 4, 5};   // white keys with a black one to their right
    static const int kBlack[5] = {1, 3, 6, 8, 10};
    // The chord's notes are lit; an arpeggio's step sounding now is lit brighter than the rest.
    const Color lit = sounding_ && step < 0 ? t.neutral : kit::dim();
    auto colourOf = [&](int note, bool* on) {
        *on = note == step;
        for (int i = 0; i < noteCount_ && !*on; ++i) *on = notes_[i] == note;
        return note == step ? t.neutral : lit;
    };
    // The outlines of the keys not sounding go in one path each for the white and the black
    // keys: one draw call apiece instead of one a key. Not while the banner fades: see-through,
    // each key's outline would take three calls of its own, and hairlines fading out are not
    // missed.
    if (outlines) {
        c.beginPath();
        for (int o = 0; o < 3; ++o) {
            for (int w = 0; w < 7; ++w) {
                bool on = false;
                colourOf(lo + o * 12 + kWhite[w], &on);
                if (!on) c.roundedRect(x + ww * float(o * 7 + w) + 1.5f, y + 0.5f, ww - 3.f, wh - 1.f, 3.f);
            }
        }
        c.stroke(t.body, stroke::kHair);
    }
    for (int o = 0; o < 3; ++o) {
        for (int w = 0; w < 7; ++w) {
            bool on = false;
            const Color col = colourOf(lo + o * 12 + kWhite[w], &on);
            if (on) c.fillRoundedRect(x + ww * float(o * 7 + w) + 1.f, y, ww - 2.f, wh, 3.f, col);
        }
        for (int b = 0; b < 5; ++b) {
            const float kx = x + ww * float(o * 7 + kBlackAfter[b] + 1) - bw * 0.5f;
            bool on = false;
            const Color col = colourOf(lo + o * 12 + kBlack[b], &on);
            c.fillRoundedRect(kx, y, bw, bh, 2.f, on ? col : t.panel);
        }
    }
    if (outlines) {
        c.beginPath();
        for (int o = 0; o < 3; ++o) {
            for (int b = 0; b < 5; ++b) {
                bool on = false;
                colourOf(lo + o * 12 + kBlack[b], &on);
                const float kx = x + ww * float(o * 7 + kBlackAfter[b] + 1) - bw * 0.5f;
                if (!on) c.roundedRect(kx + 0.5f, y + 0.5f, bw - 1.f, bh - 1.f, 2.f);
            }
        }
        c.stroke(t.body, stroke::kHair);
    }
    // The C under the first octave, to read the register by.
    char buf[16];
    std::snprintf(buf, sizeof buf, "C%d", clamp(lo / 12 - 1, -1, 9));
    kit::caps(c, x + 1.f, y + wh + 18.f, buf, 11.f, kit::dim());
}

float ChordSurface::bannerAlpha(const Studio& s) const {
    if (s.isHeld(Btn::Select)) return 1.f;
    const double since = s.time - shownAt_;
    if (since < kBannerSeconds) return 1.f;
    const double fade = (since - kBannerSeconds) / kBannerFadeSeconds;
    return fade >= 1.0 ? 0.f : float(1.0 - fade);
}

void ChordSurface::drawBanner(Canvas& c, const Studio& s) const {
    // In full for a second after each change, then faded out so the scene shows.
    const float alpha = bannerAlpha(s);
    if (alpha <= 0.f) return;
    if (alpha < 1.f) {
        c.save();
        c.setAlpha(alpha);
        drawBannerBody(c, s, false);
        c.restore();
        return;
    }
    drawBannerBody(c, s, true);
}

void ChordSurface::drawBannerBody(Canvas& c, const Studio& s, bool full) const {
    const Theme& t = theme();
    const Rect sc = layout::kScene;
    const float h = 136.f, y = sc.bottom() - h;
    // Opaque: the scene's own colours must not show through and read as controls.
    c.fillRect(sc.x, y, sc.w, h, t.background);
    c.line(sc.x, y, sc.right(), y, t.body, stroke::kHair, Cap::Butt);
    const Arrangement& a = s.arr();
    const PerformSettings& p = focusSound(s).perform;
    char buf[48];

    // Left: the chord, and what is shaping it.
    const float x0 = layout::kMargin;
    float tx = x0;
    auto tag = [&](const char* text, bool on) {
        kit::caps(c, tx, y + 30.f, text, 12.f, on ? t.neutral : kit::dim());
        tx += kit::capsWidth(c, text, 12.f) + 14.f;
    };
    tag("chord", false);
    const ChordBend bend = bendUsed_;
    if (sounding_ && bend != ChordBend::None) {
        std::snprintf(buf, sizeof buf, "bend %s", bendName(bend));
        tag(buf, true);
    }
    if (p.latch) tag(latched() ? "latched" : "latch", latched());
    if (p.arp != ArpMode::Off) {
        std::snprintf(buf, sizeof buf, "arp %s", arpModeName(p.arp));
        tag(buf, true);
        tag(arpRateName(p.arpRate), true);
    } else if (p.strum != StrumMode::Off) {
        std::snprintf(buf, sizeof buf, "strum %s", strumModeName(p.strum));
        tag(buf, true);
    }
    tag(p.lead ? "voice leading" : "fixed voicing", false);   // L3 + R3 switches it
    if (haveChord_) fullChordName(chord_, a.root, a.scale, buf, int(sizeof buf));
    else std::snprintf(buf, sizeof buf, "-");
    kit::fitText(c, x0 - 4.f, y + 112.f, buf, Font::Light, 78.f, 352.f, sounding_ ? t.neutral : kit::dim(),
                 AlignLeft | AlignBaseline);

    // Middle: the notes on a keyboard, and an arpeggio's step as it sounds (the instrument
    // says which note it started last).
    int step = -1;
    if (sounding_ && p.arp != ArpMode::Off && track_ >= 0 && s.live.instrument[track_].voices > 0)
        step = s.live.instrument[track_].lastNote;
    drawKeyboard(c, 388.f, y + 28.f, step, full);

    // Right: the progression list.
    const float rx = 744.f;
    const int n = int(a.progression.size());
    // Short labels: a frame draws them without the heap.
    kit::caps(c, rx, y + 30.f, list_ ? "list mode" : "list", 12.f, list_ ? t.neutral : kit::dim());
    if (n == 0) {
        c.text(rx, y + 82.f, "empty", Font::Light, 34.f, kit::dim(), AlignLeft | AlignBaseline);
        kit::caps(c, rx, y + 114.f, "select+a keeps", 12.f, kit::dim());
    } else {
        const int at = clamp(place_, 0, n - 1);
        std::snprintf(buf, sizeof buf, "%d / %d", at + 1, n);
        c.text(rx, y + 82.f, buf, Font::Light, 34.f, t.neutral, AlignLeft | AlignBaseline);
        const float w = c.textWidth(buf, Font::Light, 34.f);
        capChordName(a.progression[size_t(at)], a.root, a.scale, buf, int(sizeof buf));
        kit::fitText(c, rx + w + 18.f, y + 82.f, buf, Font::Medium, 34.f, 256.f - w - 22.f, t.neutral,
                     AlignLeft | AlignBaseline);
        // Below: the delete ring while it fills; what the next press plays in list mode; or
        // the neighbours to step to, "< C" behind and "G >" ahead.
        char line[64], prev[24], next[24];
        prev[0] = next[0] = '\0';
        if (hold_.holding() == kDelete) {
            kit::holdRing(c, rx + 17.f, y + 108.f, hold_.progress(s.time), "delete");
        } else if (hold_.holding() == kShape) {
            kit::holdRing(c, rx + 17.f, y + 108.f, hold_.progress(s.time), "clock");
        } else if (list_) {
            capChordName(a.progression[size_t(clamp(cue_, 0, n - 1))], a.root, a.scale, next, int(sizeof next));
            std::snprintf(line, sizeof line, "next %s", next);
            kit::caps(c, rx, y + 114.f, line, 12.f, kit::dim());
        } else if (n > 1) {
            if (at > 0) capChordName(a.progression[size_t(at - 1)], a.root, a.scale, prev, int(sizeof prev));
            if (at + 1 < n) capChordName(a.progression[size_t(at + 1)], a.root, a.scale, next, int(sizeof next));
            if (prev[0]) {
                std::snprintf(line, sizeof line, "< %s", prev);
                kit::caps(c, rx, y + 114.f, line, 12.f, kit::dim());
            }
            if (next[0]) {
                std::snprintf(line, sizeof line, "%s >", next);
                kit::caps(c, rx + 120.f, y + 114.f, line, 12.f, kit::dim());
            }
        }
    }
}

}  // namespace nr
