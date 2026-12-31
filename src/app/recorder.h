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
//
// Moves (wave 11). While notes are recorded, what a hand does to the track's sound is recorded too:
// a stick (or the D-pad) on a parameter in the SOUND room, the value stick on a move in NOTES, and
// in PLAY the right stick's tone offset. The parameter is held where the hand has it
// (AudioEngine::holdParam), over whatever the clip plays, the engine says where on the tape each
// value took effect, and the pass lays the move into the clip with the notes, placed by the same
// clock: the output latency and the reaction time earlier. The sound's own settings stay as they
// were. What a move does to one that is there already is the record mode, as for notes:
//   replace    from where the hand first moves it, the pass is the hand's: let go, the parameter
//              stays where it was left until the loop comes round or the recording ends;
//   overdub    only while it moves: kMoveRest after the hand is still, the old move is back.
// The tone offset springs back by itself in either mode. What was not touched in a pass keeps the
// move it had. A parameter moved during the count-in or a pre-roll starts the recording there.
//
// Chords (wave 12; What::Chords, the sheet's "record as: chords"). On a track that plays the chord
// surface each chord struck goes to the chord lane instead of its notes to the track. A chord starts
// on the beat nearest to where it was heard, for the lane is harmony: a chord pushed an eighth ahead
// of the bar is still the bar's. It lasts until the next one; the last lasts to the bar line nearest
// to the stop, or to the end of the loop. A chord bent or added to while it is held counts as a new
// one once it has lasted kChordRest, so the moment in which a stick is let go before its button
// leaves nothing behind. One sounding already when the recording begins is its first.
//   replace    from its first chord on, the pass is what the lane holds;
//   overdub    each chord gives way to the next one that is there already.
// With the loop on, later passes of one recording layer into it as overdub does, and the whole
// recording is one undo step (model/chord_lane.h, recordChords).
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "model/chord_lane.h"
#include "ui/rooms/studio.h"

namespace nr {

class Recorder : public MoveTaker {
public:
    // What a recording keeps. Notes: what is played, as notes in clips (everything above).
    // Sound: nothing here; the app's TakeRecorder (app/take_recorder.h) records audio straight
    // to tape, and this class only runs the transport for it: the count-in or pre-roll, the
    // punch, the loop, and the stop.
    // Chords: the chord surface's chords, on the chord lane.
    enum class What : uint8_t { Notes = 0, Sound = 1, Chords = 2 };

    static constexpr int kReactionFrames = kSampleRate / 100;   // 10 ms
    static constexpr float kClickLevel = 0.5f;   // the click while recording when the tape's own is off
    static constexpr int kEarlyTicks = kPPQ / 8; // pre-roll: how early a note may be and still be kept
    static constexpr double kChordRest = 0.12;   // how long a change of a held chord lasts to count (seconds)
    static constexpr double kMoveRest = 0.25;    // a hand still for this long (seconds) has let go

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

    // ---- moves (MoveTaker) ----
    bool takesMoves(int track) const override { return on_ && !stopping_ && what_ == What::Notes && track == track_; }
    void moveParam(Studio& s, int slot, int index, float value, bool selector, bool spring) override;
    void letMove(Studio& s, int slot, int index) override;
    bool heldValue(int track, int slot, int index, float* value) const override;
    // Once per frame, after the engine has been given the frame's snapshot: parameters whose move is
    // in the clip now are handed back to it.
    void afterSync(Studio& s);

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
    bool layDown(Studio& s, int64_t from, int64_t to);

    // Chords to the lane.
    void takeChords(Studio& s);                       // once a frame: what the surface has struck
    int64_t beatOf(const Studio& s, int64_t tick) const;
    void addStrike(const Studio& s, int64_t tick, const Chord& chord);
    void layChords(Studio& s, int64_t endTick);
    int64_t chordsEnd(const Studio& s, int64_t stopTick) const;
    std::vector<ChordStrike> strikes_;   // this pass's
    uint32_t chordSerial_ = 0;           // Studio::chordPlayed as last seen
    bool chordFirst_ = false;            // the recording has just begun: a chord sounding now is its first
    int64_t strikeTick_ = 0;             // where the last strike was heard, before it went to its beat
    double strikeAt_ = -1.0;             // ... and when (Studio::time)
    struct Change {                      // a held chord changed, not yet long enough ago to count
        bool on = false;
        int64_t tick = 0;
        double at = 0.0;
        Chord chord;
    };
    Change change_;
    uint64_t chordRevision_ = 0;         // the tape as the last pass left it

    // A parameter under the hand.
    struct Hand {
        RecordedMove move;          // since it was taken up, or since the loop came round
        bool open = false;          // `move` has begun: the engine has said where
        bool spring = false;
        bool letting = false;       // the engine has been asked to let go of it
        float value = 0.f;          // where the hand has it now
        float start = 0.f;          // where it was when the hand took it up: what was heard until then
        double movedAt = 0.0;       // Studio::time of the last change
    };
    Hand* handOn(int slot, int index);
    void handEvent(Studio& s, const EngineEvent& e);
    void closeHand(Hand& h, int64_t endTick);
    void letHands(Studio& s, int64_t endTick, bool wrapped);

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
    std::vector<Hand> hands_;
    std::vector<RecordedMove> moved_;   // this pass's finished moves
    // Those of the passes before, in order: notes that replace the clip they were laid into would
    // take them away with it, and are followed by laying them again. Forgotten when anything else
    // (an undo) has changed the tape since the last pass.
    std::vector<RecordedMove> movedBefore_;
    uint64_t movedRevision_ = 0;
    std::vector<std::pair<int, int>> handBack_;   // slot and index, for afterSync()
    int handTrack_ = 0;
};

}  // namespace nr
