// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/app_core.h"

#include <cstdio>
#include <vector>

#include "core/cpu_list.h"
#include "engines/inst/sample_library.h"
#include "model/fs.h"
#include "model/project_io.h"
#include "ui/rooms/edits.h"
#include "ui/scene.h"

namespace nr {

namespace {

ModuleRegistry makeRegistry() {
    ModuleRegistry r;
    registerBuiltinModules(r);
    return r;
}

bool isAbsolute(const std::string& p) {
    return (!p.empty() && (p[0] == '/' || p[0] == '\\')) || (p.size() > 1 && p[1] == ':');
}

// Fills the samplers' library: the sounds shipped with the app first, so their slots never
// move, then the player's own WAV files from <data>/samples, then the shipped textures (which
// take no slot), then the kit folders (shipped, then the player's), so Drift's first 32 slots
// stay as they were.
// This runs before any instrument exists; afterwards the library only grows, on this thread
// (engines/inst/sample_library.h).
void loadSamples(const AppConfig& config, bool log) {
    SampleLibrary& library = sampleLibrary();
    library.clear();
    int shipped = 0, own = 0, shippedKits = 0, ownKits = 0;
    const std::string assets = config.assetDir.empty() ? std::string() : fs::join(config.assetDir, "samples");
    const std::string mine = config.dataDir.empty() ? std::string() : fs::join(config.dataDir, "samples");
    if (!assets.empty()) shipped = library.loadFolder(assets, true);
    if (!mine.empty()) {
        fs::makeDirs(mine);
        own = library.loadFolder(mine);
    }
    if (!assets.empty()) shipped += library.loadUnslotted(fs::join(config.assetDir, "textures"), true);
    if (!assets.empty()) shippedKits = library.loadKits(assets, true);
    if (!mine.empty()) ownKits = library.loadKits(mine, false);
    // The renames the player has made, so old names still find their samples (wave 7).
    if (!mine.empty()) library.setRenames(readSampleRenames(fs::join(mine, "renamed.json")));
    if (log)
        std::fprintf(stderr,
                     "namireel: samples: %d shipped, %d of your own, %d shipped kits, %d kits of your own; %lu MB%s\n",
                     shipped, own, shippedKits, ownKits, (unsigned long)(library.bytes() >> 20),
                     library.refused() > 0 ? " (full: some files were left out)" : "");
}

double secondsSince(std::chrono::steady_clock::time_point then) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - then).count();
}

}  // namespace

bool AppCore::logTimes = true;
double AppCore::recordRoomMb = -1.0;

namespace {

// The memory the system can still give, in MB; negative where it does not say.
double freeMemoryMb() {
#if defined(__linux__)
    if (std::FILE* f = std::fopen("/proc/meminfo", "r")) {
        char line[160];
        double mb = -1.0;
        while (std::fgets(line, sizeof line, f)) {
            long kb = 0;
            if (std::sscanf(line, "MemAvailable: %ld kB", &kb) == 1) {
                mb = (double)kb / 1024.0;
                break;
            }
        }
        std::fclose(f);
        return mb;
    }
#endif
    return -1.0;
}

}  // namespace

// What a save needs, copied on the UI thread so the worker never touches the document.
struct AppCore::SaveJob {
    std::string dir, name;
    Project project;
    std::vector<TakeId> referenced;
    uint64_t arrangementRev = 0, soundRev = 0;
    PlayerState state;
    bool announce = false;
    bool ok = false;
    std::string error;
};

struct AppCore::PrintJob {
    PrintPlan plan;
    Project project;   // as it was when the print was asked for
    TakeId take = 0;
};

