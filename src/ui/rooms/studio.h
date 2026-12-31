// SPDX-License-Identifier: GPL-3.0-or-later
// What the rooms share: the open document, the audio engine, this frame's live view and
// input, and a few things only the app can do (StudioHost). The app owns all of it; rooms get
// a Studio& and never hold on to anything else.
//
// UI thread only.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "engines/registry.h"
#include "model/automation.h"
#include "model/edit.h"
#include "ui/input.h"
#include "ui/kit/audio_model.h"
#include "ui/kit/peaks.h"
#include "ui/rooms/module_shelf.h"
#include "ui/rooms/prefs.h"
#include "ui/help/welcome_text.h"
#include "update/status.h"

namespace nr {

enum class RoomId : uint8_t { Sound = 0, Tape = 1, Mix = 2, Notes = 3 };
const char* roomName(RoomId room);   // "sound", "tape", "mix", "notes"

// One tape on the shelf, for the tape browser.
struct TapeInfo {
    std::string name;        // its folder's name, which is the tape's name
    double seconds = -1.0;   // where its last piece ends; -1 until it has been read
    int64_t savedAt = 0;     // when it was last written, in seconds since 1970; 0 when unknown
    bool open = false;       // the tape that is open now
};

// The app's side of things the rooms ask for.
class StudioHost {
public:
    virtual ~StudioHost() {}
    virtual void togglePlay() = 0;     // Start
    // F1. Starting, `otherMode` (Select + F1) makes this one take replace or overdub the other
    // way from the player's setting (app/recorder.h); stopping, it changes nothing.
    virtual void toggleRecord(bool otherMode) = 0;
    virtual void newTape() = 0;
    virtual void saveSoon() = 0;       // write the tape to storage in the background
    virtual void quit() = 0;
    virtual std::string tapeName() const = 0;
    // Prints a clip to tape in the background (see app/app_core.h). Says so in the status
    // strip when it cannot.
    virtual void printClip(uint32_t clipId) = 0;
    // Studio::prefs or Studio::zoomBars changed: remember them.
    virtual void prefsChanged() = 0;
    // The player's folder (tapes, patches, samples) and the read-only files shipped with the
    // app. Either may be empty (tests): then there is nothing there.
    virtual std::string dataDir() const = 0;
    virtual std::string assetDir() const = 0;

    // ---- tape craft ----
    // Mixes what is heard between two tape frames on every other track into audio on
    // `toTrack`, in the background, and mutes the tracks it mixed (see app/app_core.h). Says
    // so in the status strip when it cannot.
    virtual void bounce(int toTrack, int64_t frameFrom, int64_t frameTo) = 0;
    // Writes the song as a WAV file into <data>/exports, in the background: the stereo mix,
    // and with `tracksToo` one more file for each track that is heard.
    virtual void exportTape(bool tracksToo) = 0;

    // ---- the tape shelf ----
    // Every tape, by name, the open one marked. Lengths arrive a little after
    // refreshTapes() asked for them; tapesRevision() changes whenever the list does.
    virtual const std::vector<TapeInfo>& tapes() const = 0;
    virtual uint32_t tapesRevision() const = 0;
    virtual void refreshTapes() = 0;
    // Each of these says what it did, or why not, in the status strip. A name is tidied
    // (model/names.h) and must not be taken. The open tape is put away first where needed.
    virtual void openTape(const std::string& name) = 0;
    virtual void duplicateTape(const std::string& name) = 0;
    virtual bool renameTape(const std::string& name, const std::string& newName) = 0;
    // Moves a tape to <data>/trash. Never the open one.
    virtual bool deleteTape(const std::string& name) = 0;

    // ---- new samples (wave 6; app/app_samples.cpp) ----
    // A new sample is made in two halves that may finish in either order: its audio (rendered
    // from the tape, or recorded from the microphone) and its name (typed on the keyboard). Once
    // both are in, it is written to <data>/samples and added to the sample library, so the
    // samplers can play it at once.
    //
    // Starts rendering tape frames [frameFrom, frameTo) of tracks trackFrom..trackTo into a new
    // sample, in the background. Returns the name it would get, or "" when it cannot start (it
    // says why in the status strip).
    virtual std::string sampleTape(int trackFrom, int trackTo, int64_t frameFrom, int64_t frameTo) { return ""; }
    // Names the sample being made and keeps it. False, having said why, when the name cannot be
    // used (empty, or another sample's); the caller keeps its keyboard up for another try.
    virtual bool keepSample(const std::string& name) { return false; }
    // Gives up the sample being made.
    virtual void dropSample() {}
    // True from sampleTape() or a recording until the sample is kept or dropped.
    virtual bool makingSample() const { return false; }
    // The made-up name the sample being made is offered with ("" when there is none).
    virtual std::string offeredSampleName() const { return ""; }

