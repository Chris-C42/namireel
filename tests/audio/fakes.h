// SPDX-License-Identifier: GPL-3.0-or-later
// Stand-ins for the audio tests: a sine instrument and a gain effect that log what the host
// tells them, plus helpers that build projects by hand and measure what comes out.
#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include "audio/engine.h"
#include "core/types.h"
#include "engines/module.h"
#include "engines/registry.h"
#include "model/project.h"
#include "model/takes.h"

namespace nrtest {

using namespace nr;

// ---- allocation watch (alloc_guard.cpp replaces operator new and delete) ----

extern thread_local bool tlAudioThread;       // set while this thread plays the audio thread
extern std::atomic<bool> gWatchEveryThread;   // set to count on every thread (the engine's render threads)
extern std::atomic<long> gAudioAllocs;        // news seen while the flag was set
extern std::atomic<long> gAudioFrees;         // deletes seen while the flag was set

struct AudioThreadScope {
    AudioThreadScope() { tlAudioThread = true; }
    ~AudioThreadScope() { tlAudioThread = false; }
};

// ---- fake modules ----

struct Logged {
    enum Kind : uint8_t { On, Off, AllOff, Transpose, Param, Bend, Mod, Reset };
    Kind kind;
    int note;       // On/Off: the note; Param: the index
    float value;    // On: velocity; Transpose/Bend/Mod/Param: the value
    long block;     // how many blocks the module had rendered when it was told
};

struct CallLog {
    enum { kMax = 16384 };
    Logged e[kMax];
    int count = 0;
    void add(Logged::Kind kind, int note, float value, long block) {
        if (count < kMax) e[count++] = Logged{kind, note, value, block};
    }
    int countOf(Logged::Kind kind) const {
        int n = 0;
        for (int i = 0; i < count; ++i)
            if (e[i].kind == kind) ++n;
        return n;
    }
    const Logged* last(Logged::Kind kind) const {
        for (int i = count - 1; i >= 0; --i)
            if (e[i].kind == kind) return &e[i];
        return nullptr;
    }
    const Logged* first(Logged::Kind kind) const {
        for (int i = 0; i < count; ++i)
            if (e[i].kind == kind) return &e[i];
        return nullptr;
    }
};

// "test.sine": up to eight sine voices that start and stop at once. Parameter 0 is the level
// (0.5 by default); a voice peaks at level * velocity * 0.5. Note 69 is 440 Hz.
class FakeSine : public Instrument {
public:
    FakeSine();
    ~FakeSine() override;
    static Instrument* make() { return new FakeSine; }
    static const ModuleInfo* moduleInfo();
    static std::vector<FakeSine*>& instances();   // every live instance, oldest first
    static std::atomic<int> alive;

    const ModuleInfo& info() const override { return *moduleInfo(); }
    void prepare(double sampleRate) override { rate_ = sampleRate; }
    void reset() override;
    void setParam(int index, float value) override;
    void noteOn(int note, float velocity) override;
    void noteOff(int note) override;
    void allNotesOff() override;
    void setPitchBend(float semitones) override;
    void setMod(float amount) override;
    void setTranspose(float semitones) override;
    void render(float* left, float* right, int frames, const HostClock& clock) override;
    void publish(LiveState& out) const override;

    CallLog log;
    long blocks = 0;
    float level = 0.5f, transpose = 0.f, bend = 0.f;
    HostClock lastClock;

private:
    struct Voice {
        int note = -1;
        float velocity = 0.f;
        double phase = 0.25;
    };
    Voice voices_[8];
    double rate_ = 48000.0;
    float peak_ = 0.f;
};

// "test.gain": multiplies by 2 * parameter 0, so the default 0.5 changes nothing.
class FakeGain : public Effect {
public:
    FakeGain();
    ~FakeGain() override;
    static Effect* make() { return new FakeGain; }
    static const ModuleInfo* moduleInfo();
    static std::vector<FakeGain*>& instances();
    static std::atomic<int> alive;

    const ModuleInfo& info() const override { return *moduleInfo(); }
    void prepare(double) override {}
    void reset() override { log.add(Logged::Reset, 0, 0.f, blocks); }
    void setParam(int index, float value) override;
    void process(float* left, float* right, int frames, const HostClock& clock) override;

    CallLog log;
    long blocks = 0;
    float gain = 1.f;
};

// A registry holding the two fakes (and "test.sine2", the same instrument under another id).
const ModuleRegistry& fakeRegistry();

// ---- building projects ----

// An empty tape: eight empty tracks, 120 bpm, the clean machine, no sounds assigned.
Project emptyProject();
// The arrangement, for changing before it is shared with anything.
Arrangement& arrangementOf(Project& p);
TrackLane& laneOf(Project& p, int track);
// Puts the fake sine on a track with its default parameters.
void giveSine(Project& p, int track, const char* id = "test.sine");
void giveGain(ModuleState& slot, float value = 0.5f);
Note note(int32_t start, int32_t length, int pitch = 69, int velocity = 100);
// Adds a clip to a track and returns it for filling in.
Clip& addClip(Project& p, int track, int64_t start, int64_t length);
void addRegion(Project& p, int track, TakeId take, int64_t start, int64_t length, int64_t offset = 0,
               float gain = 1.f, bool reversed = false);

// Takes for regions.
TakeId sineTake(TakeStore& takes, double hz, int64_t frames, float amplitude = 0.4f);
TakeId noiseTake(TakeStore& takes, int64_t frames, int amplitude = 9000);
TakeId steadyTake(TakeStore& takes, int16_t value, int64_t frames);

// ---- running and measuring ----

// Renders `frames` frames through engine.render() in calls of `callback` frames, as the audio thread.
std::vector<float> runEngine(AudioEngine& engine, int64_t frames, int callback = kBlock);
// The frequency of a channel between two frames, from its upward zero crossings.
double measureHz(const std::vector<float>& interleaved, int channel, int64_t from, int64_t to);
float peakOf(const std::vector<float>& interleaved, int64_t from, int64_t to);
// The first frame at or after `from` where either channel is not zero; -1 when there is none.
int64_t firstSound(const std::vector<float>& interleaved, int64_t from = 0);

}  // namespace nrtest
