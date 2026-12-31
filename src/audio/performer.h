// SPDX-License-Identifier: GPL-3.0-or-later
// Live playing performed on the audio thread: strums, arpeggios, and slop (model/perform.h).
//
// The UI sends the set of notes the player holds on a track (AudioEngine::performNotes) and
// each track's settings (AudioEngine::setPerform). Once per 64-frame block, just before the
// block is rendered, the performer starts and ends notes through the renderer's live noteOn
// and noteOff, so they are heard at once and echoed to the recorder like any note played.
//
//   - A struck set (a chord, or the first key of an arpeggio) is strummed: its notes start
//     strumMs apart, lowest first, highest first, or each way in turn. Without a strum they
//     start together. A set that only changed (a shoulder added a seventh to a held chord)
//     changes at once: notes that left end, new ones start, the rest sound on.
//   - With an arpeggio the set is played one note at a time. A strike sounds its first step at
//     once. While the tape runs forwards the steps after it fall on the tape's grid, so they
//     follow the tape's tempo and speed and a recording gets them exactly on the grid: their
//     echoes are marked onGrid with the grid's tick. Otherwise they run on a clock of their own
//     at the tape's tempo. The first grid step comes at least half a step after the strike, so
//     the strike's note is never cut short to nothing.
//   - Slop makes each note late by up to kSlopMs and moves its velocity by up to kSlopVelocity,
//     both scaled by the setting. The random numbers come from a fixed seed: a run repeats.
//
//   - With a phrase (wave 12; model/phrase.h) each key held plays the track's phrase from its own
//     note, over and over: the first note at once, the others where the phrase has them, counted
//     from the grid line nearest the strike, so they fall on the tape's grid (onGrid, as an
//     arpeggio's steps). A chord struck whole plays it once over, from its root. When the chord
//     lane's chord changes under a held key, the rest of the phrase moves by as many steps of the
//     scale as the chord did. A key let go stops its phrase, or lets it play to its end
//     (phraseFinish). The phrase comes with the snapshot; this file's phrase half is
//     performer_phrase.cpp.
//   - A phrase is recorded here too: armed, the live notes of the track are taken down from the
//     first one on, in ticks of the tape's tempo, until a bar has passed without a note, or four
//     bars, or the notes run out. The control thread makes a phrase of them.
//
// One track performs at a time (live playing goes to the focused track): a set for another
// track ends the first one's notes. Nothing here allocates or locks.
#pragma once

#include <cstdint>

#include "audio/renderer.h"
#include "model/perform.h"

namespace nr {

class LivePerformer {
public:
    static constexpr int kMaxHeld = 12;                           // notes in one held set
    static constexpr int kMaxSequence = kMaxHeld * kMaxArpOctaves;
    static constexpr int kMaxPending = 64;
    static constexpr int kMaxMarks = 64;
    static constexpr int kMaxPhraseKeys = 8;                      // keys that play the phrase at once
    static constexpr int kMaxRinging = 64;                        // ... and its notes sounding
    static constexpr float kSlopMs = 25.f;
    static constexpr float kSlopVelocity = 0.2f;

    // ---- commands, on the audio thread between blocks ----
    void configure(Renderer& r, int track, const PerformSettings& settings);
    // The notes held on a track now; count 0 lets go. `strike`: a new chord or the first key,
    // which is strummed and restarts an arpeggio; otherwise the held set only changed.
    void hold(Renderer& r, int track, const uint8_t* notes, int count, float velocity, bool strike);
    // Listen for a phrase on a track, or (track -1) stop: what has been played so far is kept.
    // `id` comes back with it.
    void recordPhrase(int track, int id, const Renderer& r);
    // What was recorded, once, when a recording has ended.
    bool takePhrase(PlayedPhrase* out);
    // Every note gone without note-offs (the renderer's panic silenced them).
    void reset();

    // ---- around each block ----
    void before(Renderer& r);        // after the block's commands, before it is rendered
    void after(const Renderer& r);   // after it is rendered, before its events are passed on

    // The renderer's event `index` of this block was an arpeggio step on the grid: its tick.
    bool gridTick(int index, int64_t* tick) const;

    // For tests and drawing.
    int track() const { return track_; }
    int heldCount() const { return heldCount_; }
    bool arpRunning() const { return arpOn_; }
    int phrasesRunning() const;
    bool phraseArmed() const { return recTrack_ >= 0; }
    int sounding() const;   // notes the performer has on now

private:
    struct Pending {
        double at = 0.0;          // clock frame at which it starts
        int64_t tick = 0;         // on the grid: the tape tick it belongs to
        double offTick = 0.0;     // an arpeggio step on the grid: when it ends, in ticks
        double offAt = 0.0;       // ... or off the grid: in clock frames
        float velocity = 0.f;
        uint8_t note = 0;
        bool grid = false;
        bool arp = false;
        int8_t voice = -1;        // a phrase's: which key's; it ends at offTick of the phrase's clock
    };
    // One key playing the phrase.
    struct PhraseKey {
        bool on = false;
        bool released = false;    // let go, playing to its end
        uint8_t key = 0;          // the note the phrase stands on
        int next = 0;             // the phrase's next note
        double origin = 0.0;      // where this pass began, on the phrase's clock
        bool haveChord = false;   // the lane's chord when it began ...
        int degree = 0;
        int shift = 0;            // ... and how many steps the lane has moved since
    };
    struct Ringing {
        uint8_t note = 0;
        int8_t voice = 0;
        double off = 0.0;         // on the phrase's clock
    };
    struct Mark {
        int index;
        int64_t tick;
    };