AppCore::AppCore(const AppConfig& config)
    : config_(config), registry_(makeRegistry()), shelf_(config.dataDir), uiThread_(std::this_thread::get_id()) {
    static bool scenesRegistered = false;
    if (!scenesRegistered) {
        registerBuiltinScenes();
        scenesRegistered = true;
    }
    loadSamples(config_, logTimes);
    engine_.reset(new AudioEngine(registry_));
    {
        // More render threads when asked for; 0 means as many as suit this machine. They only
        // come in while a tape needs them (audio/render_pool.h).
        const int want = config_.audioThreads == 0 ? RenderPool::defaultThreads() : config_.audioThreads;
        audioThreads_ = engine_->setThreads(want);
        if (logTimes && want > 1)
            std::printf("namireel: audio: %d render thread%s%s\n", audioThreads_, audioThreads_ == 1 ? "" : "s",
                        audioThreads_ < want ? " (more could not be started)" : "; the extra ones work when a tape needs them");
        // On a handheld the render threads keep to some processors and work in short
        // stretches, so that the system's own threads get their turn (audio/render_pool.h).
        audioCpus_ = config_.audioCpusAuto ? RenderPool::cpusAwayFromInterrupts(audioThreads_) : config_.audioCpus;
        if (config_.audioStretchUs > 0 || audioCpus_ != 0) {
            PoolTuning tuning = config_.audioStretchUs > 0 ? PoolTuning::neighbourly(audioCpus_) : PoolTuning();
            if (config_.audioStretchUs > 0) {
                tuning.stretchNs = (uint32_t)config_.audioStretchUs * 1000u;
                tuning.easeNs = tuning.stretchNs / 2;
            }
            tuning.cpus = audioCpus_;
            engine_->setPoolTuning(tuning);
            if (logTimes) {
                std::printf("namireel: audio: render threads keep to processors %s", cpuListText(audioCpus_).c_str());
                if (config_.audioStretchUs > 0)
                    std::printf(" and work no longer than %.2f ms without a short sleep", config_.audioStretchUs / 1000.0);
                std::printf("\n");
            }
        }
    }
    studio_.reset(new Studio(doc_, *engine_, registry_, *this));
    studio_->moves = &recorder_;   // F1 records what the sticks do to the sound, too
    desk_.reset(new Desk(*studio_));
    openAtStart();
    syncEngine();
    startUpdates();
    // The welcome, over anything the updates put up: it comes first (app_help.cpp).
    if (config_.welcome && state_.welcomePending) welcome_.open(welcomeText_);
    timesPrinted_ = std::chrono::steady_clock::now();
    overloadLogged_ = timesPrinted_;
    startMark_ = minuteMark_ = audioMark();
}

AppCore::~AppCore() {
    takeRec_.abort(*studio_);   // a recording of sound that is not yet on the tape is let go
    listen(false);  // the microphone closes; a recording not yet named is let go
    stopExport();   // an export that is not finished is given up, and its half-written file removed
    jobs_.finish();
    if (dirty()) {
        saveNow();
    } else if (stateDirty_) {
        state_.prefs = studio_->prefs;
        state_.zoomBars = studio_->zoomBars;
        shelf_.writeState(state_);
    }
    if (logTimes)
        printTimes("whole run", totalTimes_, totalWorstMs_, totalWorstWork_,
                   totalFrames_ > 0 ? totalLoad_ / double(totalFrames_) : 0.0, startMark_);
}

// ---- tapes ----

void AppCore::openAtStart() {
    // The player's own settings come first: they do not depend on which tape opens.
    firstStart_ = !shelf_.readState(&state_);
    studio_->prefs = state_.prefs;
    studio_->zoomBars = state_.zoomBars;
    startHelp(firstStart_);   // counts this session, before state.json is written below

    if (!config_.openProject.empty() && openTapeDir(config_.openProject)) return;
    const std::string last = state_.lastTape;
    if (!last.empty() && openTapeDir(isAbsolute(last) ? last : shelf_.tapeDir(last))) return;
    startNewTape(shelf_.freeName());
}

bool AppCore::openTapeDir(const std::string& dir) {
    if (!fs::isFile(fs::join(dir, kProjectFileName))) return false;
    std::string error, warnings;
    if (!loadProject(dir, doc_, &error, &warnings)) {
        std::fprintf(stderr, "namireel: cannot open %s: %s\n", dir.c_str(), error.c_str());
        return false;
    }
    if (!warnings.empty()) std::fprintf(stderr, "namireel: %s: %s\n", dir.c_str(), warnings.c_str());
    sampleNamesUpToDate();   // renamed samples go by their new names; nothing to save for that
    tapeDir_ = dir;
    tapeName_ = baseName(dir);
    doc_.setName(tapeName_);
    tapeChanged();
    savedArrangement_ = seenArrangement_ = doc_.arrangementRevision();
    savedSound_ = seenSound_ = doc_.soundRevision();
    state_.lastTape = tapeDir_ == shelf_.tapeDir(tapeName_) ? tapeName_ : tapeDir_;
    shelf_.writeState(state_);
    return true;
}

