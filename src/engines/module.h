// SPDX-License-Identifier: GPL-3.0-or-later
// The contract between the host and every sound module (instrument, effect, or modulation
// source).
//
// A module declares its pages and parameters in a ModuleInfo, makes sound in render() or
// process() (or, for a source, a value in tick()), and publishes a little live state for its
// scene. It never reads buttons, draws, allocates in the audio path, or touches files. See
// DESIGN.md section 5.
#pragma once

#include <cstdint>
#include <cstring>

#include "core/types.h"

namespace nr {

enum class ModuleKind : uint8_t { Synth = 0, Drum = 1, Effect = 2, Mod = 3, Sequencer = 4 };

enum class ParamCurve : uint8_t {
    Linear = 0,  // shown = lo + (hi - lo) * v
    Exp = 1,     // shown = lo * (hi / lo)^v   (frequencies, times; lo must be > 0)
    Stepped = 2  // `steps` discrete values; shown from `labels` when given
};

// One of the four cells on a page. Values are always normalised 0..1; lo/hi/curve/unit only
// say how the host shows the value. An unused cell has id == nullptr.
struct ParamInfo {
    const char* id;              // stable key used in files, e.g. "cutoff"
    const char* name;            // short lower-case name for the pop-up
    float def;                   // default, normalised
    float lo, hi;                // display range
    const char* unit;            // "hz", "ms", "%", "st", "db", or ""
    ParamCurve curve;
    uint8_t steps;               // for Stepped: number of positions (>= 2)
    bool wrap;                   // for Stepped: stepping past the end wraps round
    bool bipolar;                // drawn from the centre (pan, detune)
    const char* const* labels;   // for Stepped: `steps` names, or nullptr for numbers
};

constexpr ParamInfo kNoParam = {nullptr, nullptr, 0.f, 0.f, 0.f, "", ParamCurve::Linear, 0, false, false, nullptr};

// Builders, since the device compiler has no designated initialisers.
constexpr ParamInfo param(const char* id, const char* name, float def, float lo = 0.f, float hi = 100.f,
                          const char* unit = "", ParamCurve curve = ParamCurve::Linear, bool bipolar = false) {
    return {id, name, def, lo, hi, unit, curve, 0, false, bipolar, nullptr};
}
// A stepped selector. `defStep` is the default position, 0-based.
constexpr ParamInfo selector(const char* id, const char* name, int steps, int defStep,
                             const char* const* labels = nullptr, bool wrap = false) {
    return {id, name, steps > 1 ? float(defStep) / float(steps - 1) : 0.f, 0.f, float(steps - 1), "",
            ParamCurve::Stepped, uint8_t(steps), wrap, false, labels};
}

// The position (0..steps-1) a normalised value selects on a stepped parameter.
inline int stepOf(float v, int steps) {
    if (steps <= 1) return 0;
    int s = int(v * float(steps - 1) + 0.5f);
    return s < 0 ? 0 : (s >= steps ? steps - 1 : s);
}

struct PageInfo {
    const char* name;      // "engine", "amp", ...
    ParamInfo main[4];     // blue, green, white, orange
    ParamInfo alt[4];      // the R2 row; kNoParam where unused
};

struct ModuleInfo {
    const char* id;        // "author.name", e.g. "nami.tide"; stored in project files
    const char* name;      // shown to the user
    ModuleKind kind;
    int pageCount;         // 1..kPagesPerModule
    const PageInfo* pages;
    const char* blurb;     // one deadpan line for the browser
    // A drum module's name for pad 0..15 (MIDI note 36 + pad), lower case, as the module's
    // kParamsPerModule parameter values have it now (a kit may change what its pads are); null
    // for a pad it does not name. A module may leave this out: the host then shows numbers.
    // (A sample kit's pads are named by the samples on them, which live in the sound's kit
    // state rather than in its parameters: the host asks that first; see ui/sound/kit_ui.h.)
    const char* (*padName)(int pad, const float* params);
    // Cells (a bit per parameter index) whose values the host keeps in the sound's own state
    // rather than sending them as parameters: a sample kit's pad cells show and set the pad
    // being edited. They are never modulated, locked, or automated, and the module ignores
    // setParam() for them; their values reach it through setData(). 0 for most modules.
    uint32_t hostCells;
};

// Whether the host keeps this parameter itself (ModuleInfo::hostCells).
inline bool hostCell(const ModuleInfo& info, int index) {
    return index >= 0 && index < kParamsPerModule && (info.hostCells >> index) & 1u;
}

// State an instrument or a modulation source keeps besides its parameters: the pads of a sample
// kit, the sample a sampler is pinned to by name, or a recorded stick gesture (nami.tiller). Built off the audio thread from the sound (audio/module_data.h)
// and never changed afterwards; the snapshot owns it. `module` says which module it is for, so
// a module never takes another's data for its own.
struct ModuleData {
    explicit ModuleData(const char* moduleId) : module(moduleId) {}
    virtual ~ModuleData() {}
    const char* module;   // the ModuleInfo id it is for (the same pointer)
};

// The name a drum module gives a pad with these parameter values, or null.
inline const char* padNameOf(const ModuleInfo& info, int pad, const float* params) {
    return info.padName ? info.padName(pad, params) : nullptr;
}

// The parameter described at a flat index (see paramIndex), or nullptr when out of range or unused.
inline const ParamInfo* paramAt(const ModuleInfo& m, int index) {
    if (index < 0 || index >= kParamsPerModule) return nullptr;
    const int page = index / 8, row = (index / 4) % 2, hue = index % 4;
    if (page >= m.pageCount) return nullptr;
    const ParamInfo* p = row == 0 ? &m.pages[page].main[hue] : &m.pages[page].alt[hue];
    return p->id ? p : nullptr;
}

// What the host tells a module about time, once per block.
struct HostClock {
    double bpm = 120.0;
    double beat = 0.0;        // quarter notes since the tape's start at the block's first frame
    bool playing = false;
    float tapeRate = 1.0f;    // signed; 1 = normal speed
};

// Small plain-data block a module fills at the end of a block so its scene can draw the real
// signal. Called on the audio thread; must be cheap and must not allocate.
struct LiveState {
    float v[16] = {};         // module-defined (effective cutoff, gain reduction, phases...)
    float scope[128] = {};    // module-defined waveform, -1..1
    float level = 0.f;        // output peak this block, 0..1
    uint8_t voices = 0;       // sounding voices
    uint8_t lastNote = 0;
};

// A synth or drum engine: one instance per track.
//
// Convention for synths: page 0 is ENGINE and page 1 is AMP (attack, decay, sustain, release;
// R2 row: play mode, glide, velocity, volume), so every synth shares the same amp page.
class Instrument {
public:
    virtual ~Instrument() {}
    virtual const ModuleInfo& info() const = 0;

