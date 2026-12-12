// SPDX-License-Identifier: GPL-3.0-or-later
// nami.flotsam ("Flotsam"): a sample kit. Sixteen pads on MIDI notes 36..51, each playing a
// sample from the library, or a stretch of one: a sample chopped into 8 or 16 even slices goes
// across the pads, and each slice's edges can then be moved.
//
// The pads' settings live in the sound (model/kit.h), not in the module's 32 parameters, and
// reach the instrument through setData() as a FlotsamData: per pad, its sample (resolved from
// the name off the audio thread), its stretch, pitch, level, pan, direction, decay, and lo-fi.
// The first two pages show one pad at a time, the pad last hit or picked with the blue cell:
// those cells are the host's (ModuleInfo::hostCells), and the instrument ignores setParam() for
// them. The kit page's tone, volume, pitch, drive, and choke are ordinary parameters.
//
// Every pad plays once through its stretch, at the sample's own rate times its pitch: note-offs
// are ignored (a drum plays out), and `decay` can make it die away sooner. Hitting a sounding pad
// hands the old sound to a tail that fades out over 3 ms while the new hit starts, so retriggers
// never click; with choke on, a hit fades every other pad out over 8 ms, which suits a chopped
// loop. A stretch that starts inside the sample fades in over 0.5 ms, and every stretch fades out
// over its last 2 ms. Lo-fi per pad: the sample rate held down (sample and hold) and the bits
// cut, after the interpolation.
//
// The whole kit follows the tape's transposition and the pitch bend, as Shingle does. Every
// change of pitch, level, or tone is smoothed per sample from state carried across calls, so
// the output depends only on which frame each event lands on.
#pragma once

#include <cstdint>
#include <memory>

#include "dsp/smooth.h"
#include "engines/inst/inst_dsp.h"
#include "engines/inst/sample_library.h"
#include "engines/module.h"

namespace nr {

// One pad as the instrument plays it, worked out from the sound off the audio thread.
struct FlotsamPad {
    const SampleData* sample = nullptr;   // null: a silent pad
    double start = 0.0, end = 0.0;        // the stretch, in the sample's frames (end > start)
    float ratio = 1.f;                    // read speed at no tuning: the sample's rate / 48 kHz times the pad's pitch
    float gainL = 1.f, gainR = 1.f;       // level and pan
    bool reverse = false;
    float decay = 1.f;                    // per-frame multiplier of the decay; 1 = none (plays to its end)
    float holdInc = 0.f;                  // lo-fi rate as a share of 48 kHz per frame; 0 = off
    float quant = 0.f;                    // lo-fi step (2^(1 - bits)); 0 = off
};

struct FlotsamData : public ModuleData {
    FlotsamData();
    FlotsamPad pads[16];
    std::shared_ptr<const SampleData> keep[16];   // holds the samples alive as long as this lives
};

class Flotsam final : public Instrument {
public:
    static constexpr int kPads = 16;
    static constexpr int kFirstNote = 36;  // pad 0; pad 15 is note 51

    // Parameter indices. Pages 0 ("pad") and 1 ("lo-fi") show the pad being edited and are the
    // host's cells; page 2 ("kit") holds the kit-wide parameters, and two host cells that load
    // a kit folder and chop a sample across the pads.
    enum Param : int {
        kPad = 0,       // blue: the pad these pages show, 1..16
        kSample = 1,    // green: its sample (a list of the library's samples)
        kStart = 2,     // white: where its stretch starts, 0..100% of the sample
        kEnd = 3,       // orange: where it ends
        kTune = 4,      // R2 blue: -24..+24 semitones
        kLevel = 5,     // R2 green: -24..+6 dB
        kPan = 6,       // R2 white
        kReverse = 7,   // R2 orange: off / on
        kRate = 8,      // page 1 blue: lo-fi sample rate, off (48 kHz) .. 1 kHz
        kBits = 9,      // page 1 green: off, 12, 10, 8, 6, 5, 4, 3, 2
        kDecay = 10,    // page 1 white: 20 ms .. 4 s, or off at the top (plays to the end)
        kKit = 16,      // page 2 blue: load a kit folder onto the pads
        kChop = 17,     // page 2 green: chop the pad's sample into 8 or 16 across the pads
        kTone = 18,     // page 2 white: low-pass on the kit, 150 Hz .. open
        kVolume = 19,   // page 2 orange: -48 .. +6 dB
        kPitch = 20,    // page 2 R2 blue: the whole kit, -12 .. +12 semitones
        kDrive = 21,    // page 2 R2 green: soft clipping, 0..100 %
        kChoke = 22     // page 2 R2 white: off / on (every hit cuts the other pads)
    };
    static constexpr uint32_t kHostCells = 0x7FFu | (1u << kKit) | (1u << kChop);

