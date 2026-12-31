// SPDX-License-Identifier: GPL-3.0-or-later
// The audio engine: the realtime side of the renderer, and the offline print and mixdown.
//
// Two threads use an AudioEngine. The audio thread calls render() and nothing else. One control
// thread (the UI thread) calls everything else. Control calls are queued without locks and take
// effect, in order, at the next 64-frame engine block. Nothing is allocated or freed on the
// audio thread: new module instances are made and prepared inside setSnapshot(), and the ones
// they replace come back to be deleted by collectGarbage().
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "audio/live.h"
#include "audio/render_pool.h"
#include "audio/renderer.h"
#include "audio/snapshot.h"
#include "engines/registry.h"
#include "model/project.h"
#include "model/takes.h"

namespace nr {

// One engine block as a recording straight to tape needs it (wave 7): where the block sat on
// the tape, which of the engine's output frames it is, and, when a track is tapped, what that
// track's instrument made. The audio thread hands these out through a queue while a tap is set
// (AudioEngine::setTap) and the transport plays forwards.
struct TapBlock {
    uint32_t tap = 0;            // which setTap() it belongs to (what that call returned)
    uint32_t seq = 0;            // counts every block handed out since the tap was set; a gap
                                 // means the reader fell behind and blocks were lost
    int64_t outFrame = 0;        // the engine's count of output frames at this block's first frame
    Renderer::TapeBlock tape;
    bool hasAudio = false;       // false: no track is tapped (timing only), or it made nothing
    float l[kBlock], r[kBlock];  // the tapped track; not set without hasAudio
};

class AudioEngine {
public:
    // The registry must outlive the engine and must not change while the engine exists.
    explicit AudioEngine(const ModuleRegistry& registry);
    ~AudioEngine();   // the audio thread must have stopped calling render()

    // ---- audio thread ----
    // Writes `frames` interleaved stereo frames; any frame count. The output is the same
    // whatever sizes it is asked for in. `inInterleaved` is the device input (stereo, `frames`
    // frames) or nullptr; for now it only feeds the input meter.
    void render(float* outInterleaved, int frames, const float* inInterleaved);

    // ---- control thread ----
    // Hands over a new picture of the project. Slots whose module id changed get a new
    // instance, made here; a missing id leaves an instrument silent and an effect bypassed.
    // Parameter values, strips, and the master level in the snapshot replace the engine's own
    // wherever they differ. Also calls collectGarbage().
    void setSnapshot(SnapshotPtr snapshot);

    // slot: 0 instrument, 1 FX 1, 2 FX 2. With track == kMasterTrack: 0 master effect,
    // 1 send A effect, 2 send B effect. index as paramIndex(), value 0..1.
    void setParam(int track, int slot, int index, float value);
    // A hand on a parameter of a track's sound (any SoundSlot), over whatever the clips play:
    // Renderer::holdParam. letParam() gives it back.
    void holdParam(int track, int slot, int index, float value);
    void letParam(int track, int slot, int index);
    void setStrip(int track, const Strip& strip);
    void setMasterLevel(float level);

    void noteOn(int track, int note, float velocity);   // live playing; velocity 0..1
    void noteOff(int track, int note);
    void setBend(int track, float semitones);
    void setMod(int track, float amount);
    // Live playing performed on the audio thread (audio/performer.h): strums, arpeggios, slop.
    // A track's settings, and the notes held on it now (count 0 lets go; at most
    // LivePerformer::kMaxHeld are used). `strike`: a new chord or the first key, strummed and
    // restarting an arpeggio; otherwise the held notes only changed.
    void setPerform(int track, const PerformSettings& settings);
    // Listens on a track for the phrase looper's next phrase (model/phrase.h), or stops listening
    // (track -1), keeping what has been played so far; pollPhrase() then has it, with the id given.
    void recordPhrase(int track, int id = 0);
    bool pollPhrase(PlayedPhrase& out);
    void performNotes(int track, const int* notes, int count, float velocity, bool strike);