void AppCore::startNewTape(const std::string& name) {
    makeNewTape(doc_, registry_, name);
    tapeName_ = name;
    tapeDir_ = shelf_.tapeDir(name);
    tapeChanged();
    // Its first save: in place at start-up and in scripted runs, so the tape's folder is there
    // at once; on the worker in the live app, so the frame does not wait for the card.
    startSave(false, jobsInPlace());
}

void AppCore::tapeChanged() {
    Studio& s = *studio_;
    recorder_.abort();
    takeRec_.abort(s);
    s.endScrub();
    engine_->stop();
    engine_->panic();
    s.transport = false;
    s.locate(0);
    s.peaks.clear();
    ++s.tapeSerial;
    desk_->projectChanged();
    s.rec = recorder_.view(0);
}

// Called from update() while a tape change is waited for and no save is out. (newTape() and
// the other changes are in app_tapes.cpp.)
void AppCore::finishNewTape() {
    Studio& s = *studio_;
    if (dirty() && switchSaves_ < 2) {
        // Not written yet, or a sound or mixer change slipped in after the last copy was
        // taken: once more. A save that fails twice is not waited for any longer.
        ++switchSaves_;
        startSave(false, false);
        return;
    }
    switching_ = false;
    s.tapeLocked = false;
    s.lockedFor = "printing";
    completeTapeChange();
}

// ---- saving ----

std::shared_ptr<AppCore::SaveJob> AppCore::makeSaveJob(bool announce) {
    std::shared_ptr<SaveJob> job = std::make_shared<SaveJob>();
    job->dir = tapeDir_;
    job->name = tapeName_;
    job->project = doc_.project();
    job->referenced = doc_.referencedTakes();
    job->arrangementRev = doc_.arrangementRevision();
    job->soundRev = doc_.soundRevision();
    state_.lastTape = tapeDir_ == shelf_.tapeDir(tapeName_) ? tapeName_ : tapeDir_;
    state_.prefs = studio_->prefs;
    state_.zoomBars = studio_->zoomBars;
    stateDirty_ = false;   // this save carries the state with it
    job->state = state_;
    job->announce = announce;
    return job;
}

void AppCore::startSave(bool announce, bool inPlace) {
    if (tapeDir_.empty()) return;
    const std::shared_ptr<SaveJob> job = makeSaveJob(announce);
    saving_ = true;
    jobs_.start(
        [this, job] {
            // Worker thread: copies, the take store (which locks for itself), and the shelf
            // (which is never changed after it is made).
            job->ok = saveProjectParts(job->dir, job->project, doc_.takes(), job->referenced, &job->error);
            if (job->ok) shelf_.writeState(job->state);
        },
        [this, job] {
            saving_ = false;
            if (job->ok) {
                // What changed while the save ran is still unsaved: dirty() compares with these.
                savedArrangement_ = job->arrangementRev;
                savedSound_ = job->soundRev;
                if (job->announce) studio_->say("saved " + job->name);
            } else {
                std::fprintf(stderr, "namireel: cannot save %s: %s\n", job->dir.c_str(), job->error.c_str());
                studio_->say("could not save");
                stateDirty_ = true;
                stateChangedAt_ = changedAt_ = studio_->time;   // try again after the usual wait
            }
        },
        inPlace);
}

void AppCore::saveNow() {
    jobs_.finish();
    startSave(false, true);
}

void AppCore::saveSoon() {
    if (saving_) {
        studio_->say("saving");
        return;
    }
    startSave(true, jobsInPlace());
}

bool AppCore::dirty() const {
    return doc_.arrangementRevision() != savedArrangement_ || doc_.soundRevision() != savedSound_;
}

