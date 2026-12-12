// SPDX-License-Identifier: GPL-3.0-or-later
// Recording sound straight onto the tape (wave 7): the focused track's own playing, or the
// microphone, laid down as a take and a region on that track, in time with the tape.
//
// The Recorder (app/recorder.h) runs the transport for it exactly as it does for notes: the
// count-in or the pre-roll, a punch into the TAPE room's selection, the loop, and the stop.
// This class gathers the sound and lays it down.
//
// Where the sound comes from.
//   - Track: the track's instrument as it is played, after its amp envelope and before the
//     tape's audio and the effects join it, which is where a print is taken. On playback the
//     take runs through the track's effects, strip, and sends as the playing did, so it
//     sounds as it did and the effects stay adjustable. The take holds everything that
//     instrument made, the track's clips included, so the clips it covers are cut away
//     (model/audio_take.h). It lies exactly where it sounded: nothing is shifted.
//   - Mic: the capture stream (core/capture.h), mono, on both channels, with its DC removed
//     and the record panel's gain applied (Prefs::micGainDb; digital, as there: the system's
//     mixer is never touched). The panel's threshold, start on sound, and normalise are for
//     samples and do nothing here: a take begins where the tape says and keeps the level it
//     was played at. It is moved onto the tape where it was performed: see "The microphone's
//     place" below.
// Either way the sound goes through the tape machine's record stage, as a print does.
//
// How it gets here. The audio thread hands out one TapBlock per engine block it plays
// (audio/engine.h): where the block sat on the tape, which output frames it was, and for a
// track the tapped sound. pump(), once a screen frame on the UI thread, takes them from the
// queue. Nothing on the audio thread allocates or waits; the queue holds 5.5 s, and blocks
// lost beyond that (the screen stood still that long) become silence in the take and a line
// in the log. The take is written at tape frames: at normal speed a block's frames are
// copied, at any other speed (the tape rate, a machine's wow) they are interpolated onto the
// tape, as a head would write them.
//
// How long. The take's samples are kept in memory (16-bit stereo, 11.5 MB a minute), in a
// buffer reserved when the recording starts: as long as the tape has room, and no longer than
// the memory the system can spare less a reserve (kKeepFreeMb). At that length the recording
// stops by itself ("the take is full") and what was recorded is laid down.
//
// What a take does to the track: replace or overdub, model/audio_take.h.
//
// The loop. With the loop on the recording goes round with the tape, and every pass is laid
// down as a take of its own: replace lets the newest pass stand where it reaches, overdub
// stacks pass on pass. A pass has to be heard from its first frame when the tape comes
// round, which is sooner than its end can be laid down, so a pass goes down in two steps:
// its head a quarter of a second before the wrap, and the whole pass in the head's place
// just after it (the same samples under the playhead, so nothing is heard of the change).
// The two are one undo step. Each pass is its own undo step, as each pass of notes is.
//
// The microphone's place. The player performs to what is heard, and what is heard left the
// engine some milliseconds before: the output buffer. The microphone's samples reach the app
// some more milliseconds after they were heard: the capture buffer. Neither delay needs
// guessing where the platform can say where each stream is in time (core/stream_clock.h; the
// Brick Pro's ALSA backends can): the capture frame that was at the microphone while output
// frame e was at the speaker is e + (capture's framesAtZero - output's framesAtZero), plus
// the sound card's own round trip beyond its counters (its FIFOs and converters: `tripFrames`,
// not measured yet). Where a platform cannot say (SDL), the offset is guessed once, when the
// recording starts, from the output latency it reports and the newest sample in hand.
#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "app/recorder.h"
#include "audio/engine.h"
#include "audio/machine.h"
#include "core/capture.h"
#include "ui/rooms/prefs.h"
#include "ui/rooms/studio.h"

