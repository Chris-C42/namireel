// SPDX-License-Identifier: GPL-3.0-or-later
// nami.silt ("Silt"): a granular instrument. One sample from the library, played as a cloud of
// short, overlapping pieces (grains) stirred up from one place in it.
//
// The sample's own pitch counts as middle C, as Drift's does; a key sets the pitch its grains
// are read at. Where in the sample they are read from is a separate thing: `position` says
// where, and `scan` moves that place on (or back) at its own speed, whatever the key, so a sound
// can be frozen at a moment, crawled through, or played at its own speed at any pitch.
//
// The cloud. `size` is how long a grain lasts and `density` how many sound at once, so the time
// between grains is size / density: turning the size leaves the cloud as thick as it was, and
// the cost of a voice is bounded by the density's top (kMaxGrains slots, 8 at once on average).
// `clock` sets the time between grains to a note length instead. A grain keeps the place, pitch
// offset, direction, and pan it was born with; its pitch follows its voice's glide, bend, and
// tape speed as it sounds.
//
// A note starts with its cloud already as thick as it will be: the grains that would be sounding
// if it had been held a while start part of the way through, over 2.7 ms, and the amp envelope
// alone says how the note comes in. (With `clock` on, only the first grain: it is a rhythm.)
//
// Random choices come from a fixed hash (the note's seed, the grain's number, and what is being
// chosen), as model/pattern.h's stepRoll() does for patterns, never from a running generator.
// While the tape plays, a note's seed is its key and the eighth of a beat it falls on, so a tape
// makes the same cloud each time it is played, exported, or printed, from wherever it was
// started, and a repeated note a different one each time. On a still tape it is the key and how
// many notes were played.
//
// Nothing clicks. Every grain rises from and falls to silence along its window (at least 2 ms
// each way), worked out every kControlPeriod frames and straight between. A grain is placed so
// that all of it lies inside the sample; one a bend would carry past the end is faded out over
// the 20 ms before it. When a voice is taken for another note its old grains keep their pitch and
// fade over 40 ms while the new cloud comes in.
//
// A stereo sample's grains read its left and right in turn, each to its own side as far as
// `spread` is open, so a stereo sample costs what a mono one does.
//
// Loudness: the grains' level is set from how many sound at once, the window's shape, and how
// far the grains are copies of each other in step (they add up in step only when the sample is
// scanned at the speed it is read with no scatter), so turning the density or the shape changes
// the texture more than the level.
//
// Samples are taken and named as Drift takes them (engines/inst/drift.h): the library's first 32
// loose samples in prepare(), and the one the sound names through setData().
#pragma once

#include <cstdint>
#include <memory>

#include "engines/inst/inst_dsp.h"
#include "engines/inst/sample_library.h"
#include "engines/poly_synth.h"

namespace nr {

// The sample a Silt sound names, resolved off the audio thread (as DriftData).
struct SiltData : public ModuleData {
    SiltData();
    int slot = -1;
    const SampleData* sample = nullptr;
    std::shared_ptr<const SampleData> keep;   // holds it alive as long as this lives
};

class Silt final : public PolySynth {
public:
    static constexpr int kSlots = 32;        // as Drift's
    static constexpr int kMaxGrains = 14;    // a voice's slots: 8 at once, uneven timing, and a taken voice's old ones
    static constexpr int kIntervals = 9;
    static constexpr int kClocks = 9;

    // Parameter indices: page 0 (ENGINE), main row then R2 row. Page 1 is kAmpPage.
    enum Param : int {
        kSample = 0,     // blue: the sample (as Drift's)
        kPosition = 1,   // green: where in the sample the grains come from, 0..100 %
        kSize = 2,       // white: how long a grain lasts, 10 ms .. 1 s
        kDensity = 3,    // orange: how many sound at once, 0.25 .. 8
        kTune = 4,       // R2 blue: -24 .. +24 semitones
        kScan = 5,       // R2 green: -100 .. +100 % of the sample's own speed; the centre is frozen
        kScatter = 6,    // R2 white: how far round the place grains fall, off .. 2 s
        kSpread = 7,     // R2 orange: how far apart in stereo
        // Page 2 (GRAINS).
        kWaver = 16,     // blue: each grain's pitch, up to 2 semitones either way
        kReverse = 17,   // green: the share of grains read backwards
        kShape = 18,     // white: the window: flat .. bell .. pluck
        kTone = 19,      // orange: low-pass, 150 Hz .. 20 kHz
        kInterval = 20,  // R2 blue: what some grains are moved by: off, octaves, fifths...
        kShare = 21,     // R2 green: ... and the share of grains that are
        kTiming = 22,    // R2 white: how uneven the time between grains is
        kClock = 23      // R2 orange: free, or a note length between grains
    };