    virtual void prepare(double sampleRate) = 0;  // allocate and precompute here, never in render
    virtual void reset() = 0;                     // silence at once, clear all state

    // The host calls these on the audio thread between blocks. Modules smooth internally.
    virtual void setParam(int index, float value) = 0;   // index as paramIndex(), value 0..1
    virtual void noteOn(int note, float velocity) = 0;   // MIDI note 0..127, velocity 0..1
    virtual void noteOff(int note) = 0;
    virtual void allNotesOff() = 0;                      // release every held note
    virtual void setPitchBend(float semitones) {}        // performance bend
    virtual void setMod(float amount) {}                 // performance modulation, 0..1
    virtual void setTranspose(float semitones) {}        // from the tape deck: 12 * log2(|rate|), plus wobble
    // The module's own state from the sound (see ModuleData), or nullptr when the sound has
    // none. Called on the audio thread between blocks, whenever a new snapshot arrives; the
    // pointer stays valid until the next call. Must be cheap: no allocation, no locks.
    virtual void setData(const ModuleData* data) {}

    // Writes `frames` (<= kBlock) frames to left and right, replacing what is there.
    virtual void render(float* left, float* right, int frames, const HostClock& clock) = 0;

    virtual void publish(LiveState& out) const {}
};

// An effect: processes stereo audio in place.
class Effect {
public:
    virtual ~Effect() {}
    virtual const ModuleInfo& info() const = 0;

    virtual void prepare(double sampleRate) = 0;
    virtual void reset() = 0;
    virtual void setParam(int index, float value) = 0;

