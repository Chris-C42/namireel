// SPDX-License-Identifier: GPL-3.0-or-later
// The one renderer behind the realtime engine, print, and mixdown (DESIGN.md section 5).
//
// It turns a Snapshot plus a set of module instances into audio, one kBlock-frame block at a
// time. It owns no threads and no queues: AudioEngine feeds it messages on the audio thread,
// and the offline functions drive it directly. Nothing in here allocates, frees, or locks
// once it is constructed, apart from the helpers marked "control thread".
//
// Several threads. A block has three parts: the transport (where its samples sit on the tape),
// each track (its events at the block's edge: clip notes, locks, automation, modulation; then
// its audio: tape, instrument, effects, strip), and the mix (the tracks summed in track order,
// the sends, the master). The first and last always run on the thread that called
// renderBlock(). A track touches nothing but its own state and its own buffers, so a
// TrackRunner may hand the tracks to other threads; whoever renders a track, and in whatever
// order, the sums are made afterwards in track order, so the output is the same bit for bit.
// Without a runner the calling thread renders every track itself.
#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "audio/limiter.h"
#include "audio/live.h"
#include "audio/machine.h"
#include "audio/machine_colour.h"
#include "audio/master_chain.h"
#include "audio/modulation.h"
#include "audio/profile.h"
#include "audio/snapshot.h"
#include "core/slots.h"
#include "core/types.h"
#include "engines/module.h"
#include "engines/registry.h"
#include "model/project.h"

namespace nr {

// Slots as used by setParam and by AutoLane::slot are SoundSlot values (core/slots.h).
// setParam(kMasterTrack, slot, ...) reaches the shared effects.
constexpr int kMasterTrack = kTracks;
constexpr int kSlotMasterFx = 0;
constexpr int kSlotSendA = 1;
constexpr int kSlotSendB = 2;

// Scrubbing: the tape pulled across the head by hand while the transport is stopped.
constexpr float kMaxScrubRate = 256.f;     // the fastest the tape may be wound, in tape rates
constexpr float kScrubSlowRate = 0.25f;    // below this the tape's level falls away with its speed
constexpr float kScrubTrueRate = 4.f;      // up to this (two octaves) everything keeps its true pitch
                                           // and level; faster, the tape fades by 12 dB an octave
constexpr float kScrubNotesRate = 8.f;     // faster than this, clips stay silent
// The level of the tape's audio at a scrub rate, 0..1.
float scrubLevel(double rate);

// How the mixer's 0..1 values become gains, so the UI can show the same numbers.
float stripLevelToGain(float level);    // 0.75 is unity; 1 is about +5 dB
float masterLevelToGain(float level);   // 0.8 is unity; 1 is about +3.9 dB
float sendLevelToGain(float send);      // 1 is unity
void panToGains(float pan, float& left, float& right);   // equal power; centre is exactly 1 and 1

// One module instance per slot. Raw pointers: the renderer uses them, something else owns them.
struct ModuleSet {
    Instrument* instrument[kTracks];
    Effect* fx[kTracks][2];
    Modulator* mod[kTracks];
    Modulator* modB[kTracks];        // the second source
    Effect* sendFx[2];
    Effect* masterFx;
    ModuleSet();
    void destroy();   // control thread: deletes every instance and clears the pointers
};

// A snapshot on its way to the renderer, with new instances for the slots whose module changed.
// After Renderer::applySnapshot() it holds what the renderer no longer needs: the previous
// snapshot and the replaced instances, ready to be destroyed on the control thread.
struct SnapshotPacket {
    SnapshotPtr snapshot;
    ModuleSet modules;
    bool swapInstrument[kTracks];
    bool swapFx[kTracks][2];
    bool swapMod[kTracks];
    bool swapModB[kTracks];
    bool swapSendFx[2];
    bool swapMasterFx;
    SnapshotPacket();
};

// The control thread's record of which module id sits in each slot of a renderer.
struct SlotIds {
    std::string instrument[kTracks];
    std::string fx[kTracks][2];
    std::string mod[kTracks];
    std::string modB[kTracks];
    std::string sendFx[2];
    std::string masterFx;
};

// Control thread. A new instance, prepared at kSampleRate and loaded with the state's parameter
// values; nullptr when the id is empty or the registry has no such module. The caller owns it.
Instrument* makePreparedInstrument(const ModuleRegistry& registry, const ModuleState& state);
Effect* makePreparedEffect(const ModuleRegistry& registry, const ModuleState& state);
Modulator* makePreparedModulator(const ModuleRegistry& registry, const ModuleState& state);

// Control thread. Builds the packet for `snapshot`: every slot whose id differs from `ids` gets
// a new prepared instance with the snapshot's parameter values (nullptr when the registry has
// no such module), and `ids` is updated to match.
SnapshotPacket* makePacket(const SnapshotPtr& snapshot, const ModuleRegistry& registry, SlotIds& ids);
// Control thread. Deletes the packet and every module instance it holds.
void destroyPacket(SnapshotPacket* packet);

class Renderer;

// Something that can render a block's tracks on more than one thread (audio/render_pool.h).
class TrackRunner {
public:
    virtual ~TrackRunner() {}
    // Calls r.runTrack(tracks[i]) once for every i < count, on the calling thread and any
    // others, and returns when all of them have finished. `tracks` is in the order of what
    // each cost last time, dearest first.
    virtual void runTracks(Renderer& r, const int* tracks, int count) = 0;
};

class Renderer {
public:
    Renderer();   // control thread; starts with an empty tape, stopped at frame 0

