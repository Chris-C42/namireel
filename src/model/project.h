// SPDX-License-Identifier: GPL-3.0-or-later
// The project's data. Plain structs; see DESIGN.md section 6.
//
// The Arrangement is immutable once built: an edit makes a new Arrangement that shares every
// unchanged TrackLane and Clip with the old one, and undo history is a list of Arrangements.
// Sounds, strips, and the master sit beside it and change in place without history steps.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/types.h"
#include "model/kit.h"
#include "model/motion.h"
#include "model/perform.h"
#include "model/phrase.h"
#include "model/toy.h"

namespace nr {

using TakeId = uint32_t;   // 0 = none

// ---- notes and clips (positions in ticks, kPPQ per quarter note) ----

struct Note {
    int32_t start = 0;          // from the clip's start
    int32_t length = kPPQ / 4;
    uint8_t pitch = 60;         // MIDI note; for drum clips, the pad's note
    uint8_t velocity = 100;     // 1..127
    uint8_t chance = 100;       // percent
    uint8_t ratchet = 1;        // repeats inside the note's length
    int16_t micro = 0;          // timing offset in ticks, applied on playback
    bool glide = false;         // slide into the next note
    bool fixed = false;         // plays as written even where its clip follows the chords (wave 12)
};

struct AutoPoint {
    int32_t tick = 0;           // from the clip's start
    float value = 0.f;          // normalised
};

// One automated parameter inside a clip (model/automation.h). Values are linear between points.
struct AutoLane {
    uint8_t slot = 0;           // SoundSlot (core/slots.h): 0 instrument, 1 FX 1, 2 FX 2, 3 mod A, 4 mod B
    uint8_t param = 0;          // paramIndex()
    std::vector<AutoPoint> points;   // sorted by tick
    bool curve = false;         // a move, recorded or drawn. False: a pattern's step locks (model/pattern.h),
                                // or a lane from before wave 11
    bool hold = false;          // a selector's: each value lasts until the next point
    std::string module;         // the module the move was made for, and sleeps without; "" plays with any
};

// A point's value where a pattern clip's step has no lock (model/pattern.h): the parameter
// keeps the sound's own value there. Anywhere else a lane with this value leaves its parameter
// alone for as long as the value lasts. It is the one value outside 0..1 a lane may hold; any
// other is brought inside.
constexpr float kNoLock = -2.f;

struct Chord {
    int8_t degree = 0;          // 0..6 in the tape's scale
    uint8_t quality = 0;        // 0 = diatonic; other values name an override (see model/music.h)
    uint8_t extensions = 0;     // bits: 1 = 6, 2 = 7, 4 = maj7, 8 = 9
    int8_t voicing = 0;         // steps up or down the voicing ladder
    int8_t octave = 0;
    int8_t nudge[4] = {0, 0, 0, 0};   // per-voice semitone offsets from the clock-face editor
};

// How a clip's notes move with the chord lane (model/chord_follow.h). Drum clips never do.
enum class FollowMode : uint8_t {
    Off = 0,    // as written
    Root = 1,   // the whole clip shifts with the chord's root and keeps its shape
    Close = 2   // each note goes to the nearest place the new chord has for it
};
constexpr int kFollowModes = 3;

// The chord a following clip's notes were written against, with the key they were written in, so
// that a change of the tape's key moves the clip as a change of chord does.
struct ChordRef {
    Chord chord;
    uint8_t root = 0;
    uint8_t scale = 0;
};

struct Clip {
    uint32_t id = 0;
    int64_t start = 0;          // on the tape
    int64_t length = 0;
    int32_t loopLength = 0;     // when > 0 and < length, the first loopLength ticks repeat
    FollowMode follow = FollowMode::Off;   // the chord lane moves its notes (wave 12)
    ChordRef written;           // ... from this chord; means nothing while `follow` is off
    bool drum = false;          // shown as a drum grid
    uint8_t steps = 0;          // a pattern (model/pattern.h): its loop is this many steps; 0 = not one
    std::vector<Note> notes;    // sorted by start
    std::vector<AutoLane> lanes;
    ToyPtr toy;                 // a sequencer toy (model/toy_clip.h), its pass loopLength long: it makes
                                // the notes, and `notes` stays empty. Null for any other clip
};

// ---- audio on tape (positions in frames at kSampleRate) ----

struct Region {
    uint32_t id = 0;
    TakeId take = 0;
    int64_t start = 0;          // on the tape
    int64_t offset = 0;         // into the take
    int64_t length = 0;
    float gain = 1.f;
    bool reversed = false;
};

// One track's contents. Clips never overlap each other; regions never overlap each other.
// A clip and a region may cover the same stretch of tape, and both play.
struct TrackLane {
    std::vector<std::shared_ptr<const Clip>> clips;   // sorted by start
    std::vector<Region> regions;                      // sorted by start
};

// ---- the chord lane ----

struct ChordEvent {
    int64_t start = 0;          // ticks
    int64_t length = 0;
    Chord chord;
};

// ---- the undoable part ----

struct Arrangement {
    double bpm = 120.0;
    uint8_t sigNum = 4, sigDen = 4;
    uint8_t root = 0;           // 0 = C
    uint8_t scale = 0;          // index into the scale table (model/music.h); 0 = major
    float swing = 0.f;          // 0..1
    std::string machine = "nami.clean";   // tape machine id
    // How strongly the machine's character is applied: 0 (next to clean) .. 2 (twice as strong);
    // 1 is the machine as designed (wave 6). One amount per tape, whatever the machine.
    float character = 1.f;

