// SPDX-License-Identifier: GPL-3.0-or-later
// The chord surface (DESIGN.md section 7, "Play" and "Keep"). On a synth track whose surface is
// chords, the eight PLAY buttons play the chords of the tape's key and scale, in the order Down,
// Left, Up, Right, B, Y, X, A: the seven degrees and the octave (model/chord_play.h).
//
//   - The free thumb's stick bends the chord's quality while it is held: the right stick for a
//     D-pad chord, the left for a face-button chord. A direction counts once the stick has held
//     it for kSettleSeconds; a press while the stick is still moving waits for it (no longer
//     than that), so a chord is never struck with the quality the stick passed through.
//   - The shoulders add extensions in any combination: L1 a sixth, R1 a seventh, L2 a major
//     seventh, R2 a ninth (L2 not while borrowing PLAY, where it is held to borrow).
//   - Bends and extensions also change a chord whose button is still down, as they change.
//   - L3 / R3 step the voicing down / up: of the sounding chord, and of every chord after it.
//     With voice leading on (the default), each chord takes the inversion closest to the last.
//     L3 and R3 together switch voice leading off ("fixed": every chord takes the voicing the
//     clicks have set) and on again; the first click's step is taken back.
//   - Latch (Select + Y) keeps a chord sounding after its button is let go, until the next.
//
// Select held is a second layer, shown on the hint bar's diamonds while it is held:
//   Select + Left / Right   the place in the progression list, back / on
//   Select + Down           sound the chord at the place, while held
//   Select + Up             tap: list mode, every button plays the list's next chord and steps on
//                           hold: the clock face on the chord at the place (ui/rooms/chord_clock.h)
//   Select + A              keep the sounding chord (or the last one) after the place
//   Select + X              replace the chord at the place with it
//   Select + B (hold)       delete the chord at the place: half a second, with a ring
//   Select + Y              latch on / off
//   Select + L3 / R3        octave down / up (also the perform page's octave cell)
// Select + L1 / R1 (both surfaces: the Desk) switch the track between keys and chords, and
// Select + L2 turns the arpeggio on and off (PerformPage::toggleArp).
//
// Notes reach the instrument through the audio thread's performer (audio/performer.h), which
// strums or arpeggiates them as the track's perform settings say.
#pragma once

#include <vector>

#include "gfx/canvas.h"
#include "model/chord_play.h"
#include "ui/kit/chrome.h"
#include "ui/kit/hold.h"
#include "ui/rooms/room.h"

namespace nr {

class ChordSurface {
public:
    static constexpr float kVelocity = 0.8f;
    static constexpr double kSettleSeconds = 0.06;
    static constexpr int kKeys = 8;

    // The focused track plays chords: its surface is chords and its instrument no drum module.
    static bool on(const Studio& s);
    // Select + L1 / R1: the focused track's surface, keys or chords. Drum tracks keep their pads.
    static void stepSurface(Studio& s, int dir);

    // A PLAY button edge while on(s), after the room has had first refusal. `room` is told what
    // each button played (NOTES writes it in step entry).
    void edge(Studio& s, const BtnEvent& e, Room& room);
    // Once a frame in PLAY while on(s). `axes` (lx, ly, rx, ry) when the sticks are the
    // surface's, nullptr when the room has them (both then read as at rest).
    void sticks(Studio& s, const float* axes);
    // Once a frame: a press waiting for its stick, bends and extensions changing a held chord,
    // the delete hold, and the list's place kept inside the list after an undo.
    void update(Studio& s, Room& room);
    // Every chord off, and every button forgotten: the mode, the room, the track, or the
    // surface changed under it.
    void releaseAll(Studio& s);
    // The place in the list, set from outside (the clock face, which walks the list too).
    void setPlace(int place) { place_ = cue_ = place < 0 ? 0 : place; }
    // Another tape: the place in its list and the last chord are forgotten.
    void forget();
    // L2 went down with Select held (the arpeggio's switch, ui/rooms/desk.cpp): it adds no major
    // seventh until it is let go.
    void muteL2() { l2Muted_ = true; }

    // ---- drawing ----
    void playKeys(const Studio& s, kit::PlayKeys& keys) const;
    void hints(const Studio& s, std::vector<kit::Hint>& out) const;
    // A band across the foot of the scene: the sounding chord's full name and notes, and the
    // progression list with its place. It shows in full for kBannerSeconds after each change
    // (a strike, a bend, an extension, a voicing or octave step, anything on the Select layer)
    // and while Select is held, then fades out over kBannerFadeSeconds so the scene shows.
    static constexpr double kBannerSeconds = 1.0;
    static constexpr double kBannerFadeSeconds = 0.33;
    void drawBanner(Canvas& c, const Studio& s) const;
    // 1 in full, 0 gone.
    float bannerAlpha(const Studio& s) const;
    // Shows it afresh (the surface has just been switched on).
    void showBanner(const Studio& s) { shownAt_ = s.time; }

