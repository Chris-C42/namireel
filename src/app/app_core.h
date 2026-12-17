// SPDX-License-Identifier: GPL-3.0-or-later
// Everything behind nr::App: the module registry, the open document, the audio engine, the
// Desk (rooms and input), the recorder, the tape shelf, and the worker that prints and saves.
//
// Each UI frame, in update():
//   1. land the background jobs that have finished (a print, a save);
//   2. handle the frame's input (the Desk), which changes the document;
//   3. poll the engine's events (the recorder merges loop passes here), and take what a
//      recording of sound straight to tape has gathered (app/take_recorder.h);
//   4. if the arrangement or the sounds changed, hand the engine one new snapshot;
//   5. collect the engine's garbage and read the live view for drawing;
//   6. save if the tape has been left alone for 20 seconds.
// The events come before the snapshot so a loop pass merged at a wrap reaches the engine in the
// same frame and plays on the very next pass.
//
// Printing and saving (app/jobs.h) run on a worker thread so neither can stall a frame; the
// status strip says "printing" or "saving" meanwhile.
//   - A print renders from a copy of the project taken when X was pressed. Until it lands, the
//     tape is locked (Studio::tapeLocked): arrangement edits, undo and redo, recording, and
//     the system sheet are refused with a word in the status strip, so the take always goes
//     back onto the arrangement it was rendered from, as one undo step. Playing, the
//     transport, the playhead, rooms, sounds, and the mixer stay free.
//   - A bounce (app_render.cpp) is a print of several tracks onto one: the same copy, the same
//     lock ("bouncing: one moment"), and one undo step that also mutes what it mixed down.
//   - An export (app_render.cpp, app/export.h) renders from a copy on a thread of its own and
//     locks nothing; the status strip shows how far it has got.
//   - A save writes a copy of the project and the list of takes it needs, so editing goes on
//     freely while it runs; what changed meanwhile simply stays unsaved until the next one.
//   - A new tape puts the open one away first. Its save goes to the worker like any other, and
//     the tape stays locked ("saving: one moment") until that has landed, so nothing changes
//     that the written copy lacks; then the new tape opens, and its own first save goes to the
//     worker too. Opening another tape, renaming the open one, and copying it go the same way
//     (app_tapes.cpp).
//   - saveNow() (quitting, the device about to sleep) waits for the worker and writes on the
//     calling thread.
// When sound is pulled on the UI thread itself, as the scripted runner and the tests do with
// virtual time, jobs run in place instead, so a run never depends on how fast the worker was.
#pragma once

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "app/app.h"
#include "app/export.h"
#include "app/jobs.h"
#include "app/mic_input.h"
#include "app/recorder.h"
#include "app/room_times.h"
#include "app/storage.h"
#include "app/take_recorder.h"
#include "engines/inst/sample_library.h"
#include "engines/registry.h"
#include "ui/help/tips.h"
#include "ui/help/welcome.h"
#include "ui/rooms/desk.h"
#include "ui/rooms/studio.h"
#include "ui/rooms/updates_card.h"
#include "update/updater.h"

namespace nr {

// The file that keeps the sample library's rename records (wave 7; app_samples.cpp):
//   {"format": 1, "renamed": [{"from": "reef wave", "to": "kick"}, ...]}
// Reading gives no records when the file is missing or cannot be read.
std::vector<SampleRename> readSampleRenames(const std::string& path);
bool writeSampleRenames(const std::string& path, const std::vector<SampleRename>& renames);

class AppCore : public StudioHost {
public:
    static constexpr double kAutosaveSeconds = 20.0;
    static constexpr double kTimesEverySeconds = 60.0;
    static constexpr double kStateDelaySeconds = 1.0;   // preferences are written this long after the last change

    // The "namireel: rooms:" and "namireel: audio:" lines (app/room_times.h), once a minute of
    // real time and when the app closes. On unless a test program turns it off.
    static bool logTimes;