    bool loop = false;
    int64_t loopIn = 0;         // ticks
    int64_t loopOut = 0;

    std::array<std::shared_ptr<const TrackLane>, kTracks> tracks;   // never null in a valid arrangement
    std::vector<ChordEvent> chords;    // sorted by start; the chord lane
    std::vector<Chord> progression;    // the kept chords
    std::vector<int64_t> markers;      // places to jump to, in ticks: ascending, no two the same
};

using ArrangementPtr = std::shared_ptr<const Arrangement>;

// ---- the part that changes without history ----

struct ModuleState {
    std::string id;             // module id; empty = empty slot
    std::array<float, kParamsPerModule> params{};   // normalised
    bool on = true;
    // How far the sound's modulation source moves each parameter, -1..1; 0 = not at all.
    // Used in the instrument and effect slots of a Sound (engines/module.h, Modulator).
    std::array<float, kParamsPerModule> depth{};
    // The same for the sound's second source, B. Also used in source A's own slot (Sound::mod):
    // there it is how far B moves A's parameters. Nothing moves B.
    std::array<float, kParamsPerModule> depthB{};
    // The sample a sampler's `sample` parameter is pinned to, by name (nami.drift, wave 6): the
    // name wins over the slot number while the parameter stays on the slot it was pinned at, so
    // the sound keeps its sample when the library's order changes, and any sample in the library
    // can be played, not only the first 32. Empty: whatever the slot holds, as before.
    std::string sample;
    // A sample kit's pads (nami.flotsam, model/kit.h); null for every other module.
    KitPtr kit;
    // A recorded stick gesture (nami.tiller, model/motion.h); null for every other module.
    MotionPtr motion;
};

enum class PlaySurface : uint8_t { Keys = 0, Pads = 1, Chords = 2, Wheel = 3 };

struct Sound {
    std::string name;
    ModuleState instrument;
    std::array<ModuleState, 2> fx;
    ModuleState mod;
    ModuleState modB;           // the second modulation source; empty in tapes and patches made before it
    int8_t octave = 0;          // play-surface octave offset
    PlaySurface surface = PlaySurface::Keys;
    PerformSettings perform;    // strum, arpeggio, latch: how this track is played live (model/perform.h)
};

// A quick slot (wave 11): a whole sound put by for a track, to be switched to while playing.
// Eight a track, kept with the tape. A slot holds the sound itself and not a patch's name, so a
// tape sounds the same on another device, and after the patch it came from has been changed or
// deleted. Null: an empty slot. Its `surface` and `perform` are not used: they are how a track
// is played, which stays with the track.
constexpr int kQuickSlots = 8;
using SoundPtr = std::shared_ptr<const Sound>;
using QuickSlotRow = std::array<SoundPtr, kQuickSlots>;

struct Strip {
    float level = 0.75f;        // 0..1
    float pan = 0.5f;           // 0 left, 1 right
    float send[2] = {0.f, 0.f};
    bool mute = false;
    bool solo = false;
};

// The scales of these values are in audio/master_chain.h. Every default leaves the sound alone.
struct Master {
    ModuleState fx;
    std::array<ModuleState, 2> sendFx;
    float eq[4] = {0.5f, 0.5f, 0.5f, 0.5f};   // low shelf, mid bell, high shelf (0.5 = 0 dB), bell frequency (0.5 = 1 kHz)
    float drive = 0.f;                         // not used yet
    float comp[5] = {0.75f, 0.f, 0.5f, 0.5f, 0.f};   // threshold, ratio (0 = 1:1, off), attack, release, make-up
    float sendReturn[2] = {0.75f, 0.75f};     // the level sends A and B come back at; 0.75 is unity
    float level = 0.8f;
};

struct Project {
    std::string name = "untitled";
    ArrangementPtr arrangement;            // never null
    std::array<Sound, kTracks> sounds;
    std::array<QuickSlotRow, kTracks> quick;   // each track's quick slots; no part of what is heard
    std::array<PhraseTakes, kTracks> phrases;  // each track's phrase takes (model/phrase.h); live playing only
    std::array<Strip, kTracks> strips;
    Master master;
    int focusTrack = 0;
    float tapeRate = 1.f;                  // tape speed, kMinTapeRate..kMaxTapeRate
    float metronome = 0.f;                 // click level; 0 = off
    uint32_t nextId = 1;                   // for clips and regions
};

}  // namespace nr