namespace nr {

// One pass's samples: takes source frames with their place on the tape and writes the take,
// tape frame by tape frame, through the machine's record stage.
class TakeWriter {
public:
    // Starts afresh. `capFrames`: the most it will write.
    void begin(const MachineSpec& machine, int64_t capFrames);
    // One source frame that sat at tape position `pos`, the tape moving `rate` frames a frame.
    // Positions must not go backwards between two calls of gap().
    void feed(double pos, double rate, float l, float r);
    // The run of positions breaks here: what follows is not the next frame after what came.
    void gap();
    // No more: writes out what is still on its way.
    void finish();

    bool opened() const { return opened_; }
    int64_t from() const { return from_; }                           // the tape frame of the first sample
    int64_t frames() const { return (int64_t)(pcm_.size() / 2); }    // written, record stage and all
    bool full() const { return fed_ >= cap_; }
    int64_t cap() const { return cap_; }
    int64_t fed() const { return fed_; }
    std::vector<int16_t>& pcm() { return pcm_; }

private:
    void push(float l, float r);
    void runStage();
    void bracket();

    std::vector<int16_t> pcm_;
    bool opened_ = false;
    int64_t from_ = 0, next_ = 0;   // the first tape frame, and the next one to be made
    int64_t cap_ = 0, fed_ = 0;     // frames handed to the record stage so far
    TapeRecordStage record_;
    int64_t drop_ = 0;              // frames the record stage still owes before its first real one
    int latency_ = 0;
    float stL_[256], stR_[256];
    int stN_ = 0;
    uint32_t noise_ = 0x2545f491u;
    // The last four source frames, for the frames between them.
    bool between_ = false;          // the run under way does not sit on whole tape frames
    bool primed_ = false;
    double hq_[4] = {};
    float hl_[4] = {}, hr_[4] = {};
};

class TakeRecorder {
public:
    enum class Source : uint8_t { Track = 0, Mic = 1 };

    static constexpr int64_t kHeadLeadFrames = kSampleRate / 4;   // a loop pass's head goes down this long before the wrap
    static constexpr int64_t kMinPassFrames = kSampleRate / 20;   // a take shorter than this is not laid down
    static constexpr double kMicWaitSeconds = 0.6;                // how long the end of a microphone take is waited for
    static constexpr int kDefaultTripFrames = 96;                 // the sound card's own round trip: a guess, 2 ms
    static constexpr double kKeepFreeMb = 96.0;                   // memory a recording leaves alone
    static constexpr float kDcCoef = 0.9974f;                     // the microphone's DC blocker: about 20 Hz

    // Where the output stream is in time, as the platform reports it (app.h, AudioHealth).
    struct OutputTiming {
        bool timed = false;
        double framesAtZero = 0.0;
        uint32_t restarts = 0;
        int latencyFrames = 0;      // what the device reports, for the guess when it is not timed
    };

    // What the last pass that was laid down came to, for the log and the tests.
    struct Report {
        int passes = 0;             // passes laid down by this recording so far
        int track = 0;
        Source source = Source::Track;
        RecordMode mode = RecordMode::Replace;
        int64_t fromFrame = 0, frames = 0;
        TakeId take = 0;
        uint32_t lostBlocks = 0;    // engine blocks that never arrived (silence in the take)
        bool micTimed = false;      // the microphone's place came from the streams' clocks
        int64_t micOffset = 0;      // capture frame minus output frame, as used
        int64_t micMissing = 0;     // microphone frames that had not arrived when the take was laid down
        int64_t micClipped = 0;     // microphone samples that reached full scale after the gain
    };

    bool on() const { return state_ != State::Off; }
    bool finishing() const { return state_ == State::Finishing; }
    bool usingMic() const { return on() && source_ == Source::Mic; }
    Source source() const { return source_; }
    int track() const { return track_; }
    // The recording has reached the longest take there is memory for: the app stops it,
    // at endFrame(). (A pass that has simply reached the end of its stretch of tape is not full.)
    bool full() const { return on() && state_ == State::Recording && writer_.full() && writer_.cap() < roomFrames_; }
    int64_t endFrame() const { return writer_.from() + writer_.fed(); }
    double seconds() const;         // of the pass under way
    const Report& report() const { return report_; }
    bool log = true;                // lines in the log as takes go down