    // What publish() puts in LiveState (besides voices, lastNote, and level).
    //  scope[0..127] the sample's outline across its whole length, as Drift's; zeros when empty.
    //  v[kLiveHead]   where the newest voice's grains come from now, 0..1 of the sample; the
    //                 position control's when nothing sounds.
    //  v[kLiveLoaded] 1 when there is a sample.
    //  v[kLiveSlot]   the slot, 0..1.
    //  v[kLiveGrains .. +kLiveGrainCount) the grains sounding now, the newest voice's first: each
    //                 floor(1000 * place in the sample) + 0.98 * how loud it is (0..1), plus 2000
    //                 when it is read backwards; -1 for none.
    enum Live : int { kLiveHead = 0, kLiveLoaded = 1, kLiveSlot = 2, kLiveGrains = 4 };
    static constexpr int kLiveGrainCount = 12;

    Silt();
    static const ModuleInfo& moduleInfo();

    void publish(LiveState& out) const override;
    void setData(const ModuleData* data) override;

    // For tests: grains sounding now, over all voices, and the most any voice has had since reset.
    int grainsSounding() const;
    int mostGrains() const { return most_; }

protected:
    void onPrepare() override;
    void onReset() override;
    void onControl(const HostClock& clock) override;
    void voiceStart(int v, const VoicePitch& pitch, bool fromSilence) override;
    void voiceControl(int v, const VoicePitch& pitch) override;
    void voiceRender(int v, float* out, int n) override;
    void voiceRenderStereo(int v, float* left, float* right, int n) override;
    void finishMix(float* left, float* right, int n) override;

private:
    struct Grain {
        const float* data = nullptr;   // the sample's values, at the channel it reads
        int stride = 1;                // 2 for a stereo sample
        int frames = 0;                // the sample's length
        // The place it reads at frame `from` of the control period, and its step per frame.
        double pos = 0.0;
        float inc = 0.f;
        int from = 0;
        float w = 0.f, dw = 0.f;       // its level there, and that per frame
        float w1 = 0.f;                // ... and at the end of the period
        int age = 0, len = 1;          // frames since it began, of how many
        float invLen = 1.f;
        float ratio = 1.f;             // its own pitch, times its voice's; or, let go, the whole
        float dir = 1.f;
        float gl = 0.f, gr = 0.f;
        float fade = 1.f, fadeStep = 0.f;   // comes in or is hurried out; per control period
        float edge = 1.f;              // below 1: a bend is carrying it off the sample's end
        bool on = false, last = false;
        bool own = false;              // its voice went to another note: it keeps its pitch
        bool tame = false;             // reads near the sample's ends: held inside
    };

    struct Voice {
        Grain grains[kMaxGrains];
        const SampleData* smp = nullptr;
        float inc = 1.f;               // sample frames per output frame at the voice's pitch
        double head = 0.0;             // how far scan has moved the place, in sample frames
        double next = 0.0;             // output frames until the next grain
        uint32_t seed = 0, count = 0;  // the note's, and how many grains it has had
        int note = 60;
        bool fresh = false;            // started, not yet rendered
    };

    void readSelectors();
    float incOf(const SampleData& smp, const VoicePitch& pitch) const;
    void segment(const Voice& vc, Grain& g, int frames);
    void spawn(Voice& vc, int from, int age);
    double wait(const Voice& vc, uint32_t k) const;
    void begin(Voice& vc, int from);
    float window(float x) const;
    float level(const Voice& vc) const;
    static void play(const Grain& g, int from, int n, float* left, float* right);

    const SampleData* slotSample(int slot) const {
        if (slot == pinnedSlot_) return pinned_;
        return slot >= 0 && slot < kSlots ? slots_[slot].get() : nullptr;
    }

    std::shared_ptr<const SampleData> slots_[kSlots];
    const SampleData* pinned_ = nullptr;
    int pinnedSlot_ = -1;
    Voice voices_[kSynthVoices];

    // Shared, from the controls.
    int slot_ = 0;
    float tuneRatio_ = 1.f;
    int interval_ = 0, clock_ = 0;
    float lenFrames_ = 9600.f, density_ = 4.f;
    double period_ = 2400.0;         // output frames between grains
    float scan_ = 0.f;               // -1..1
    float scatterSec_ = 0.f, waver_ = 0.f;
    float rise_ = 0.5f, fall_ = 0.5f, pluck_ = 0.f;   // the window's parts, as shares of the grain
    float invRise_ = 2.f, invFall_ = 2.f;
    float sizeFor_ = -1.f, densityFor_ = -1.f, scatterFor_ = -1.f, toneFor_ = -1.f;
    inst::OnePoleCoef tone_;
    inst::LowPass2 filt_[2];
    uint32_t notes_ = 0;             // notes started since reset, for a still tape's seeds
    int most_ = 0;
};

}  // namespace nr