    // ---- commands: call between blocks, in the order they should take effect ----
    void applySnapshot(SnapshotPacket& packet);
    void setParam(int track, int slot, int index, float value);
    // A hand on one of a track's parameters (any SoundSlot): it stays at this value, whatever the
    // sound or the clips under the tape say, until letParam(); then what plays there takes over
    // again, or the sound's own value. Each call raises a ParamHeld event with the tape position
    // where it took effect, and letting go a ParamLet, for recording the move (app/recorder.h).
    void holdParam(int track, int slot, int index, float value);
    void letParam(int track, int slot, int index);
    void setStrip(int track, const Strip& strip);
    void setMasterLevel(float level);
    void noteOn(int track, int note, float velocity);
    void noteOff(int track, int note);
    void setBend(int track, float semitones);
    void setMod(int track, float amount);
    void play();
    void stop();                       // also ends a count-in
    // Moves the tape. With the tape standing still this is a fresh start: the machine's
    // wobble, hiss, and noise begin again from their seed, so a render from here is always
    // the same. With the tape moving (playing, or pulled by hand) it is a jump: over the next
    // block each track's tape audio crossfades from where it was to where it now is, clip
    // notes are let go, and the machine carries on as it was, so there is nothing to click
    // however often it is asked. Its cost is that one block's second read of the regions.
    void locate(int64_t tapeFrame);
    void setTapeRate(float rate);
    void setMetronome(float level);
    void panic();
    // While the transport is stopped, moves the tape at this signed rate (1 = normal speed)
    // and plays what passes: regions and clips, backwards for a negative rate. It is not
    // playing: no loop, no metronome, no events, and it stops at the tape's ends. The rate
    // is approached over a few blocks, and 0 ends the scrub. Ignored while playing.
    void scrub(float rate);
    // Bars of clicks (1 or 2) at the tempo with the tape standing still, then play() on the
    // downbeat (the Started event marks it). clickLevel 0..1. Ignored while playing.
    void countIn(float clickLevel, int bars = 1);

    // Print mode, for offline use: from now on renderBlock() writes only this track's
    // instrument, before its effect slots and its strip, so without its sends too: the printed
    // region goes through the track's effects, strip, and sends live, as the clip did. Clip notes sound only when they start
    // inside [frameFrom, frameTo). The tape runs at rate 1 without wobble and ignores the loop.
    void setPrintMode(int track, int64_t frameFrom, int64_t frameTo);

    // Renders exactly kBlock frames.
    void renderBlock(float* left, float* right);

