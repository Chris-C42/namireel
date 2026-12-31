// SPDX-License-Identifier: GPL-3.0-or-later
// What the audio thread tells the rest of the app: events in order, and a view of the present.
#pragma once

#include <cstdint>

#include "core/types.h"
#include "engines/module.h"

namespace nr {

enum class EngineEventType : uint8_t {
    NoteOn = 0,      // a live note started (echo of AudioEngine::noteOn)
    NoteOff = 1,     // a live note ended (echo of AudioEngine::noteOff)
    LoopWrapped = 2, // the transport jumped from one loop point to the other
    ReachedEnd = 3,  // the transport ran into an end of the tape; frame is 0 or kTapeFrames
    Stopped = 4,     // the transport stopped, by stop() or at an end of the tape
    Started = 5,     // the transport started
    ParamHeld = 6,   // a parameter was put somewhere by hand (AudioEngine::holdParam): `note` is its
                     // index, `slot` its slot, `velocity` the value
    ParamLet = 7     // ... and let go
};

struct EngineEvent {
    EngineEventType type = EngineEventType::Stopped;
    int8_t track = -1;       // notes only
    uint8_t note = 0;        // notes only (a held parameter's index)
    uint8_t slot = 0;        // held parameters only: the SoundSlot
    float velocity = 0.f;    // note-on only, 0..1
    int64_t frame = 0;       // tape position where it took effect: the start of that engine block.
                             // For LoopWrapped: the loop point the transport jumped to.
    int64_t tick = 0;        // the same position in ticks at the current tempo
    // Notes only: the performer (audio/performer.h) played it on the tape's grid, an arpeggio
    // step, and `tick` is exactly where it belongs. Nobody pressed anything for it, so the
    // recorder takes it as it is instead of allowing for the player's reaction.
    bool onGrid = false;
};

// What a render callback can be asked to do besides rendering, so a long callback can be
// traced to its cause. Bits of LiveView::worstWork.
enum EngineWork : uint32_t {
    kWorkSnapshot = 1u << 0,     // took a new snapshot
    kWorkSwap = 1u << 1,         // ... which brought new module instances
    kWorkParam = 1u << 2,        // parameter, strip, or level changes
    kWorkNotes = 1u << 3,        // live notes, bend, or modulation
    kWorkTransport = 1u << 4,    // play, stop, count-in, tape rate, click level
    kWorkLocate = 1u << 5,
    kWorkScrub = 1u << 6,
    kWorkPanic = 1u << 7         // every module reset at once
};
// "snapshot, swap, locate" for a set of bits; "nothing but rendering" for none. For the log:
// call on the control thread only.
const char* engineWorkText(uint32_t work, char* buf, int bufSize);

// A callback that took longer than the time its frames last, as far as the engine can explain
// it: for the log (AudioEngine::pollIncident). Processors are numbered as the system does;
// -1 where it does not say.
struct RenderIncident {
    static constexpr int kMaxThreads = 8;
    uint32_t callback = 0;       // its number since the engine was made
    float ms = 0.f;              // how long it took
    float periodMs = 0.f;        // how long its frames last
    float ownCpuMs = 0.f;        // of `ms`, the time the audio thread itself was on a processor
    float sinceLastMs = 0.f;     // from the start of the callback before to the start of this one
    uint32_t work = 0;           // what it did besides rendering: bits by EngineWork
    float waitMs = 0.f;          // the longest it waited for a track another render thread held
    int8_t waitedFor = -1;       // ... and which thread that was (1: the first worker); -1: it did not wait
    int8_t threads = 1;          // render threads that took part
    int8_t cpuBefore = -1, cpuAfter = -1;   // where the audio thread was at its start and end
    int8_t workerCpu[kMaxThreads - 1] = {-1, -1, -1, -1, -1, -1, -1};   // where each worker last woke
};

// Plain data for meters, the playhead, and scenes. Filled by the audio thread; a reader gets a
// copy. Values may be up to one device buffer old.
struct LiveView {
    int64_t tapeFrame = 0;               // tape position, whole frames
    double tapePos = 0.0;                // the same with its fraction
    bool playing = false;
    bool scrubbing = false;              // the tape is being pulled by hand (AudioEngine::scrub) while stopped
    bool counting = false;               // a count-in is sounding; the tape starts when it ends
    int countBeat = 0;                   // the beat of the count-in now sounding, 1-based; 0 when not counting
    float rate = 0.f;                    // how fast the tape is moving right now, wobble included; 0 when still
    uint32_t loopPass = 0;               // loop wraps since the last locate
    float trackPeak[kTracks][2] = {};    // after level and pan; falls back slowly
    float masterPeak[2] = {};            // what goes to the device
    float inputPeak[2] = {};             // the device input
    float limiterGain = 1.f;             // master limiter: 1 = not limiting
    float busPeak[2][2] = {};            // send A and B as they return, after the return level
    float compReductionDb = 0.f;         // the master compressor's gain reduction, 0 or more
    float load = 0.f;                    // render time / time available, smoothed
    float loadWorst = 0.f;               // worst single callback in the last second or two
    float worstMs = 0.f;                 // that callback's length in milliseconds
    uint32_t worstWork = 0;              // what it did besides rendering: bits by EngineWork
    // Counts since the engine was made, for whoever keeps the log and the warning: take the
    // difference between two readings. A callback is "sounding" when the tape is moving or
    // its output is not silent, so these say what the load is while there is something to
    // hear, not an average thinned by the time the tape stood still.
    uint32_t callbacks = 0;              // render calls
    uint32_t callbacksOver80 = 0;        // ... that took more than 80% of the time their frames last
    uint32_t callbacksLate = 0;          // ... more than all of it: the output will have been late
    double soundingSeconds = 0.0;        // audio rendered by sounding callbacks
    double soundingRenderSeconds = 0.0;  // the time those callbacks took
    uint8_t threads = 1;                 // render threads asked for (AudioEngine::setThreads)
    uint8_t threadsNow = 1;              // ... working in the latest callback, the audio thread included
    LiveState instrument[kTracks];
    LiveState fx[kTracks][2];
    LiveState mod[kTracks];              // the modulation sources (engines/module.h, Modulator::publish)
    float modValue[kTracks] = {};        // each source's latest output, every callback; 0 without one
    LiveState modB[kTracks];             // the second sources, the same way
    float modValueB[kTracks] = {};
    LiveState sendFx[2];
    LiveState masterFx;
};

}  // namespace nr