    virtual void process(float* left, float* right, int frames, const HostClock& clock) = 0;

    virtual void publish(LiveState& out) const {}
};

// ---- modulation ----

// What the host tells a modulation source once per kBlock-frame block, before the block is
// rendered.
struct ModInput {
    HostClock clock;          // the block's time: tempo, the beat at its first frame, whether the tape runs
    int keys = 0;             // notes started on the track's instrument since the last block, live or from clips
    float levelPre = 0.f;     // the track's peak over the last block, before its effects (instrument and tape), linear
    float levelPost = 0.f;    // ... and after them, before the track's level and pan
};

// A modulation source (ModuleKind::Mod): two per track, A and B, in the sound's fourth and fifth
// slots.
//
// Once per block the host calls tick() and takes the one value it returns. Every parameter of
// the track's instrument, FX 1, and FX 2 that the sound gives a depth (-1..1) is sent
//     modulatedValue(base, depth, value)
// for that block, where base is the parameter's own value (or its automation); a parameter
// both sources move gets modulatedValue2() of both. B is ticked first and can move A's own
// parameters the same way before A is ticked; nothing moves B. Stepped parameters are never
// modulated. Modules already smooth their parameters, so a value that moves once per 1.3 ms
// block does not zipper.
//
// Range: a bipolar source returns -1..1, a unipolar one 0..1. A source that can be either
// declares a stepped parameter with the id "polarity" whose step 0 is bipolar and step 1
// unipolar; one without such a parameter is bipolar. modUnipolar() reads it, so the UI can
// draw the range a parameter sweeps without asking the audio thread.
//
// Timing: everything happens in tick(), once per block, so the output does not depend on how
// the device's callbacks cut the stream. Two fresh instances given the same calls return the
// same values. tick() runs on the audio thread: no allocation, no locks, nothing slow.
//
// publish(): v[0] is the latest output and v[15] how far the newest scope column has filled
// (0..1); the rest of v[] is the source's own. scope[] is the output over the last few seconds
// as 64 columns, oldest first: scope[i] the lowest value in column i and scope[64 + i] the
// highest (engines/mod/mod_util.h keeps it).
class Modulator {
public:
    virtual ~Modulator() {}
    virtual const ModuleInfo& info() const = 0;

    virtual void prepare(double sampleRate) = 0;
    virtual void reset() = 0;
    virtual void setParam(int index, float value) = 0;
    // The source's own state from the sound, as Instrument::setData(): on the audio thread between
    // blocks whenever a new snapshot arrives, valid until the next call.
    virtual void setData(const ModuleData* data) {}

    // True when tick() reads ModInput::levelPre or levelPost; the host measures them only then.
    virtual bool wantsLevel() const { return false; }
    // The value for the coming block.
    virtual float tick(const ModInput& in) = 0;

    virtual void publish(LiveState& out) const {}
};

// The value a modulated parameter is given: its own value moved by depth times the source's
// output, kept within 0..1. The audio thread and the UI both use this, so a dial shows exactly
// what the module was told.
inline float modulatedValue(float base, float depth, float source) {
    const float v = base + depth * source;
    return v >= 0.f ? (v <= 1.f ? v : 1.f) : 0.f;   // also catches NaN
}

// The same for a parameter both of a sound's sources move (A and B): the sum of both, held to
// 0..1 once. A parameter only one source moves is given modulatedValue() with that one.
inline float modulatedValue2(float base, float depthA, float a, float depthB, float b) {
    const float v = base + depthA * a + depthB * b;
    return v >= 0.f ? (v <= 1.f ? v : 1.f) : 0.f;
}

// Whether a source with these settings is unipolar (0..1) rather than bipolar (-1..1): see
// "Range" above. `params` holds the module's kParamsPerModule values.
inline bool modUnipolar(const ModuleInfo& info, const float* params) {
    for (int i = 0; i < kParamsPerModule; ++i) {
        const ParamInfo* p = paramAt(info, i);
        if (p && p->curve == ParamCurve::Stepped && std::strcmp(p->id, "polarity") == 0)
            return stepOf(params[i], p->steps) == 1;
    }
    return false;
}

}  // namespace nr