    // ---- the microphone (wave 6; app/app_samples.cpp) ----
    // Opens the capture device and starts listening (the level meter runs); false, having said
    // "no microphone", when there is none. listen(false) closes it again.
    virtual bool listen(bool on) { return false; }
    // Listening, recordMic(true) records at once, or with the player's "start on sound" waits
    // for sound (state 3); waiting, it records at once and recordMic(false) stops waiting.
    // Recording, recordMic(false) stops: the take waits to be trimmed (state 4), then
    // keepMicTake() hands it to the keyboard as the sample being made (keepSample /
    // dropSample), and dropMicTake() lets it go. At most kMaxSampleSeconds.
    virtual bool recordMic(bool on) { return false; }
    // What the microphone is doing, for drawing: 0 closed, 1 listening, 2 recording, 3 waiting
    // for sound, 4 a take to trim (wave 7).
    virtual int micState() const { return 0; }
    // The input's recent peak (0..1, after the digital gain), and seconds recorded so far.
    virtual float micLevel() const { return 0.f; }
    virtual double micSeconds() const { return 0.0; }
    // The same peak before the gain, and whether the gain clipped it in the last second (wave 7).
    virtual float micInputLevel() const { return 0.f; }
    virtual bool micClipping() const { return false; }

    // ---- the take, before it is kept (wave 7) ----
    struct MicTakeView {
        int64_t frames = 0;           // how long it is
        int64_t from = 0, to = 0;     // the stretch that will be kept
        const float* peaks = nullptr; // its outline: the peak of each peakFrames frames, 0..1
        int peakCount = 0;
        int peakFrames = 1;
        bool clipped = false;         // the gain clipped it somewhere
        float gain = 1.f;             // what keeping it will raise it by (1 without normalising)
    };
    virtual bool micTake(MicTakeView* out) const { return false; }
    // Sets the stretch to keep (limited to the take, at least 10 ms).
    virtual void setMicTrim(int64_t from, int64_t to) {}
    // The trimmed take goes to the keyboard to be named (makingSample() is then true).
    virtual bool keepMicTake() { return false; }
    // Lets the take go: back to listening.
    virtual void dropMicTake() {}
    // Plays the trimmed take as it will be kept; again, stops it.
    virtual bool auditionMicTake() { return false; }

    // ---- the sample library (wave 7; app/app_samples.cpp) ----
    // Renames one of the player's own samples: its file, its name in the library, and every
    // sound of the open tape that names it (its history too). The old name leads to the new one
    // from then on, so tapes and patches on the card that still say it play the same sample.
    // False, having said why, when the name cannot be had.
    virtual bool renameSample(int index, const std::string& name) { return false; }
    // Moves one of the player's own samples to <data>/trash/samples. The open tape's sounds that
    // played it go silent and keep its name, as for a sample that is not on the device. Shipped
    // samples stay.
    virtual bool deleteSample(int index) { return false; }
    // Looks at <data>/samples again in the background: files and kit folders added, changed, or
    // taken away there since join or leave the library.
    virtual void rescanSamples() {}
    // True while a rename, a delete, or a look at the folder has not landed yet.
    virtual bool samplesBusy() const { return false; }
    // The tracks of the open tape that play library sample `index`, a bit each.
    virtual uint32_t sampleUsers(int index) const { return 0; }

    // ---- hearing a sample (wave 7) ----
    // Plays a library sample through the engine on the focused track, without changing the
    // track's sound. Plain: the sample alone, whole, dry and at unity (the sample browser). As the
    // sound: through the track's own sampler, as it would sound if chosen (Drift's sample, or the
    // pad its kit's pages show). False, having said why, when it cannot.
    virtual bool auditionSample(int index, bool asSound) { return false; }
    virtual void stopAudition() {}
    // What is being heard: a library index, kAuditionTake for the take, or -1; and how far
    // through it is, 0..1.
    static constexpr int kAuditionTake = -2;
    virtual int auditioning() const { return -1; }
    virtual float auditionPosition() const { return 0.f; }

    // ---- updates over Wi-Fi (wave 8; update/updater.h) ----
    // What the updater is doing; nullptr when this run has no updates (desktop builds), and the
    // system sheet then has no updates row.
    virtual const upd::UpdateStatus* updateStatus() const { return nullptr; }
    virtual void checkUpdates() {}
    // Installs the version on offer, in the background; the app restarts into it when it is in
    // place.
    virtual void installUpdate() {}
    // Stops a download (what came is kept for next time).
    virtual void cancelUpdate() {}
    // Goes back to the version kept from before, through a restart.
    virtual void goBackVersion() {}