    void play();
    void stop();                         // also ends a count-in
    void locate(int64_t tapeFrame);
    void setTapeRate(float rate);        // kMinTapeRate..kMaxTapeRate; starts at 1
    void setMetronome(float level);      // 0 = off
    void panic();                        // silence every module at once
    // Pulls the stopped tape across the head at a signed rate (1 = normal speed), sounding
    // what passes; 0 lets go. See Renderer::scrub. Send the rate again whenever it changes.
    void scrub(float rate);
    // One or two bars of clicks with the tape still, then play; the Started event marks the
    // downbeat.
    void countIn(float clickLevel, int bars = 1);

    // ---- recording straight to tape (wave 7) ----
    // From the next block on, hands out a TapBlock for every block the transport plays
    // forwards. `track`: the track whose instrument is tapped (0 to 7); kTapTiming: none, only
    // where the blocks sit (for a recording that takes its sound from the microphone);
    // kTapOff: stop. Returns a number that this tap's blocks carry (TapBlock::tap), so a
    // reader can tell them from a tap set earlier.
    static constexpr int kTapOff = -2, kTapTiming = -1;
    uint32_t setTap(int track);
    // The blocks handed out so far, oldest first. False when there are none.
    bool pollTap(TapBlock& out);
    // How many seconds of blocks the queue holds before the audio thread must drop them.
    static double tapQueueSeconds();

    // Deletes module instances and snapshots the audio thread has finished with.
    void collectGarbage();

    // Events from the audio thread, oldest first. Returns false when there are none.
    bool pollEvent(EngineEvent& out);

    // Callbacks that ran late, oldest first, with what the engine knows about each. Returns
    // false when there are none. (A handful are kept; more than that before the next poll
    // are counted in LiveView::callbacksLate and otherwise forgotten.)
    bool pollIncident(RenderIncident& out);

    // A copy of the audio thread's latest LiveView.
    void readLive(LiveView& out) const;
    int64_t tapeFrame() const;           // the two most-wanted values without the copy
    bool playing() const;

    // Control messages lost because the queue was full (the audio thread was not running).
    uint32_t droppedMessages() const;

    // ---- several threads (audio/render_pool.h) ----
    // How many threads render, the audio thread included; an engine starts with 1, the audio
    // thread alone. More render the tracks side by side with the same output bit for bit,
    // whatever the number. Returns the number in use: fewer than asked if threads could not
    // be started, down to 1. May be called while the audio thread runs.
    int setThreads(int threads, ThreadUse use = ThreadUse::Auto);
    int threads() const;
    // How the render threads, the audio thread included, share their processors with
    // everything else (audio/render_pool.h): on a handheld, short stretches of work and the
    // processors to keep to. It changes when things are rendered, never what. May be called
    // while the audio thread runs. Keeping the audio thread itself to PoolTuning::cpus is up
    // to whoever owns that thread (RenderPool::keepThisThreadTo).
    void setPoolTuning(const PoolTuning& tuning);
    PoolTuning poolTuning() const;
    void readPoolStats(PoolStats& out) const;
    // The render threads' trace, for the benchmark (RenderPool::setTrace). Any thread.
    void setPoolTrace(bool on);
    void readPoolTrace(PoolTrace& out) const;

    // ---- where the time goes (audio/profile.h) ----
    // Times every module and stage from the audio thread's next block on.
    void setProfiling(bool on);
    // The sums so far. Only while the audio thread is not rendering: it writes them unguarded.
    const RenderProfile& profile() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// ---- offline: never call these on the audio thread ----

// Prints one track's clips between two ticks to a new take in `out`: the instrument alone
// (no effect slots, no regions, rate 1, no wobble), through the machine's record stage, with a
// short fade at the end. Place the take as a region at ticksToFrames(tickFrom, bpm). Returns 0
// when there is nothing to print. `in` and `out` may be the same store.
TakeId printRange(const Project& project, const TakeStore& in, const ModuleRegistry& registry,
                  int track, int64_t tickFrom, int64_t tickTo, TakeStore& out);

// Renders the whole mix for tape frames frameFrom..frameTo into interleaved stereo: exactly
// what a new AudioEngine produces after setSnapshot(), locate(frameFrom), and play(), at rate 1
// with the metronome off. The loop is followed if the arrangement has it on.
void renderMix(const Project& project, const TakeStore& takes, const ModuleRegistry& registry,
               int64_t frameFrom, int64_t frameTo, std::vector<float>& outInterleaved);

}  // namespace nr