    // Where print and save jobs run. Auto: in place when sound is pulled on the UI thread
    // (scripted runs, tests), on the worker otherwise.
    enum class JobMode { Auto, Worker, InPlace };

    explicit AppCore(const AppConfig& config);
    ~AppCore() override;

    void input(const InputFrame& frame);
    void update(double dt);
    void draw(Canvas& canvas);
    void renderAudio(float* out, int frames, const float* in);
    void setOutputLatency(int frames);
    void setAudioHealth(const AudioHealth& health) { health_ = health; }
    uint64_t audioCpus() const { return audioCpus_; }
    bool wantsQuit() const { return quit_; }
    // 0, or upd::kRestartExitCode once an update is in place (or going back is set up) and the
    // app has quit for its launcher to start the new version.
    int exitCode() const { return exitCode_; }
    // Waits for background work, then writes the tape and the player's state before returning.
    void saveNow();

    // StudioHost
    void togglePlay() override;
    void toggleRecord(bool otherMode) override;
    void newTape() override;
    void saveSoon() override;
    void quit() override;
    std::string tapeName() const override { return tapeName_; }
    void printClip(uint32_t clipId) override;
    void prefsChanged() override;
    std::string dataDir() const override { return config_.dataDir; }
    std::string assetDir() const override { return config_.assetDir; }
    void bounce(int toTrack, int64_t frameFrom, int64_t frameTo) override;
    void exportTape(bool tracksToo) override;
    const std::vector<TapeInfo>& tapes() const override { return tapeList_; }
    uint32_t tapesRevision() const override { return tapesRevision_; }
    void refreshTapes() override;
    void openTape(const std::string& name) override;
    void duplicateTape(const std::string& name) override;
    bool renameTape(const std::string& name, const std::string& newName) override;
    bool deleteTape(const std::string& name) override;
    // New samples and the microphone (app_samples.cpp).
    std::string sampleTape(int trackFrom, int trackTo, int64_t frameFrom, int64_t frameTo) override;
    bool keepSample(const std::string& name) override;
    void dropSample() override;
    bool makingSample() const override { return bool(newSample_); }
    std::string offeredSampleName() const override;
    bool listen(bool on) override;
    bool recordMic(bool on) override;
    int micState() const override { return micState_; }
    float micLevel() const override { return micLevel_; }
    double micSeconds() const override;
    void setCapture(CaptureDevice* device);
    // The microphone's controls and the take (wave 7).
    float micInputLevel() const override;
    bool micClipping() const override;
    bool micTake(MicTakeView* out) const override;
    void setMicTrim(int64_t from, int64_t to) override;
    bool keepMicTake() override;
    void dropMicTake() override;
    bool auditionMicTake() override;
    // Sample management and hearing samples (wave 7; app_samples.cpp).
    bool renameSample(int index, const std::string& name) override;
    bool deleteSample(int index) override;
    void rescanSamples() override;
    bool samplesBusy() const override { return samplesBusy_; }
    uint32_t sampleUsers(int index) const override;
    bool auditionSample(int index, bool asSound) override;
    void stopAudition() override;
    int auditioning() const override;
    float auditionPosition() const override;
    // Updates over Wi-Fi (wave 8; app_updates.cpp).
    const upd::UpdateStatus* updateStatus() const override;
    void checkUpdates() override;
    void installUpdate() override;
    void cancelUpdate() override;
    void goBackVersion() override;
    // Help (wave 9; app_help.cpp).
    const WelcomeText& welcomeText() const override { return welcomeText_; }
    // The welcome card shown at the first start (and by scripts).
    WelcomeCard& welcome() { return welcome_; }
    void showWelcome(const WelcomeText& text);
    TipGiver& tips() { return tips_; }
    const PlayerState& playerState() const { return state_; }
    // The file the rename records are kept in: <data>/samples/renamed.json ("" without a data folder).
    std::string renamesFile() const;
    // The trash's folder for samples: <data>/trash/samples.
    std::string sampleTrashDir() const;