    // ---- help (wave 9; ui/help/) ----
    // What welcome.txt in the data folder says, as read when the app started (ui/help/welcome.h):
    // the guide card shows the welcome again with it.
    virtual const WelcomeText& welcomeText() const {
        static const WelcomeText kNone;
        return kNone;
    }
};

struct Studio;

// Who takes the moves of a parameter while F1 records (wave 11; app/recorder.h). What a hand does
// to the recording track's sound is then heard at once and laid into the clip as a move, and the
// sound's own setting stays as it was.
class MoveTaker {
public:
    virtual ~MoveTaker() {}
    // F1 is recording notes on this track (or counting in to it).
    virtual bool takesMoves(int track) const = 0;
    // The hand puts a parameter of that track at a value. `selector`: it steps between choices.
    // `spring`: the stick brings it back by itself, so the move ends when letMove() is called;
    // otherwise it stays where it was put (Recorder says for how long).
    virtual void moveParam(Studio& s, int slot, int index, float value, bool selector, bool spring) = 0;
    virtual void letMove(Studio& s, int slot, int index) = 0;
    // Where a hand has a parameter now; false when none has.
    virtual bool heldValue(int track, int slot, int index, float* value) const = 0;
};

// What the recorder is doing, for drawing.
struct RecordView {
    bool on = false;
    bool overdub = false;    // this take adds into what is there (Prefs::recordMode, or the other way with Select + F1)
    bool counting = false;   // the count-in is sounding; nothing is being recorded yet
    bool preroll = false;    // ... and it is a pre-roll: the tape is playing up to the record point
    bool punch = false;      // it records only inside the TAPE room's selection
    int track = 0;
    int64_t fromFrame = 0;   // where this take of notes began on the tape
    bool loop = false;
    int passes = 0;          // loop passes merged so far
    std::vector<Note> notes; // played but not yet in a clip (absolute ticks); held ones run to now
    std::vector<RecordedMove> moves;   // parameters moved in this pass, the same way
    bool chordLane = false;  // it records chords to the lane (wave 12), not anything on the track
    std::vector<ChordEvent> chords;    // ... those of this pass so far, the last one running to now
};

// The TAPE room's selection: a stretch of tape over one track or several neighbours. Edits in
// that room apply to it while it is on, and recording started there records only inside it.
struct TapeSelection {
    bool on = false;
    TapeRange range;                  // never empty while `on`
    int trackFrom = 0, trackTo = 0;   // first and last track; trackTo < trackFrom: none, only the lane
    bool chords = false;              // the chord lane is in it (wave 12)
    bool tracks() const { return trackTo >= trackFrom; }
};

// The clock face (ui/rooms/chord_clock.h) asked for: on a chord of the kept list (`at` is its place)
// or of the lane (`at` is a tick inside it). The Desk opens it.
struct ClockRequest {
    enum class Of : uint8_t { None = 0, Kept = 1, Lane = 2 };
    Of of = Of::None;
    int64_t at = 0;
};

// The chord the chord surface is sounding, for the recorder (record as chords): `serial` goes up
// with each strike and each change of a held chord.
struct ChordPlayed {
    uint32_t serial = 0;
    bool sounding = false;
    bool strike = false;      // a button's; false: a held chord bent or added to
    int track = -1;
    Chord chord;
};

constexpr int kZoomBars[7] = {1, 2, 4, 8, 16, 32, 64};
constexpr int kZoomChoices = 7;
constexpr int kDefaultZoomBars = 8;

struct Studio {
    Studio(Document& d, AudioEngine& e, const ModuleRegistry& r, StudioHost& h)
        : doc(d), engine(e), registry(r), host(h) {}

    Document& doc;
    AudioEngine& engine;
    const ModuleRegistry& registry;
    StudioHost& host;