    // ---- a tap for recording straight to tape (wave 7; audio/engine.h, TapBlock) ----
    // From the next block on, each block keeps what this track's instrument made: after its
    // amp envelope, before the tape's audio and the effects join it, which is where a print
    // is taken. -1 (the start): no tap. Call between blocks.
    void setTap(int track) { tapTrack_ = track < kTracks ? track : -1; }
    // After renderBlock(): the tapped block, kBlock frames a side. Null when there is no tap
    // or the track made nothing this block (no instrument, or it is switched off).
    const float* tapLeft() const { return tapHas_ ? tapL_ : nullptr; }
    const float* tapRight() const { return tapHas_ ? tapR_ : nullptr; }
    // Where the block just rendered sat on the tape, for whoever records from it.
    struct TapeBlock {
        bool recording = false;        // the transport played this block forwards (no count-in, no scrub)
        bool wrapped = false;          // ... and went round the loop in it
        bool jumped = false;           // ... after the tape had been moved (locate) since the block before
        double rate = 0.0;             // tape frames per output frame over this block
        int nseg = 0;                  // the stretches of tape it covers: two when it wrapped
        double start[2] = {0.0, 0.0};  // the tape position of each stretch's first frame
        int first[2] = {0, 0};         // ... which frame of the block that is
        int count[2] = {0, 0};         // ... and how many frames
    };
    const TapeBlock& tapeBlock() const { return tapeBlk_; }

    // ---- several threads, and where the time goes ----
    // Who renders the tracks of each block from now on; nullptr (the start) is the calling
    // thread alone. Call between blocks. The output does not depend on it.
    void setTrackRunner(TrackRunner* runner) { runner_ = runner; }
    // One track's part of the block under way. For a TrackRunner's threads, and only while
    // renderBlock() is inside runTracks().
    void runTrack(int track);
    // What each track's part of the last block took, and all of them together (the work, not
    // the wait: with several threads the block itself takes less). Only measured while there
    // is a runner or profiling is on; 0 otherwise.
    uint32_t trackNs(int track) const { return work_[track & (kTracks - 1)].ns; }
    uint32_t tracksNs() const { return tracksNs_; }
    // Times every module and stage into profile() from now on. Call between blocks.
    void setProfiling(bool on) { profiling_ = on; }
    const RenderProfile& profile() const { return profile_; }
    void clearProfile() { profile_ = RenderProfile(); }

    // Events raised by commands and blocks since the last clearEvents().
    int eventCount() const { return eventCount_; }
    const EngineEvent& event(int i) const { return events_[i]; }
    void clearEvents() { eventCount_ = 0; }

    // Fills everything except the input peak and the load figures. With `modules`, also asks
    // each module instance for its LiveState.
    void fillLive(LiveView& out, bool modules) const;

    double tapePos() const { return pos_; }
    bool playing() const { return playing_; }
    bool counting() const { return counting_; }
    bool scrubbing() const { return !playing_ && scrubNow_ != 0.0; }
    uint32_t clipNotesStarted() const;   // since construction, all tracks
    const Snapshot& snapshot() const { return *snap_; }
    ModuleSet& modules() { return mods_; }   // for teardown on the control thread
    const SendBus& bus(int k) const { return buses_[k & 1]; }
    const MasterChain& chain() const { return chain_; }

private:
    enum { kMaxClipNotes = 64, kMaxEvents = 128, kClickLen = 1440, kRampBlocks = 8 };