    // The folder new samples go into: <data>/samples ("" without a data folder).
    std::string samplesDir() const;
    // A free name for a new sample: two seaside words, numbered when taken.
    std::string freeSampleName() const;
    // The longest a new sample may be, in frames (kMaxSampleSeconds).
    static int64_t maxSampleFrames();
    // The gain a recording is normalised with stops here (+36 dB): room noise stays noise.
    static constexpr float kMaxMicGain = 63.f;

    // For tests and tools.
    Document& doc() { return doc_; }
    AudioEngine& engine() { return *engine_; }
    const ModuleRegistry& registry() const { return registry_; }
    // To add a test module. Only before any tape uses it, and never while a job is running.
    ModuleRegistry& registryForTests() { return registry_; }
    Studio& studio() { return *studio_; }
    Desk& desk() { return *desk_; }
    Recorder& recorder() { return recorder_; }
    TakeRecorder& takeRecorder() { return takeRec_; }
    // For tests: the memory a recording of sound may count on, in MB. Negative (the start):
    // ask the system.
    static double recordRoomMb;
    const std::string& tapeDir() const { return tapeDir_; }
    int snapshotsSent() const { return snapshots_; }
    bool dirty() const;
    const RoomTimes& roomTimes() const { return totalTimes_; }
    void setJobMode(JobMode mode) { jobMode_ = mode; }
    // True while a print or a save has not landed yet.
    bool working() const { return jobs_.busy(); }
    bool printing() const { return printing_; }
    bool bouncing() const { return bouncing_; }
    // An export is under way, and how far it has got (0..1).
    bool exporting() const { return bool(export_); }
    float exportProgress() const { return export_ ? export_->progress() : 0.f; }
    // The files the last finished export wrote: the mix first.
    const std::vector<std::string>& exportedFiles() const { return exported_; }
    bool saving() const { return saving_; }
    // True from "new tape" (or opening, renaming, or copying a tape) until the open tape has
    // been written and the change is made.
    bool changingTape() const { return switching_; }
    const TapeShelf& shelf() const { return shelf_; }
    // The updater (nullptr when this run has none), and the card shown at start (the offer, or
    // the launcher's note after going back by itself).
    upd::UpdateClient* updater() { return updater_.get(); }
    UpdatesCard& startCard() { return startCard_; }
    // For tests: another updater in place of the one the config made (Live behaviour: the
    // start-up offer, coming up, and the restart). nullptr: none.
    void setUpdateClientForTests(std::unique_ptr<upd::UpdateClient> client, bool live);
    // True once the player has pressed something: no start-up card appears after that.
    bool sessionStarted() const { return sessionStarted_; }

private:
    struct SaveJob;
    struct PrintJob;
    struct BounceJob;
    struct ShelfScan;
    struct NewSample;

    // What is to happen once the open tape has been put away (app_tapes.cpp).
    enum class TapeChange { None, New, Open, Rename, Duplicate };

