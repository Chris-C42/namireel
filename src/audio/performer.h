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
    static constexpr int kMaxPending = 32;
    static constexpr int kMaxMarks = 32;
    static constexpr float kSlopMs = 25.f;
    static constexpr float kSlopVelocity = 0.2f;

    // ---- commands, on the audio thread between blocks ----
    void configure(Renderer& r, int track, const PerformSettings& settings);
    // The notes held on a track now; count 0 lets go. `strike`: a new chord or the first key,
    // which is strummed and restarts an arpeggio; otherwise the held set only changed.
    void hold(Renderer& r, int track, const uint8_t* notes, int count, float velocity, bool strike);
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

    uint32_t rng_ = 0x2545F491u;
    Mark marks_[kMaxMarks];
    int markCount_ = 0;
};

}  // namespace nr