    LiveView live;               // read once per frame, after the engine has been told everything
    double time = 0.0;           // seconds since the app started (sum of update dt)
    float dt = 1.f / 60.f;
    InputFrame in;               // this frame's input
    uint32_t held = 0;           // buttons down as of the edge being handled
    bool play = false;           // effective mode: PLAY (true) or EDIT
    bool altRow = false;         // the second row of parameters is showing
    bool transport = false;      // the transport was last told to run (or to count in)
    RecordView rec;
    MoveTaker* moves = nullptr;  // takes parameter moves while recording; nullptr: nobody does
    PeakCache peaks;
    Prefs prefs;                 // the player's preferences (ui/rooms/prefs.h)
    ModuleShelf shelf;           // what swapped-out modules were set to
    std::string busy;            // background work under way ("printing", "saving"), for the status strip
    RoomId room = RoomId::Sound; // the room that is showing (the Desk keeps it)
    uint32_t tapeSerial = 0;     // goes up whenever another tape is opened or made (a rename is the same tape)
    TapeSelection tapeSel;       // the TAPE room's selection
    ClockRequest clockAsked;     // the clock face somebody wants opened
    ChordPlayed chordPlayed;     // what the chord surface sounds
    int sessions = 1;            // this player's session number, counted in state.json (1: the first)
    // A first-day tip the status strip shows now (ui/help/tips.h), set by the app; "" for none.
    std::string tip;
    float tipAlpha = 0.f;

    bool isHeld(Btn b) const { return (held & bit(b)) != 0; }

    // ---- the tape position ----
    // Where the tape is: the live position, or the target of a locate the audio thread may not
    // have reached yet.
    double tapePos() const;
    void locate(int64_t frame);
    void tick();                 // once per frame: ages the pending locate and a forgotten scrub

    // ---- the view of the tape, and scrubbing ----
    int zoomBars = kDefaultZoomBars;   // bars across the TAPE room's lanes: one of kZoomBars
    // Pulls the tape by hand: speed 1 moves it half the visible width a second, -1 the same
    // backwards. With the transport stopped the engine plays what passes under the head
    // (AudioEngine::scrub); while the tape is running the playhead is dragged through it
    // instead: it follows the hand on the screen every frame, and the engine is sent there
    // every kDragLocateSeconds, so what is heard is a run of short stretches of the tape, each
    // long enough to tell where the hand is, joined without a click (Renderer::locate). Call
    // every frame while the stick is held, and endScrub() when it is let go. `bars` is the
    // width the speed is measured against, for a room with a zoom of its own; 0 means zoomBars.
    void scrub(float speed, int bars = 0);
    void endScrub();
    bool scrubbing = false;

    // ---- the tape's history ----
    // While a clip is being printed in the background the arrangement and its history must
    // stay as they are, or the print would land on a tape it was not made from. These refuse,
    // and say so in the status strip, while tapeLocked is set. Sounds, the mixer, the
    // playhead, the transport, and playing are free.
    bool tapeLocked = false;
    // What the lock is for, as the status strip says it: "printing: one moment". The app sets
    // another word while it holds the lock for another reason (a tape being put away).
    const char* lockedFor = "printing";
    bool commit(const char* label, ArrangementPtr next);
    bool undo();
    bool redo();
    // Says why nothing happened and returns true when the tape is locked.
    bool refusedWhileLocked();

    // ---- arrangement shorthands ----
    const Arrangement& arr() const { return doc.arrangement(); }
    int focus() const { return doc.project().focusTrack; }
    double framesPerTick() const { return nr::framesPerTick(arr().bpm); }
    int64_t ticksPerBar() const { return nr::ticksPerBar(arr().sigNum, arr().sigDen); }
    int64_t tickAtFrame(double frame) const;           // floor
    int64_t frameAtTick(int64_t tick) const { return ticksToFrames(tick, arr().bpm); }
    int64_t barStart(int64_t tick) const;              // the bar containing tick
    // The tick the playhead is at. A tick's frame is rounded, so a playhead put on a tick by locate()
    // may stand up to half a frame before it: it is on that tick, not at the end of the one before.
    int64_t playheadTick() const { return tickAtFrame(tapePos() + 0.5); }

    // ---- a short message in the status strip ----
    std::string flash;
    double flashUntil = 0.0;
    // The sound engine fell behind (a callback ran late, or the output ran dry): the load
    // figure in the status strip warns until this time. Set by the app from the engine's and
    // the sound device's counts. Nothing that plays is changed.
    double overloadUntil = -1.0;
    static constexpr double kOverloadShowSeconds = 2.0;
    void say(const std::string& text, double seconds = 1.6);

    // Locate and scrub bookkeeping.
    static constexpr double kDragLocateSeconds = 0.08;
    int64_t locateFrame = 0;
    int locatePending = 0;       // frames for which locateFrame wins over the live position
    bool dragDirty = false;      // the playhead was dragged to locateFrame and the engine has not been told yet
    double dragSentAt = -1.0;    // Studio::time when the engine was last sent a dragged place
    double scrubAt = -1.0;       // Studio::time of the last scrub() call
    float scrubSent = 0.f;       // the rate the engine was last given
};

}  // namespace nr