    void openAtStart();
    bool openTapeDir(const std::string& dir);
    void startNewTape(const std::string& name);
    void finishNewTape();
    void requestTapeChange(TapeChange what, const std::string& name, const std::string& other);
    void completeTapeChange();
    void startCopy(const std::string& name);
    void pollExport();
    void stopExport();
    void tapeChanged();
    void syncEngine();
    void autosave();
    bool jobsInPlace() const;
    std::shared_ptr<SaveJob> makeSaveJob(bool announce);
    void startSave(bool announce, bool inPlace);
    void writeStateSoon();
    // The engine's and the sound device's counts at one moment; two of them make a stretch.
    struct AudioMark {
        uint32_t callbacks = 0, over80 = 0, late = 0;
        double sounding = 0.0, rendering = 0.0;
        uint64_t underruns = 0, sharedBlocks = 0, lateWakes = 0;
        std::chrono::steady_clock::time_point at;
    };
    AudioMark audioMark() const;
    void watchOverload();
    void startSoundRecording(RecordAs as, bool otherMode);
    void printTimes(const char* what, const RoomTimes& times, float worstMs, uint32_t worstWork, double load,
                    const AudioMark& since) const;
    // New samples (app_samples.cpp): once a sample has both its audio and its name, write it and
    // add it to the library; once a frame, take what the microphone has heard.
    void finishSample();
    void pollMic();
    void stopMicTake();
    bool sampleRendering() const;   // a stretch of tape is being rendered into a new sample
    // Hearing a sample (wave 7): the engine is sent the tape's snapshot with the focused track's
    // instrument in it replaced for the moment (app_samples.cpp).
    struct Audition;
    void startAudition(const std::shared_ptr<Audition>& a);
    void endAudition(bool now);
    void tickAudition();
    // Sample names in a tape just opened follow the rename records (wave 7).
    void sampleNamesUpToDate();
    // Updates (app_updates.cpp): made at start; once a frame, the status, the start-up offer,
    // coming up, and the restart; the frame's input while the start-up card is open.
    void startUpdates();
    void liveStart();
    void pollUpdates();
    bool startCardInput(const InputFrame& f);
    void filterSwallowed(InputFrame& f);
    // Help (app_help.cpp): at start, the session's count and the welcome; each frame, the
    // welcome's buttons and the tips.
    void startHelp(bool firstStart);
    bool welcomeInput(const InputFrame& f);
    void pollTips(bool input);

    AppConfig config_;
    ModuleRegistry registry_;
    Document doc_;
    std::unique_ptr<AudioEngine> engine_;
    std::unique_ptr<Studio> studio_;
    std::unique_ptr<Desk> desk_;
    Recorder recorder_;
    TakeRecorder takeRec_;       // sound straight to tape: the track's own, or the microphone
    TapeShelf shelf_;
    PlayerState state_;          // what state.json holds, as last read or written

    std::string tapeName_;
    std::string tapeDir_;
    std::vector<TapeInfo> tapeList_;   // the shelf as the tape browser shows it
    uint32_t tapesRevision_ = 0;

    InputFrame frame_;
    bool haveFrame_ = false;
    bool quit_ = false;
    long updates_ = 0;

    // What the engine was last given.
    uint64_t sentArrangement_ = 0, sentSound_ = 0;
    float sentRate_ = -100.f, sentClick_ = -1.f;
    int snapshots_ = 0;

    // What was last saved, and when the tape last changed.
    uint64_t savedArrangement_ = 0, savedSound_ = 0;
    std::string savedName_;
    uint64_t seenArrangement_ = 0, seenSound_ = 0;
    double changedAt_ = 0.0;
    bool stateDirty_ = false;    // prefs or zoom changed since state.json was written
    double stateChangedAt_ = 0.0;

    // Background work.
    JobMode jobMode_ = JobMode::Auto;
    bool printing_ = false, saving_ = false;
    bool bouncing_ = false;      // a bounce is out; the tape is locked for it as for a print

    // An export (app/export.h) has a thread of its own, so a long one never holds up a save or
    // a print; nothing is locked for it, since it renders from a copy. In scripted runs and
    // tests it is stepped a little each frame on the UI thread instead, so its progress shows
    // and the run does not depend on the machine's speed.
    static constexpr int64_t kExportFramesPerFrame = kSampleRate / 2;
    std::shared_ptr<TapeExport> export_;
    std::thread exportThread_;
    bool exportInPlace_ = false;
    std::vector<std::string> exported_;
    bool switching_ = false;     // a tape change was asked for; the open tape is being written first
    int switchSaves_ = 0;        // saves started for that
    TapeChange change_ = TapeChange::None;   // ... and what the change is
    std::string changeName_, changeOther_;   // the tape it concerns, and (a rename) its new name
    std::thread::id uiThread_;
    std::atomic<int> soundThread_{0};   // 0 not seen yet, 1 the UI thread, 2 a thread of its own