    const PerformSettings& settings() const { return set_[track_ >= 0 ? track_ : 0]; }
    bool inHeld(int note) const;
    void stopAll(Renderer& r);
    void noteOn(Renderer& r, int note, float velocity, bool grid, int64_t tick);
    void noteOff(Renderer& r, int note, bool grid, int64_t tick);
    void queue(const Pending& p);
    void cancelPending(int note);   // -1: all
    void firePending(Renderer& r);
    void strikeDirect(Renderer& r);
    void changeDirect(Renderer& r);
    void buildSequence();
    void startArp(Renderer& r);
    void scheduleStep(bool grid, int64_t gridTick, double framesPerTick);
    void followOn();
    int nextArpNote();
    // The phrase (performer_phrase.cpp).
    const Phrase* phraseOf(const Renderer& r) const;   // the one the track plays now, or null
    double phraseClock(const Renderer& r);             // ticks: the tape's while it runs, else its own
    int32_t phraseLengthNow(const Phrase& p) const;
    double phraseStart(const PhraseNote& n) const;     // snapped
    void phraseHold(Renderer& r, const Phrase& p, bool strike);
    void phraseBegin(Renderer& r, const Phrase& p, int key);
    void phraseLetGo(Renderer& r, int voice);
    void phraseEnd(Renderer& r, int voice);
    void phrasePlay(const Renderer& r, const Phrase& p, int voice, double at, double now, bool grid);
    void phraseRing(Renderer& r, const Pending& q);
    void phraseBlock(Renderer& r);
    void phraseListen(const Renderer& r, double moved);
    void phraseDone();

    double slopFrames();
    float slopVelocity(float v);
    uint32_t random();

    PerformSettings set_[kTracks];
    int track_ = -1;
    uint8_t held_[kMaxHeld] = {};
    int heldCount_ = 0;
    float velocity_ = 0.8f;
    uint8_t on_[128] = {};        // 1 while this performer holds the note on
    Pending pending_[kMaxPending];
    int pendingCount_ = 0;        // kept in order of `at`
    double clock_ = 0.0;          // frames: the start of the block being prepared
    bool strumDown_ = false;      // the alternate strum's next way

    // The arpeggio.
    bool arpOn_ = false;
    uint8_t seq_[kMaxSequence] = {};
    int seqLen_ = 0;
    int stepIndex_ = 0;           // place in the pattern
    int lastPick_ = -1;           // the random pattern's last choice
    int lastStepNote_ = -1;       // the note of the last step
    bool descending_ = false;     // up + down: the last step was on the way down
    bool locked_ = false;         // its steps are on the tape's grid
    int64_t nextTick_ = 0;        // locked: the next step's tick
    double nextAt_ = 0.0;         // free: the next step's clock frame
    double lastStepAt_ = -1e18;   // clock frame of the last step
    int arpNote_ = -1;            // the step sounding now
    bool offGrid_ = false;
    double offTick_ = 0.0, offAt_ = 0.0;

    // The tape as the last block left it.
    bool forward_ = true;         // running forwards (assumed until it is seen to run)
    bool jumped_ = false;         // a wrap or a locate since the last step was placed
    double startTick_ = 0.0;      // where the block being rendered began
    double endTick_ = -1.0;       // where the last block ended
    double blockTicks_ = 0.0;     // how far the tape moved in the last plain block

    // The phrase being played.
    PhraseKey keys_[kMaxPhraseKeys];
    bool chordStruck_ = false;    // the held set came as a chord: one phrase for all of it
    Ringing ringing_[kMaxRinging];
    int ringingCount_ = 0;
    bool phraseLocked_ = false;   // its clock is the tape's
    double phraseNow_ = 0.0;      // where the clock should be at the next block
    double freeTicks_ = 0.0;      // the clock while the tape stands still
    int64_t phraseFloor_ = 0;     // after a jump: no note's tick lies before here
    // The phrase being recorded.
    int recTrack_ = -1;
    bool recOn_ = false, recDone_ = false;
    double recNow_ = 0.0, recQuiet_ = 0.0, recBar_ = 4.0 * kPPQ;
    PlayedPhrase rec_;

    uint32_t rng_ = 0x2545F491u;
    Mark marks_[kMaxMarks];
    int markCount_ = 0;
};

}  // namespace nr