    struct SlotState {
        uint32_t valid = 0;                      // bit i: the module declares parameter i
        uint32_t autoNow = 0, autoPrev = 0;      // parameters under automation this block / last block
        uint32_t locked = 0;                     // parameters a pattern step holds (audio/pattern_locks.cpp)
        uint32_t curved = 0;                     // ... and those a clip's move holds (audio/clip_moves.cpp)
        float base[kParamsPerModule] = {};       // the sound's own values
        float sent[kParamsPerModule] = {};       // what the module was last told
    };
    struct Ramp {
        float cur = 0.f, target = 0.f, step = 0.f;
        int left = 0;
        void jump(float v);
        void aim(float v);
        float advance(float& from);              // moves one block on; returns the end value
    };
    struct ClipNote {
        // Tape frame where the note is let go: its end when the tape runs forwards, its start
        // when the tape runs backwards (the note then sounds from its end down to its start).
        double off;
        uint8_t pitch;
    };
    struct Segment {
        double start;                            // tape position of its first sample
        int first, count;                        // samples of the block it covers
    };
    // What every track needs to know about the block under way. Written before the tracks are
    // rendered and only read while they are.
    struct BlockInfo {
        // For the track's events at the block's edge.
        bool running = false;                    // the tape moves: playing, or pulled by hand
        bool forward = false, backward = false;  // clips play, and which way
        bool wrapped = false;
        double p0 = 0.0;                         // the tape position of the block's first sample
        double noteFrom = 0.0, noteTo = 0.0;     // the stretch of tape whose notes start in this block
        double lockTick = 0.0;                   // where pattern locks are read (audio/pattern_locks.cpp)
        float transpose = 0.f;
        // For its audio.
        double eff = 0.0;                        // the tape's rate over this block; 0 when it stands still
        Segment seg[2];
        int nseg = 0;
        int covered = 0;                         // samples of the block the segments cover
        bool scrub = false;
        float scrubFrom = 0.f, scrubTo = 0.f;    // the hand-pulled tape's level at the block's ends
        bool jumped = false;                     // the tape jumped just before this block (locate() while moving)
        double jumpFrom = 0.0;                   // ... from here: where this block would have started
        float dropGain = 1.f;
        HostClock clock;
    };
    // One track's part of a block: its buffers and what the mix needs to know. Whichever
    // thread renders the track writes here and nowhere else.
    struct TrackWork {
        float l[kBlock], r[kBlock];              // the track after its strip
        float rl[kBlock], rr[kBlock];            // its tape audio
        float sg0[2] = {0.f, 0.f}, sg1[2] = {0.f, 0.f};   // its send gains at the block's ends
        bool mixed = false;                      // it has something for the mix this block
        uint32_t ns = 0;                         // how long it took
        float cost = 0.f;                        // ... smoothed, for sharing the tracks out
    };
    // A module swapped while it sounds takes its sound with it. The step that would leave is
    // carried on from the last sample and eased away over kMendBlocks, so a patch switched while
    // playing does not click (wave 11). Nothing is touched when no module was swapped.
    static constexpr int kMendBlocks = 4;   // 5.3 ms
    struct Mend {
        float last[2] = {0.f, 0.f};         // the last sample that went through here
        float step[2] = {0.f, 0.f};
        int left = 0;
        void begin() { left = last[0] != 0.f || last[1] != 0.f ? kMendBlocks : 0; }
        // One block. `alone`: what sounded was a part of l and r that is no longer in them (an
        // instrument taken out beside tape that plays on).
        void run(float* l, float* r, bool alone = false);
        void silent() { last[0] = last[1] = 0.f; }
    };

    struct TrackState {
        SlotState slots[3];
        Mend mendInst, mendFx;                   // after the instrument, and after both effects
        ClipNote sounding[kMaxClipNotes];
        int soundingCount = 0;
        int clipDir = 0;                         // direction the sounding clip notes were started in
        float transpose = 0.f;
        Strip strip;
        Ramp gainL, gainR, send[2];
        float peak[2] = {0.f, 0.f};
        TapePlaybackStage playback;
        int regionTail = 0;
        uint32_t notesStarted = 0;               // clip notes started on this track
        // Parameters under a hand (holdParam), for each slot of the sound, and where it holds them.
        uint32_t held[kSoundSlots] = {};
        float heldAt[kSoundSlots][kParamsPerModule] = {};
    };

    void pushEvent(EngineEventType type, int track, int note, float velocity, double frame);
    void sendParam(int track, int slot, int index, float value);
    bool slotHasModule(int track, int slot) const;
    SlotState* slotState(int track, int slot);
    void aimStrips(bool jump);
    void configureMachine();