    // A new sample being made, and the microphone (app_samples.cpp).
    std::shared_ptr<NewSample> newSample_;
    CaptureDevice* capture_ = nullptr;
    int micState_ = 0;                 // 0 closed, 1 listening, 2 recording, 3 waiting for sound, 4 a take to trim
    float micLevel_ = 0.f;             // recent peak, 0..1, for the meter
    std::vector<float> micBuf_;        // one frame's read
    int micTrack_ = 0;                 // the track whose sampler gets the recording
    // For the log: what the output went through in the two seconds after the microphone
    // began to listen (the click wave 7 set out to remove would show here as an underrun).
    int micStateSeen_ = 0;
    double micWatchUntil_ = -1.0;
    uint64_t micWatchUnderruns_ = 0;
    uint32_t micWatchLate_ = 0;
    // The microphone's processing (app/mic_input.h), and a take that has stopped and waits to be
    // trimmed and kept: its audio, outline, and the stretch to keep.
    MicInput mic_;
    std::shared_ptr<const std::vector<float>> micTake_;
    std::vector<float> micPeaks_;
    int64_t micFrom_ = 0, micTo_ = 0;
    bool micClipped_ = false;
    // Renaming, deleting, or looking at the samples folder: one at a time, on the worker.
    bool samplesBusy_ = false;
    uint32_t sentLibrary_ = 0;         // the library's revision the engine's snapshot was made with
    // What is being heard (app_samples.cpp), and one waiting for it to finish.
    std::shared_ptr<Audition> audition_, nextAudition_;

    // Time spent per room and the worst audio callback, for the log.
    RoomTimes minuteTimes_, totalTimes_;
    std::chrono::steady_clock::time_point timesPrinted_;
    float minuteWorstMs_ = 0.f, totalWorstMs_ = 0.f;
    uint32_t minuteWorstWork_ = 0, totalWorstWork_ = 0;
    double minuteLoad_ = 0.0, totalLoad_ = 0.0;
    long minuteFrames_ = 0, totalFrames_ = 0;
    AudioHealth health_;         // as the platform last reported it
    int audioThreads_ = 1;       // render threads the engine was given
    uint64_t audioCpus_ = 0;     // the processors they keep to (0: any)
    AudioMark startMark_, minuteMark_;
    // The overload warning: what has been seen, and what is still to be logged.
    uint32_t seenLate_ = 0;
    uint64_t seenUnderruns_ = 0;
    bool toldBluetooth_ = false;   // the strip has said that the sound is on a Bluetooth headset
    uint32_t unloggedLate_ = 0;
    uint64_t unloggedUnderruns_ = 0;
    std::chrono::steady_clock::time_point overloadLogged_;

    // Updates (wave 8).
    std::unique_ptr<upd::UpdateClient> updater_;
    bool updatesLive_ = false;         // the real thing: the start-up offer, coming up, restarting
    upd::UpdateStatus updateStatus_;   // as of this frame
    UpdatesCard startCard_;
    bool sessionStarted_ = false;      // the player has pressed something
    bool startOfferDone_ = false;      // the start-up offer was shown, or can no longer be
    bool cameUp_ = false;
    double restartAt_ = -1.0;
    int exitCode_ = 0;
    uint32_t swallowed_ = 0;           // buttons pressed on the start-up card, kept from the Desk until let go

    // Help (wave 9).
    WelcomeText welcomeText_;          // welcome.txt, as read at start
    WelcomeCard welcome_;
    TipGiver tips_;
    bool firstStart_ = false;          // the data folder had no state.json
    bool sliderSeen_ = false, lastSlider_ = false;

    // Last, so it is the first to go: its thread must be gone before anything it reads is.
    Jobs jobs_;
};

}  // namespace nr
