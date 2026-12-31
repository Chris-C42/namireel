// SPDX-License-Identifier: GPL-3.0-or-later
// The PLAY surface: eight buttons, the shoulders, sustain, and the sticks as performance
// controls. Notes go to the focused track.
//
// Keys: on a synth the eight buttons are degrees of the tape's scale, laid out by the player's
// note layout (ui/rooms/prefs.h); L1 / R1 shift the octave. In the thirds layout R2 held
// moves every button up one degree for the notes struck while it is down.
// Pads: on a drum module (ModuleKind::Drum) the buttons are pads 1..8, MIDI notes 36..43, in
// the order Down, Left, Up, Right, B, Y, X, A whatever the note layout; R1 switches to pads
// 9..16 (notes 44..51) and L1 back.
// Arpeggio and phrase: when the track's perform settings have one (model/perform.h), the keys held
// go to the audio thread's performer as a set instead of straight to the instrument, from the first
// key that sounds until the last is let go.
#pragma once

#include <cstdint>
#include <string>

#include "ui/input.h"
#include "ui/rooms/studio.h"

namespace nr {

class KeySurface {
public:
    static constexpr int kKeys = 8;
    static constexpr float kVelocity = 0.8f;
    static constexpr int kBaseOctave = 4;
    static constexpr int kPadBase = 36;          // pad 1
    static constexpr int kPadBanks = 2;
    static constexpr float kBendRange = 2.f;     // semitones at full left-stick throw
    static constexpr float kOffsetRange = 0.35f; // right stick's reach on the page-0 blue and green

    // The key a button plays (0..7 in the order Down, Left, Up, Right, B, Y, X, A), or -1.
    static int keyOf(Btn b);
    static Btn buttonOf(int key);

    // True when the focused track's instrument is a drum module: the buttons are pads.
    static bool pads(const Studio& s);
    // The note a key plays now: by the tape's key, the sound's octave, and the note layout,
    // or the pad's note in the focused track's bank.
    int noteFor(const Studio& s, int key) const;
    // The same for the keys alone, bank 1 for pads.
    static int scaleNoteFor(const Studio& s, int key);
    // What the hint bar writes on a key: the note's name, or the pad's number.
    std::string label(const Studio& s, int key) const;

    // The chord on the chord lane at the playhead, when the focused track's keys are to show it
    // (PerformSettings::marks); null otherwise, and on pads.
    static const ChordEvent* laneChord(const Studio& s);
    // Which keys are notes of it now, in any octave: 0 no, 1 yes, 2 its root.
    void chordMarks(const Studio& s, uint8_t marks[kKeys]) const;

    void press(Studio& s, int key);
    void release(Studio& s, int key);
    void setSustain(Studio& s, bool on);
    // L1 (-1) / R1 (+1): the octave, -3..+3, stored in the sound; on pads, the bank.
    void shift(Studio& s, int dir);
    int padBank(int track) const { return bank_[track & 7]; }

    // Sticks, once per frame while PLAY is in effect.
    void sticks(Studio& s, float lx, float ly, float rx, float ry);
    // A snapshot replaces the engine's parameter values with the document's; put the right
    // stick's offsets back on top. Call after every snapshot.
    void reapplyOffsets(Studio& s);

    // Every sounding note off; bend, modulation, and offsets back to rest.
    void releaseAll(Studio& s);
    // Another tape: forget the banks.
    void forget();

    bool held(int key) const { return down_[key]; }
    // The note a key last started (what it is sounding, if it is).
    int noteOf(int key) const { return keyNote_[key & 7]; }
    bool sustain() const { return sustain_; }
    bool anySounding() const;
    int sounding() const;                        // notes the surface holds on (held or sustained)

private:
    void noteOn(Studio& s, int note);
    void noteOff(Studio& s, int note);
    void sendOffsets(Studio& s, bool force);
    bool holdOffset(Studio& s, int i, float off);
    void sendHeld(Studio& s, bool strike);

    int track_ = -1;              // where the sounding notes went
    bool viaPerformer_ = false;   // they go to the arpeggio as a set (audio/performer.h)
    int order_[kKeys] = {};       // ... the notes on, in the order they started
    int orderCount_ = 0;
    bool down_[kKeys] = {};
    int keyNote_[kKeys] = {};     // the note each key started
    bool sounding_[kKeys] = {};   // its note is on (held, or let go under sustain)
    uint8_t count_[128] = {};     // keys holding each note on
    bool sustain_ = false;
    int bank_[kTracks] = {};      // pads: 0 or 1, per track

    float bend_ = 0.f, mod_ = 0.f;
    int perfTrack_ = -1;                 // where bend and modulation went
    float offX_ = 0.f, offY_ = 0.f;      // right-stick offsets now
    int offTrack_ = -1;                  // the track they were sent to
    float sentX_ = -1.f, sentY_ = -1.f;  // values last sent
    // The offsets as a hand on the parameter (AudioEngine::holdParam): while F1 records them as a
    // move, or while a clip's move plays the parameter they are laid on.
    int holdTrack_[2] = {-1, -1};        // the track they are held on; -1: not held
    bool holdTaken_[2] = {false, false}; // ... for the recorder
    float holdSent_[2] = {0.f, 0.f};
};

}  // namespace nr