    // How a pad's normalised kit values (model/kit.h, KitValue order) are shown and played: the
    // same scales as the cells that show them.
    static float tuneSemitones(float v);    // -24..+24, whole steps
    static float levelDb(float v);          // -24..+6
    static float decaySeconds(float v);     // 0.02..4; v >= 1 is off
    static float rateHz(float v);           // 48000..1000; v <= 0 is off
    static int bits(float v);               // 0 (off), 12, 10, 8, 6, 5, 4, 3, 2
    // The pad as the instrument plays it, from the kit values (kKitValues of them) and its sample
    // (null for a silent pad).
    static FlotsamPad padFrom(const SampleData* sample, const float* values);
    // A pad's values at their defaults (model/kit.h, kitDefaults(), says the same).
    static const float* padDefaults();
    // The kit a sound without one plays: the library's first kit folder, or failing that its
    // first sixteen samples. Fills a library index per pad (-1: silent). Not for the audio thread.
    static void defaultSamples(int out[16]);

    // What publish() puts in LiveState:
    //  v[0..15]       each pad's envelope now, 0..1 (pad lights), its fading tail included
    //  scope[0..111]  the shown pad's sample outline (112 points across the whole sample, 0..1);
    //                 zeros when it has none
    //  scope[112 + p] pad p's play position, 0..1 of its sample, or -0.5 when it is silent, -1
    //                 when it has no sample
    //  level, voices, lastNote as usual (lastNote 36..51)
    static constexpr int kOutline = 112;

    Flotsam();
    static const ModuleInfo& moduleInfo();
    const ModuleInfo& info() const override;

    void prepare(double sampleRate) override;
    void reset() override;
    void setParam(int index, float value) override;
    void noteOn(int note, float velocity) override;
    void noteOff(int note) override {}
    void allNotesOff() override {}
    void setPitchBend(float semitones) override;
    void setTranspose(float semitones) override;
    void setData(const ModuleData* data) override;
    void render(float* left, float* right, int frames, const HostClock& clock) override;
    void publish(LiveState& out) const override;

private:
    struct Voice {
        bool on = false;
        FlotsamPad pad;
        double pos = 0.0;
        int dir = 1;
        float gain = 0.f;              // velocity
        float env = 1.f;               // decay
        float fadeIn = 1.f, fadeInStep = 0.f;
        float tail = 1.f, tailStep = 0.f;   // a voice fading out (retrigger, choke)
        int tailLeft = 0;
        float holdPhase = 1.f, holdL = 0.f, holdR = 0.f;
        float light = 0.f;
    };

    void startVoice(int pad, float velocity);
    void toTail(int pad, float seconds);
    // Adds one voice into left/right; returns false once it has finished.
    bool runVoice(Voice& v, float* left, float* right, int n);

    float sr_ = (float)kSampleRate;
    const FlotsamData* data_ = nullptr;
    // What it plays while the sound has no kit (setData(nullptr)): the default kit, made in
    // prepare(), off the audio thread.
    std::unique_ptr<FlotsamData> fallback_;
    Voice main_[kPads], tail_[kPads];
    float params_[kParamsPerModule];
    int shown_ = 0;

    // Shared: the kit's pitch (ratio, smoothed per frame), tone, volume, drive, choke.
    float pitchSemis_ = 0.f, bend_ = 0.f, transpose_ = 0.f;
    float ratioTarget_ = 1.f, ratio_ = 1.f, ratioCoef_ = 1.f;
    float rbuf_[kBlock];
    inst::OnePoleCoef tone_;
    float toneValue_ = -1.f;
    inst::LowPass2 lpL_, lpR_;
    LinearRamp volume_;
    float volumeValue_ = -1.f;
    float drive_ = 0.f;
    bool choke_ = false;
    float edgeOut_ = 96.f;             // the last 2 ms, in output frames
    float peak_ = 0.f;
    uint8_t lastNote_ = kFirstNote;
};

}  // namespace nr