void AppCore::autosave() {
    const Studio& s = *studio_;
    if (doc_.arrangementRevision() != seenArrangement_ || doc_.soundRevision() != seenSound_) {
        seenArrangement_ = doc_.arrangementRevision();
        seenSound_ = doc_.soundRevision();
        changedAt_ = s.time;
    }
    if (dirty() && !recorder_.on() && !takeRec_.on() && !saving_ && !printing_ && !bouncing_ &&
        s.time - changedAt_ >= kAutosaveSeconds)
        startSave(false, jobsInPlace());
}

void AppCore::prefsChanged() {
    stateDirty_ = true;
    stateChangedAt_ = studio_->time;
}

// The player's state alone, once the sheet has been left alone for a moment.
void AppCore::writeStateSoon() {
    if (!stateDirty_ || saving_ || studio_->time - stateChangedAt_ < kStateDelaySeconds) return;
    state_.prefs = studio_->prefs;
    state_.zoomBars = studio_->zoomBars;
    stateDirty_ = false;
    const PlayerState copy = state_;
    jobs_.start([this, copy] { shelf_.writeState(copy); }, Jobs::Fn(), jobsInPlace());
}

void AppCore::quit() {
    quit_ = true;
    saveNow();
}

// ---- printing ----

void AppCore::printClip(uint32_t clipId) {
    Studio& s = *studio_;
    if (printing_ || bouncing_) {
        s.say(printing_ ? "still printing" : "still bouncing");
        return;
    }
    if (recorder_.on() || takeRec_.on()) {
        s.say("stop recording to print");
        return;
    }
    if (s.refusedWhileLocked()) return;   // a tape being put away is not printed to
    const std::shared_ptr<PrintJob> job = std::make_shared<PrintJob>();
    if (!planPrint(s, clipId, &job->plan)) return;
    job->project = doc_.project();
    printing_ = true;
    s.tapeLocked = true;   // until the take is on the tape: see the top of app_core.h
    s.busy = "printing";
    jobs_.start(
        [this, job] {
            // Worker thread: the copy, the registry (never changed while the app runs), and
            // the take store.
            job->take = printRange(job->project, doc_.takes(), registry_, job->plan.track, job->plan.tickFrom,
                                   job->plan.tickTo, doc_.takes());
        },
        [this, job] {
            printing_ = false;
            studio_->tapeLocked = false;
            finishPrint(*studio_, job->plan, job->take);
        },
        jobsInPlace());
}

bool AppCore::jobsInPlace() const {
    if (jobMode_ == JobMode::InPlace) return true;
    if (jobMode_ == JobMode::Worker) return false;
    const int sound = soundThread_.load(std::memory_order_relaxed);
    if (sound != 0) return sound == 1;
    // No sound has been asked for yet. A scripted run asks in its very first frame; a live run
    // whose sound device failed never does, and should not stall its frames for that.
    return updates_ < 60;
}

// ---- transport ----

void AppCore::togglePlay() {
    Studio& s = *studio_;
    if (s.transport) {
        recorder_.requestStop(s);   // a count-in is called off here
        engine_->stop();
        s.transport = false;
    } else {
        s.endScrub();
        engine_->play();
        s.transport = true;
    }
}

void AppCore::toggleRecord(bool otherMode) {
    Studio& s = *studio_;
    if (recorder_.on()) {
        recorder_.requestStop(s);
    } else if (takeRec_.on()) {
        s.say("laying the take down");   // the last one is a moment from the tape
    } else if (!s.refusedWhileLocked()) {   // a recording would edit the tape under a print
        if (s.prefs.recordAs == RecordAs::Notes) {
            recorder_.start(s, otherMode);
        } else if (s.prefs.recordAs == RecordAs::Chords) {
            // The chords of the chord surface, to the lane: another surface has none to give.
            if (!ChordSurface::on(s)) {
                s.say("record as chords: select + l1 plays chords", 3.0);
                return;
            }
            recorder_.start(s, otherMode, Recorder::What::Chords);
            if (recorder_.on()) s.say("recording chords to the lane");
        }
        else startSoundRecording(s.prefs.recordAs, otherMode);
    }
}