    void clipNoteOn(int track, int pitch, float velocity, double offFrame);
    void releaseClipNotes(int track);
    void dueClipNoteOffs(int track, double before);
    void dueClipNoteOffsReverse(int track, double above);
    // `chordLane`: the track's part of the chord lane (TrackSnap::laneClip) instead of its clips.
    void fireClipNotes(int track, double from, double to, bool reverse = false, bool chordLane = false);
    void automate(int track, bool running, double tick);
    void lockSteps(int track, bool running, double tick);   // audio/pattern_locks.cpp
    void moveParams(int track, bool running, double tick);   // audio/clip_moves.cpp
    void moveSource(int track, int source, uint32_t now, const float* values);
    void scheduleClicks(const Segment* seg, int nseg, double step, int& clickAt, bool& accent);
    bool readRegions(const TrackSnap& ts, double q0, double step, int n, float* l, float* r) const;
    void trackEvents(int track);
    void renderTrack(int track);

    // Modulation (audio/modulation.h and .cpp).
    void modSync(int track, const TrackSnap& ts, bool swapped, bool swappedB);
    void modulate(int track, double p0, bool running);
    void modSetParam(int track, int source, int index, float value);   // source: kModA or kModB
    ModTrack modTracks_[kTracks];

    SnapshotPtr snap_;
    ModuleSet mods_;
    bool first_ = true;

    TrackState tracks_[kTracks];
    SlotState masterSlots_[3];

    double pos_ = 0.0;
    bool playing_ = false;
    float rate_ = 1.f;
    double lastEff_ = 0.0;           // rate of the last block, wobble included; 0 when stopped
    double transposeFor_ = 1.0;      // the rate that transposeNow_ was worked out for
    float transposeNow_ = 0.f;
    uint32_t loopPass_ = 0;

    TapeWobble wobble_;
    TapeHiss hiss_;
    TapeColour colour_;              // the machine's own live stage on the master (audio/machine_colour.h)
    float hissGain_ = 0.f;
    SoftLimiter limiter_;
    SendBus buses_[2];               // send A and B (audio/master_chain.h)
    MasterChain chain_;              // the master's EQ and compressor
    Ramp masterGain_;
    float masterLevel_ = 0.8f;
    float masterPeak_[2] = {0.f, 0.f};

    float metronome_ = 0.f;
    int clickPos_ = -1;
    bool clickAccent_ = false;
    float clickLevel_ = 0.f;         // the level of the click now sounding

    bool jumped_ = false;            // locate() moved a moving tape since the last block
    double jumpFrom_ = 0.0;          // where the tape was when it did (the first time, if several)
    float fadeIn_[kBlock];           // the crossfade over a jump: a raised cosine from 0 to 1

    float scrubTarget_ = 0.f;        // the rate scrub() last asked for
    double scrubNow_ = 0.0;          // the rate in effect, gliding towards it
    float scrubGain_ = 0.f;          // the tape's level at the end of the last block

    bool counting_ = false;
    int64_t countPos_ = 0;           // frames of the count-in already rendered
    double countBeat_ = 0.0;         // one beat of it, in frames
    int countBeats_ = 0;             // beats in the whole count
    int countBar_ = 4;               // beats in one bar of it: each bar's first click is the high one
    float countLevel_ = 0.f;

    int printTrack_ = -1;
    double winFrom_, winTo_;

    EngineEvent events_[kMaxEvents];
    int eventCount_ = 0;

    int tapTrack_ = -1;                      // the tap (setTap)
    bool tapHas_ = false;
    float tapL_[kBlock], tapR_[kBlock];
    TapeBlock tapeBlk_;

    BlockInfo blk_;
    TrackWork work_[kTracks];
    int order_[kTracks];                     // the tracks, dearest first, as last shared out
    TrackRunner* runner_ = nullptr;
    uint32_t tracksNs_ = 0;
    bool profiling_ = false;
    RenderProfile profile_;

    float ml_[kBlock], mr_[kBlock];          // master sum
    float sl_[2][kBlock], sr_[2][kBlock];    // send buses
    float click_[2][kClickLen];              // metronome: plain and accented
};

}  // namespace nr
