// SPDX-License-Identifier: GPL-3.0-or-later
// Recording notes into clips from what is played live.
//
// The engine echoes every live note-on and note-off with the tape position where it took
// effect. The recorder takes those for the track it records on, moves each one earlier by the
// output latency plus 10 ms (what the player heard was that late), and turns them into notes.
//
// Recording works like tape (model/edit.h, recordTake): what is played becomes the take's own
// clips, over the bars that hold its notes, and cuts away what was there; bars in which
// nothing was played are left as they were. Notes played over a pattern fold onto its steps.
// That is the player's "replace" mode (Prefs::recordMode). In "overdub" what is played goes
// into the clips already there and nothing is cut; on empty tape it makes take clips as
// replace does. Select + F1 starts a take in the other mode, for that take only; the mode is
// fixed when the take starts (mode()).
// Loop off: the notes are laid down when recording stops. Loop on: each loop wrap lays down
// the pass just finished, so it plays back on the next pass; within one recording the passes
// layer into the take's clips. Every pass laid down is one undo step, "record".
//
// The player's preferences (ui/rooms/prefs.h) add these aids:
//   - count-in, one or two bars, when recording starts from a stopped tape. Started while the
//     tape runs, recording punches in at once. Notes played during the count are heard and
//     not recorded. Two styles:
//       click      the engine plays the bars of clicks with the tape still, and recording
//                  begins on the downbeat;
//       pre-roll   the tape goes back by the bars and plays up to the record point, clicking,
//                  and recording begins at the point. A note struck up to a thirty-second
//                  note early is taken as meant for the point and starts there. Where the tape
//                  has no room before the point (its start), or is set to run backwards, the
//                  click style is used instead.
//   - record quantize: as each pass is merged, note starts are pulled to the chosen grid with
//     its swing, by its strength (model/edit.h, QuantizeSpec); lengths are kept.
//   - click while recording: clickLevel() is what the engine's metronome should be set to.
//
// Punch in and out. Started in the TAPE room while it has a selection, recording keeps only
// what is played inside the selection's stretch of tape, on the focused track:
//   - from a stopped tape the count-in or the pre-roll leads up to the selection's start, as
//     it leads up to any record point. With the count-in off, a playhead that stands before
//     the selection plays up to it from where it is; one inside or after it goes to its start;
//   - while the tape runs, recording begins when the playhead reaches the selection (at once,
//     when it is inside it already);
//   - at the selection's end recording stops by itself and the tape plays on. A note still
//     held there ends there;
//   - the take covers only bars inside the selection;
//   - with the loop on, the tape goes round as usual and only notes inside the selection are
//     kept, pass after pass, until F1 or Start.
#pragma once

#include <cstdint>
#include <vector>

#include "ui/rooms/studio.h"

namespace nr {

class Recorder {
public:
    // What a recording keeps. Notes: what is played, as notes in clips (everything above).
    // Sound: nothing here; the app's TakeRecorder (app/take_recorder.h) records audio straight
    // to tape, and this class only runs the transport for it: the count-in or pre-roll, the
    // punch, the loop, and the stop.
    enum class What : uint8_t { Notes = 0, Sound = 1 };

    static constexpr int kReactionFrames = kSampleRate / 100;   // 10 ms
    static constexpr float kClickLevel = 0.5f;   // the click while recording when the tape's own is off
    static constexpr int kEarlyTicks = kPPQ / 8; // pre-roll: how early a note may be and still be kept

    bool on() const { return on_; }
    // The count-in or the pre-roll is still running: nothing is being recorded yet.
    bool counting() const { return on_ && (counting_ || beforePoint_); }
    bool prerolling() const { return on_ && beforePoint_; }
    void setLatency(int frames) { latency_ = frames > 0 ? frames : 0; }
    int latency() const { return latency_; }