// F1 with "record as" on the track's sound or the microphone: the Recorder runs the transport
// as it does for notes, and the TakeRecorder gathers the sound (app/take_recorder.h).
void AppCore::startSoundRecording(RecordAs as, bool otherMode) {
    Studio& s = *studio_;
    const bool mic = as == RecordAs::Mic;
    if (mic && !capture_) {
        s.say("no microphone");
        return;
    }
    if (mic && micState_ != 0) {
        s.say("the record panel has the microphone");
        return;
    }
    const bool wasRunning = s.transport;
    const double before = s.tapePos();
    recorder_.start(s, otherMode, Recorder::What::Sound);
    if (!recorder_.on()) return;   // it has said why
    takeRec_.log = logTimes;
    const double room = recordRoomMb >= 0.0 ? recordRoomMb : freeMemoryMb();
    // The take's mode is the one the Recorder fixed at the start (Select + F1 turns it round
    // for one take); the microphone's gain is the record panel's.
    if (takeRec_.start(s, recorder_, mic ? TakeRecorder::Source::Mic : TakeRecorder::Source::Track, recorder_.mode(s), capture_,
                       room, config_.micTripFrames, s.prefs.micGainDb)) {
        s.say(mic ? "recording the microphone" : "recording the track's sound");
        return;
    }
    // It cannot (and has said why): the transport goes back to how it was.
    recorder_.abort();
    if (!wasRunning) {
        engine_->stop();
        s.transport = false;
        s.locate((int64_t)before);
    }
}

void AppCore::setOutputLatency(int frames) { recorder_.setLatency(frames); }

void AppCore::renderAudio(float* out, int frames, const float* in) {
    // Which thread pulls the sound decides where jobs run (see the top of app_core.h).
    if (soundThread_.load(std::memory_order_relaxed) == 0)
        soundThread_.store(std::this_thread::get_id() == uiThread_ ? 1 : 2, std::memory_order_relaxed);
    engine_->render(out, frames, in);
}

// ---- the frame ----

void AppCore::input(const InputFrame& frame) {
    frame_ = frame;
    haveFrame_ = true;
}