    // ---- for tests ----
    bool sounding() const { return sounding_; }
    bool latched() const { return sounding_ && latched_; }
    bool haveChord() const { return haveChord_; }
    const Chord& chord() const { return chord_; }   // sounding, or the last one played
    int noteCount() const { return noteCount_; }
    const int* notes() const { return notes_; }
    int place() const { return place_; }
    bool listMode() const { return list_; }
    bool waiting() const { return pendingKey_ >= 0; }
    ChordBend bend(int stick) const { return bendOfDirection(stick_[stick & 1].settled); }
    // The chord a button would play now, as the hint bar names it.
    Chord chordFor(const Studio& s, int key) const;

private:
    struct Stick {
        int raw = -1;          // the direction now (-1 at rest)
        double since = 0.0;    // when it last changed
        int settled = -1;      // the direction once it has held kSettleSeconds
    };
    enum { kDelete = 1, kShape = 2 };

    static int freeStick(int key) { return key < 4 ? 1 : 0; }   // D-pad: right stick; face: left
    uint8_t shoulders(const Studio& s) const;
    bool l2(const Studio& s) const;   // L2 adds its major seventh now
    int cueIndex(const Studio& s) const;
    void press(Studio& s, int key, Room& room);
    void release(Studio& s, int key, Room& room);
    void strike(Studio& s, int key, Room& room, ChordBend bend);
    void sound(Studio& s, const Chord& c, bool strike);
    void silence(Studio& s);
    void restate(Studio& s);   // the held chord again, with the bend and extensions of now
    void layerPress(Studio& s, int key);
    void layerRelease(Studio& s, int key);
    void voicingStep(Studio& s, int dir);
    void octaveStep(Studio& s, int dir);
    void followOctave(Studio& s);   // the last chord follows the track's octave, wherever it changed
    void undoClick(Studio& s);      // takes back what the first of two clicks together did
    void toggleLead(Studio& s);
    void toggleList(Studio& s);
    void keep(Studio& s, bool replace);
    void removePlace(Studio& s);
    void drawKeyboard(Canvas& c, float x, float y, int step, bool outlines) const;
    void drawBannerBody(Canvas& c, const Studio& s, bool full) const;   // full: not fading

    Stick stick_[2];
    bool owned_ = true;            // the sticks were the surface's last frame
    bool l2Muted_ = false;         // L2 is held from turning the arpeggio: no major seventh

    bool down_[kKeys] = {};        // buttons held as chords
    bool layerDown_[kKeys] = {};   // buttons held as Select-layer commands
    int heldKey_ = -1;             // the button whose chord is sounding; -1 when latched or silent
    int pendingKey_ = -1;          // a press waiting for its stick to settle
    double pendingAt_ = 0.0;
    int keyNotes_[kKeys][kMaxChordNotes] = {};   // what each button's press told the room
    int keyNoteCount_[kKeys] = {};

    bool sounding_ = false;
    bool latched_ = false;         // only the latch holds it on
    bool auditioning_ = false;     // Select + Down is sounding the place
    int track_ = -1;               // where it sounds
    int refTrack_ = -1;            // the track the last chord belongs to
    Chord base_;                   // the held chord before its bend and the shoulders
    ChordBend bendUsed_ = ChordBend::None;
    uint8_t extUsed_ = 0;
    Chord chord_;                  // sounding, or the last played
    bool haveChord_ = false;
    int notes_[kMaxChordNotes] = {};
    int noteCount_ = 0;
    int offset_ = 0;               // the voicing of a chord with nothing to lead from, or leading off
    int octave_ = 0;               // the track octave base_ and chord_ were made at
    // What a stick click did, kept while it is held: the other click pressed meanwhile makes
    // the pair, which takes this back and switches lead / fixed instead.
    struct Click {
        bool valid = false;
        int offset = 0;
        Chord base, chord;
        int octave = 0;
    };
    Click click_;

    double shownAt_ = -100.0;      // the banner's last change (Studio::time)

    int place_ = 0;                // the progression list's place
    int cue_ = 0;                  // list mode: the entry the next press plays
    bool list_ = false;
    kit::Hold hold_;
};

}  // namespace nr