    // Starts on the focused track, starting the transport if it is stopped (after a count-in
    // or a pre-roll, if the player wants one). With the loop on, a playhead outside the loop
    // goes to the loop's start first. `otherMode`: this take replaces or overdubs the other
    // way from the player's setting (Select + F1). `what`: notes, or sound straight to tape.
    void start(Studio& s, bool otherMode = false, What what = What::Notes);
    What what() const { return what_; }
    // What this take does to what is on the track: set when it starts. Between takes, the
    // player's setting.
    RecordMode mode(const Studio& s) const { return on_ ? mode_ : s.prefs.recordMode; }
    // For the TakeRecorder: where this recording began and where it may reach.
    int track() const { return track_; }
    int64_t fromFrame() const { return fromFrame_; }
    bool punching() const { return punch_; }
    int64_t punchInTick() const { return punchIn_; }
    int64_t punchOutTick() const { return punchOut_; }
    bool looping() const { return loop_; }
    int64_t loopInTick() const { return loopIn_; }
    int64_t loopOutTick() const { return loopOut_; }
    // Recordings that have come to their end by a stop (finish()), not by abort(); and where
    // on the tape the latest one stopped.
    int stops() const { return stops_; }
    int64_t stopFrame() const { return stopFrame_; }
    // Asks to stop; the notes are written by finish(), after the engine's latest events.
    // During the count-in or the pre-roll it simply calls the whole thing off.
    void requestStop(Studio& s, int64_t atFrame = -1);
    // One engine event, in order.
    void event(Studio& s, const EngineEvent& e);
    // Completes a requested stop. Call after the frame's events have been polled.
    void finish(Studio& s);
    // Once per frame, after the events: follows a pre-roll up to and past the record point.
    void tick(Studio& s);
    // Drops everything without writing (the tape is being replaced).
    void abort();

    // The level the metronome should have right now: the tape's click level, or kClickLevel
    // in its place while recording with "click while recording" on and the click level at 0.
    // A pre-roll always clicks, as a count-in does.
    float clickLevel(const Studio& s) const;

    // For drawing; nowTick ends the notes still held.
    RecordView view(int64_t nowTick) const;
    int pendingNotes() const { return int(notes_.size()); }

private:
    bool overdub() const { return mode_ == RecordMode::Overdub; }
    int64_t heardTick(const Studio& s, int64_t frame) const;
    int64_t gridTick(const EngineEvent& e) const;   // an onGrid note: its own tick, in the loop
    void closeHeld(int64_t endTick);
    void addNote(int64_t start, int64_t end, int pitch, uint8_t velocity);
    void quantize(const Studio& s);
    void mergePass(Studio& s);

    What what_ = What::Notes;
    int stops_ = 0;
    bool on_ = false, stopping_ = false, loop_ = false;
    RecordMode mode_ = RecordMode::Replace;   // this take's
    bool counting_ = false;      // the engine is counting in over a still tape
    // A punch: only what is heard inside [punchIn_, punchOut_) is kept.
    bool punch_ = false;
    int64_t punchIn_ = 0, punchOut_ = 0;   // ticks
    bool punchSeen_ = false;     // the engine has been seen playing before the punch's end
    // A pre-roll, in three stages as the tape nears and passes the record point:
    bool countClick_ = false;    // the click still belongs to the count (until the last beat before the point)
    bool beforePoint_ = false;   // the tape has not reached the point
    bool sifting_ = false;       // notes may still have been heard before the point: each one is checked
    bool landed_ = false;        // the engine has been seen playing before the point
    int track_ = 0;
    int latency_ = 0;
    int64_t fromFrame_ = 0, startTick_ = 0;
    int64_t loopIn_ = 0, loopOut_ = 0;
    int64_t stopFrame_ = 0;
    int passes_ = 0;

    struct Held {
        bool on = false;
        int64_t tick = 0;
        uint8_t velocity = 0;
    };
    Held held_[128];
    std::vector<Note> notes_;   // starts in absolute tape ticks
    std::vector<uint32_t> takeClips_;   // the clips this recording has made (recordTake)
};

}  // namespace nr