void AppCore::update(double dt) {
    const std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();
    ++updates_;
    Studio& s = *studio_;
    s.dt = (float)dt;
    s.time += dt;
    s.tick();

    jobs_.poll();
    if (switching_ && !saving_) finishNewTape();
    pollExport();
    pollMic();

    bool input = false;
    if (haveFrame_) {
        const InputFrame& in = frame_;
        input = in.pressed != 0 || in.eventCount > 0 || in.lx > 0.3f || in.lx < -0.3f || in.ly > 0.3f || in.ly < -0.3f ||
                in.rx > 0.3f || in.rx < -0.3f || in.ry > 0.3f || in.ry < -0.3f || (sliderSeen_ && in.play != lastSlider_);
        sliderSeen_ = true;
        lastSlider_ = in.play;
        // The welcome, then the start-up card (an update on offer, or the launcher's note), have
        // the buttons while they are up. Anything pressed elsewhere starts the session: no card
        // comes after that.
        if (welcomeInput(frame_)) {
            s.in = frame_;   // the slider and the sticks as they are, for what is drawn
        } else if (!startCardInput(frame_)) {
            InputFrame f = frame_;
            filterSwallowed(f);
            const float stick = 0.5f;
            if (f.pressed != 0 || f.eventCount > 0 || f.lx > stick || f.lx < -stick || f.ly > stick || f.ly < -stick ||
                f.rx > stick || f.rx < -stick || f.ry > stick || f.ry < -stick)
                sessionStarted_ = true;
            desk_->input(f);
        }
        haveFrame_ = false;
    }
    if (startCard_.isOpen()) startCard_.update(s);
    desk_->update();
    pollUpdates();

    EngineEvent e;
    while (engine_->pollEvent(e)) {
        recorder_.event(s, e);
        if (e.type == EngineEventType::ReachedEnd) s.transport = false;
    }
    recorder_.finish(s);
    recorder_.tick(s);
    if (takeRec_.on()) {
        // Sound straight to tape: what has arrived since the last frame, and the take itself
        // once the recording has stopped. Before the engine is synced, so a take laid down
        // now is in the snapshot it gets below.
        TakeRecorder::OutputTiming out;
        out.timed = health_.outputTimed;
        out.framesAtZero = health_.outputFramesAtZero;
        out.restarts = health_.outputRestarts;
        out.latencyFrames = recorder_.latency();
        takeRec_.pump(s, recorder_, out);
        if (takeRec_.full() && recorder_.on()) {
            recorder_.requestStop(s, takeRec_.endFrame());
            s.say("the take is full", 3.0);
        }
    }

    tickAudition();
    syncEngine();
    recorder_.afterSync(s);
    engine_->collectGarbage();
    engine_->readLive(s.live);
    if (config_.virtualTime) s.live.load = s.live.loadWorst = 0.f;   // a real clock against made-up time: not shown
    watchOverload();
    s.rec = recorder_.view(s.playheadTick());
    if (takeRec_.on()) s.rec.passes = takeRec_.report().passes;
    if (s.rec.counting && s.live.counting && s.live.countBeat > 0) {
        // One bar counts its beats; two count "1.3", bar and beat.
        const Arrangement& a = s.arr();
        const int perBar = a.sigNum > 0 ? a.sigNum : 4;
        const int beat = s.live.countBeat - 1;
        char buf[32];
        if (s.prefs.countIn > 1) std::snprintf(buf, sizeof buf, "count-in %d.%d", beat / perBar + 1, beat % perBar + 1);
        else std::snprintf(buf, sizeof buf, "count-in %d", beat % perBar + 1);
        s.say(buf, 0.5);
    } else if (s.rec.preroll) {
        s.say(s.rec.punch ? "punch in ahead" : "pre-roll", 0.5);
    }
    // The record panel listening, or a microphone take to tape: either is the microphone in use.
    const int micUse = micState_ != 0 ? micState_ : (takeRec_.usingMic() ? 100 : 0);
    if (micUse != micStateSeen_) {
        if (micStateSeen_ == 0 && micUse != 0 && !config_.virtualTime) {
            micWatchUntil_ = s.time + 2.0;
            micWatchUnderruns_ = health_.underruns;
            micWatchLate_ = s.live.callbacksLate;
        }
        micStateSeen_ = micUse;
    }
    if (micWatchUntil_ >= 0.0 && s.time >= micWatchUntil_) {
        if (logTimes) {
            std::printf("namireel: microphone: the two seconds after it began to listen: %llu underruns, %u late callbacks\n",
                        (unsigned long long)(health_.underruns - micWatchUnderruns_), s.live.callbacksLate - micWatchLate_);
            std::fflush(stdout);
        }
        micWatchUntil_ = -1.0;
    }
    autosave();
    writeStateSoon();
    if (export_ && !printing_ && !bouncing_) {
        char buf[24];
        std::snprintf(buf, sizeof buf, "exporting %d %%", int(export_->progress() * 100.f));
        s.busy = buf;
    } else {
        s.busy = printing_ ? "printing"
                           : (bouncing_ ? "bouncing" : (sampleRendering() ? "sampling" : (saving_ ? "saving" : "")));
        if (s.busy.empty() && takeRec_.on() && !s.rec.counting) {
            // What a recording of sound is doing: "sound 0:12", "mic 1:05".
            const int secs = int(takeRec_.seconds());
            char buf[24];
            std::snprintf(buf, sizeof buf, "%s %d:%02d", takeRec_.source() == TakeRecorder::Source::Mic ? "mic" : "sound", secs / 60,
                          secs % 60);
            s.busy = buf;
        }
    }
    pollTips(input);

    // For the log: this frame's update time, and the worst the audio thread reported.
    const double took = secondsSince(began);
    minuteTimes_.addUpdate(desk_->room(), took);
    totalTimes_.addUpdate(desk_->room(), took);
    if (s.live.worstMs > minuteWorstMs_) {
        minuteWorstMs_ = s.live.worstMs;
        minuteWorstWork_ = s.live.worstWork;
    }
    if (s.live.worstMs > totalWorstMs_) {
        totalWorstMs_ = s.live.worstMs;
        totalWorstWork_ = s.live.worstWork;
    }
    minuteLoad_ += (double)s.live.load;
    totalLoad_ += (double)s.live.load;
    ++minuteFrames_;
    ++totalFrames_;
    if (secondsSince(timesPrinted_) >= kTimesEverySeconds) {
        if (logTimes)
            printTimes("last minute", minuteTimes_, minuteWorstMs_, minuteWorstWork_,
                       minuteFrames_ > 0 ? minuteLoad_ / double(minuteFrames_) : 0.0, minuteMark_);
        minuteMark_ = audioMark();
        minuteTimes_.clear();
        minuteWorstMs_ = 0.f;
        minuteWorstWork_ = 0;
        minuteLoad_ = 0.0;
        minuteFrames_ = 0;
        timesPrinted_ = std::chrono::steady_clock::now();
    }
}