    // Begins taking sound for the recording `rec` has just started. `freeMb`: the memory the
    // system can still give, in MB (negative: not known, taken as plenty). False, having said
    // why in the status strip, when it cannot: no microphone, or no memory to speak of.
    // `micGainDb`: the gain a microphone take is given (the record panel's).
    bool start(Studio& s, const Recorder& rec, Source source, RecordMode mode, CaptureDevice* mic, double freeMb,
               int tripFrames = kDefaultTripFrames, float micGainDb = 0.f);
    // Once a frame, after the engine's events and Recorder::finish(): takes what has arrived,
    // lays down a pass when the tape has gone round, and the take when `rec` has stopped.
    void pump(Studio& s, const Recorder& rec, const OutputTiming& out);
    // Drops everything without laying anything down.
    void abort(Studio& s);

private:
    enum class State : uint8_t { Off, Recording, Finishing };

    void drain(Studio& s);
    void readMic();
    bool micReady(const TapBlock& tb) const;
    void placeMic(const OutputTiming& out);
    void process(Studio& s, const TapBlock& tb, bool micShort);
    void beginPass(const Studio& s);
    void endPass(Studio& s, bool last);
    void maybeLayHead(Studio& s);
    void mixOld(Studio& s, const Arrangement& base, int64_t from, std::vector<int16_t>& pcm) const;
    void close(Studio& s);

    State state_ = State::Off;
    Source source_ = Source::Track;
    RecordMode mode_ = RecordMode::Replace;
    int track_ = 0;
    uint32_t tapId_ = 0;
    uint32_t nextSeq_ = 0;
    int stops0_ = 0;
    bool loop_ = false;
    int64_t loopOut_ = 0;               // frames
    int64_t rangeFrom_ = 0, rangeTo_ = 0;   // the stretch of tape a pass may cover
    int64_t firstFrom_ = 0;             // ... and where the first pass may begin
    bool firstPass_ = true;
    int64_t coveredFrom_ = 0, coveredTo_ = 0;   // the stretch this recording's passes have laid down so far
    int64_t stopAt_ = 0;                // where the recording stopped (Finishing)
    double finishBy_ = 0.0;             // Studio::time by which a microphone take stops waiting
    int64_t capFrames_ = 0;             // the longest pass there is memory for
    int64_t roomFrames_ = 0;            // the longest pass the tape has room for
    MachineSpec machine_;
    double lastPos_ = 0.0;              // the newest tape position seen
    bool sawBlock_ = false;

    TakeWriter writer_;
    std::deque<TapBlock> pending_;      // blocks whose microphone samples have not all arrived

    // A loop pass's head, laid down ahead of the wrap.
    bool headLaid_ = false;
    ArrangementPtr passBase_, headResult_;
    TakeId headTake_ = 0;

    // The microphone.
    CaptureDevice* mic_ = nullptr;
    bool micOpened_ = false;            // this recording opened it (and closes it)
    std::vector<float> micBuf_;         // samples from capture frame micBase_ on
    int64_t micBase_ = 0;
    bool micAny_ = false;
    float micDc_ = 0.f;
    float micGain_ = 1.f;
    std::vector<float> micRead_;
    bool placed_ = false;               // the offset below has been settled
    int64_t micOffset_ = 0;             // capture frame = output frame + micOffset_
    bool micTimed_ = false;
    uint32_t micRestarts_ = 0, outRestarts_ = 0;
    uint32_t micDropped_ = 0;
    int tripFrames_ = kDefaultTripFrames;
    int64_t newestOut_ = 0;             // the output frame just past the newest block seen

    Report report_;
};

}  // namespace nr