AppCore::AudioMark AppCore::audioMark() const {
    const LiveView& live = studio_->live;
    AudioMark m;
    m.callbacks = live.callbacks;
    m.over80 = live.callbacksOver80;
    m.late = live.callbacksLate;
    m.sounding = live.soundingSeconds;
    m.rendering = live.soundingRenderSeconds;
    m.underruns = health_.underruns;
    m.lateWakes = health_.lateWakes;
    PoolStats pool;
    engine_->readPoolStats(pool);
    m.sharedBlocks = pool.sharedBlocks;
    m.at = std::chrono::steady_clock::now();
    return m;
}

// A callback that ran late, or an output that ran dry, makes the load figure warn for a couple
// of seconds and leaves a line in the log (one a second at most). Nothing that plays changes.
void AppCore::watchOverload() {
    Studio& s = *studio_;
    // The sound moved to a Bluetooth headset, or back: say so once. A headset is late by its
    // own radio and decoder, a fifth of a second or so, which playing in time can feel.
    if (health_.bluetooth != toldBluetooth_) {
        toldBluetooth_ = health_.bluetooth;
        s.say(toldBluetooth_ ? "sound: bluetooth headset (a little late)" : "sound: the brick's own", 3.0);
    }
    const uint32_t late = s.live.callbacksLate - seenLate_;
    const uint64_t under = health_.underruns >= seenUnderruns_ ? health_.underruns - seenUnderruns_ : 0;
    seenLate_ = s.live.callbacksLate;
    seenUnderruns_ = health_.underruns;
    // What the engine can say about each late callback: one line each, a few a second at most.
    RenderIncident inc;
    for (int shown = 0; engine_->pollIncident(inc); ++shown) {
        if (config_.virtualTime || !logTimes || shown >= 4) continue;
        char work[96];
        std::printf("namireel: audio: late callback %u: %.2f ms of a %.2f ms period, %.2f ms after the one before began; the audio "
                    "thread was on processor %d (%d at its end), on a processor for %.2f ms of it",
                    inc.callback, (double)inc.ms, (double)inc.periodMs, (double)inc.sinceLastMs, (int)inc.cpuBefore,
                    (int)inc.cpuAfter, (double)inc.ownCpuMs);
        if (inc.waitedFor > 0)
            std::printf("; it waited %.2f ms for a track render thread %d held (last on processor %d)", (double)inc.waitMs,
                        (int)inc.waitedFor + 1, (int)inc.workerCpu[inc.waitedFor - 1]);
        else if (inc.threads > 1) std::printf("; it waited for no other thread");
        std::printf("; with: %s\n", engineWorkText(inc.work, work, (int)sizeof work));
        std::fflush(stdout);
    }
    if (config_.virtualTime) return;
    if (late > 0 || under > 0) {
        s.overloadUntil = s.time + Studio::kOverloadShowSeconds;
        unloggedLate_ += late;
        unloggedUnderruns_ += under;
    }
    if ((unloggedLate_ > 0 || unloggedUnderruns_ > 0) && secondsSince(overloadLogged_) >= 1.0) {
        if (logTimes) {
            std::printf("namireel: audio: overload: %u late callback%s, %lu underrun%s; the longest lately %.2f ms\n",
                        unloggedLate_, unloggedLate_ == 1 ? "" : "s", (unsigned long)unloggedUnderruns_,
                        unloggedUnderruns_ == 1 ? "" : "s", (double)s.live.worstMs);
            std::fflush(stdout);
        }
        unloggedLate_ = 0;
        unloggedUnderruns_ = 0;
        overloadLogged_ = std::chrono::steady_clock::now();
    }
}

void AppCore::printTimes(const char* what, const RoomTimes& times, float worstMs, uint32_t worstWork, double load,
                         const AudioMark& since) const {
    times.print(what);
    const AudioMark now = audioMark();
    // While sounding: the tape moving, or something to be heard. The plain average also
    // counts the time the tape stood still, when a callback has next to nothing to do.
    const double sounding = now.sounding - since.sounding;
    const double busy = sounding > 0.0 ? (now.rendering - since.rendering) / sounding : 0.0;
    const double elapsed = std::chrono::duration<double>(now.at - since.at).count();
    const double shared = elapsed > 0.0 ? double(now.sharedBlocks - since.sharedBlocks) * kBlock / kSampleRate / elapsed : 0.0;
    char work[96];
    std::printf("namireel: audio: %s: worst callback %.2f ms (with: %s), render load %.1f%% while sounding (%.0f s), "
                "%.1f%% on average; %d thread%s",
                what, (double)worstMs, engineWorkText(worstWork, work, (int)sizeof work), busy * 100.0, sounding, load * 100.0,
                audioThreads_, audioThreads_ == 1 ? "" : "s");
    if (audioThreads_ > 1) std::printf(" (sharing %.0f%% of the time)", shared * 100.0);
    std::printf("; callbacks over 80%%: %u, over 100%%: %u; underruns: %lu; late wake-ups from the device: %lu\n",
                now.over80 - since.over80, now.late - since.late, (unsigned long)(now.underruns - since.underruns),
                (unsigned long)(now.lateWakes - since.lateWakes));
    std::fflush(stdout);
}

void AppCore::syncEngine() {
    // The library too (wave 7): a sample renamed, deleted, or added changes what names resolve to.
    const uint32_t library = sampleLibrary().revision();
    if (doc_.arrangementRevision() != sentArrangement_ || doc_.soundRevision() != sentSound_ || library != sentLibrary_) {
        endAudition(true);   // what was being heard ends: the tape's own snapshot goes now
        engine_->setSnapshot(makeSnapshot(doc_.project(), doc_.takes()));
        sentArrangement_ = doc_.arrangementRevision();
        sentSound_ = doc_.soundRevision();
        sentLibrary_ = library;
        ++snapshots_;
        desk_->afterSnapshot();
    }
    const Project& p = doc_.project();
    if (p.tapeRate != sentRate_) {
        engine_->setTapeRate(p.tapeRate);
        sentRate_ = p.tapeRate;
    }
    // The click follows the recorder: heard while recording even when its own level is 0, if
    // the player wants that.
    const float click = recorder_.clickLevel(*studio_);
    if (click != sentClick_) {
        engine_->setMetronome(click);
        sentClick_ = click;
    }
}

void AppCore::draw(Canvas& canvas) {
    const std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();
    // The welcome covers everything but the hint bar: the room is not drawn under it.
    if (!welcome_.isOpen()) desk_->draw(canvas);
    if (startCard_.isOpen() || welcome_.isOpen()) {
        // Over the room, with their own hints in place of the room's. The welcome is on top.
        std::vector<kit::Hint> hints;
        if (welcome_.isOpen()) {
            welcome_.draw(canvas);
            welcome_.hints(hints);
        } else {
            startCard_.draw(canvas, *studio_);
            startCard_.hints(*studio_, hints);
        }
        const Rect r = layout::kHints;
        canvas.fillRect(r.x, r.y, r.w, r.h, theme().background);
        kit::drawHints(canvas, hints, studio_->play, nullptr);
    }
    const double took = secondsSince(began);
    minuteTimes_.addDraw(desk_->room(), desk_->current().page, took);
    totalTimes_.addDraw(desk_->room(), desk_->current().page, took);
}

}  // namespace nr
