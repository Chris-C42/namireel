// SPDX-License-Identifier: GPL-3.0-or-later
// The scene gallery (nr_gallery): one built-in scene or tape machine at a time, with the
// sticks moving its parameters and a believable live signal, so the drawings can be judged
// and screenshotted without the rest of the app. Everything moves on the dt given to
// update(), so a script gives the same pictures every run.
//
// Tide and Cove are fed a fake live signal worked out here. Every module added since runs for
// real: the gallery makes the engine, plays it (an effect gets a Tide playing into it), and
// draws what the engine's own publish() says, so a scene is checked against the values it
// will see in the app.
//
//   L1 / R1        previous / next exhibit
//   sticks         the four parameters of the showing row, as rate controls
//                  (left x blue, left y green, right x white, right y orange)
//   R2 (hold)      the second row
//   A              sounding on/off: notes at 120 bpm (a drum pattern for the drum kit)
//   Start          playing on/off (tape machines: the tape runs at rate 1)
//   X / Y / B      the showing row to 0 / to 1 / to its defaults
// On a tape machine: the left stick shuttles the tape (both ways), X / B / Y jump to the start,
// the middle, and near the end, and Select toggles recording.
#include "app/app.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

#include "core/types.h"
#include "engines/inst/sample_library.h"
#include "engines/registry.h"
#include "ui/scene.h"
#include "ui/theme.h"

// The gallery only needs the two modules' parameter tables. It takes them from the engines
// when they are built alongside, and otherwise uses the mirror below, so it builds on its own.
#if defined(__has_include)
#if __has_include("engines/tide.h") && __has_include("engines/cove.h")
#define NR_GALLERY_ENGINES 1
#include "engines/cove.h"
#include "engines/tide.h"
#endif
#endif

namespace nr {

namespace {

// Where the values sit in each module's 32 (page * 8 + row * 4 + colour), as in
// engines/tide.h, engines/poly_synth.h (the AMP page), and engines/cove.h.
struct TideP {
    enum {
        kShape = 0, kCutoff = 1, kResonance = 2, kSweep = 3, kDetune = 4, kSub = 5, kContour = 6, kDrive = 7,
        kAttack = 8, kDecay = 9, kSustain = 10, kRelease = 11, kMode = 12, kGlide = 13, kVelocity = 14, kVolume = 15,
        // LiveState::v
        kLiveCutoff = 0, kLiveResonance = 1, kLiveFilterEnv = 2, kLiveShape = 3
    };
};
struct CoveP {
    enum {
        kTime = 0, kFeedback = 1, kAge = 2, kMix = 3, kSync = 4, kSpread = 5, kLowCut = 6, kHold = 7,
        // LiveState::v
        kLiveTime = 0, kLiveFeedback = 1, kLiveWow = 2, kLiveLoop = 3
    };
};

#ifndef NR_GALLERY_ENGINES
// A mirror of the engines' declarations (names, defaults, ranges), for builds without them.
const char* const kModeLabels[3] = {"poly", "mono", "legato"};
const char* const kSyncLabels[7] = {"free", "1/16", "1/8", "1/8.", "1/4", "1/4.", "1/2"};
const char* const kHoldLabels[2] = {"off", "on"};
const PageInfo kTidePages[2] = {
    {"engine",
     {param("shape", "shape", 0.38f), param("cutoff", "cutoff", 0.55f, 40.f, 18000.f, "hz", ParamCurve::Exp),
      param("resonance", "resonance", 0.25f), param("sweep", "sweep", 0.45f)},
     {param("detune", "detune", 0.3f), param("sub", "sub", 0.3f),
      param("contour", "contour", 0.45f, 20.f, 6000.f, "ms", ParamCurve::Exp), param("drive", "drive", 0.25f)}},
    {"amp",
     {param("attack", "attack", 0.13f, 1.f, 5000.f, "ms", ParamCurve::Exp),
      param("decay", "decay", 0.58f, 5.f, 8000.f, "ms", ParamCurve::Exp), param("sustain", "sustain", 0.7f),
      param("release", "release", 0.5f, 5.f, 8000.f, "ms", ParamCurve::Exp)},
     {selector("mode", "mode", 3, 0, kModeLabels), param("glide", "glide", 0.f, 1.f, 2000.f, "ms", ParamCurve::Exp),
      param("velocity", "velocity", 0.5f), param("volume", "volume", 0.889f, -48.f, 6.f, "db")}}};
const PageInfo kCovePages[1] = {
    {"echo",
     {param("time", "time", 0.68f, 20.f, 1500.f, "ms", ParamCurve::Exp), param("feedback", "feedback", 0.45f, 0.f, 108.f),
      param("age", "age", 0.35f), param("mix", "mix", 0.35f)},
     {selector("sync", "sync", 7, 0, kSyncLabels), param("spread", "spread", 0.25f),
      param("lowcut", "low cut", 0.38f, 20.f, 1000.f, "hz", ParamCurve::Exp), selector("hold", "hold", 2, 0, kHoldLabels)}}};
const ModuleInfo kTideInfo = {"nami.tide", "Tide", ModuleKind::Synth, 2, kTidePages, ""};
const ModuleInfo kCoveInfo = {"nami.cove", "Cove", ModuleKind::Effect, 1, kCovePages, ""};
#endif

const float kGalleryPi = 3.14159265358979f;
const double kNotePeriod = 0.5;   // quarter notes at 120 bpm
const double kGate = 0.3;         // how long each fake note is held
const double kBeatsPerSec = 2.0;

// Tide and Cove first, as they always were; then the modules that run for real.
enum Module {
    kModTide = 0, kModCove = 1,
    kModHalyard, kModDrift, kModShingle, kModGrotto, kModSluice, kModSwell, kModBarnacle,
    kModBuoy, kModGull, kModWake,
    kModules
};
const char* const kModuleIds[kModules] = {"nami.tide",  "nami.cove",   "nami.halyard", "nami.drift",   "nami.shingle",
                                          "nami.grotto", "nami.sluice", "nami.swell",   "nami.barnacle",
                                          "nami.buoy",   "nami.gull",   "nami.wake"};

struct Exhibit {
    const char* title;
    const char* detail;
    int module;            // -1 for a tape machine
    int page;
    const char* machine;   // the machine id, for tape machines
};

// The tape machines stay last, so their scripts reach them by counting back from the first
// exhibit (the pocket machine is six back, the studio deck seven).
const Exhibit kExhibits[] = {
    {"TIDE", "ENGINE", kModTide, 0, nullptr},
    {"TIDE", "AMP", kModTide, 1, nullptr},
    {"COVE", "ECHO", kModCove, 0, nullptr},
    {"HALYARD", "ENGINE", kModHalyard, 0, nullptr},
    {"DRIFT", "ENGINE", kModDrift, 0, nullptr},
    {"SHINGLE", "KIT", kModShingle, 0, nullptr},
    {"GROTTO", "REVERB", kModGrotto, 0, nullptr},
    {"SLUICE", "FILTER", kModSluice, 0, nullptr},
    {"SWELL", "SWELL", kModSwell, 0, nullptr},
    {"BARNACLE", "LOFI", kModBarnacle, 0, nullptr},
    {"BUOY", "LFO", kModBuoy, 0, nullptr},
    {"GULL", "RANDOM", kModGull, 0, nullptr},
    {"WAKE", "FOLLOWER", kModWake, 0, nullptr},
    {"CLEAN", "TAPE MACHINE", -1, 0, "nami.clean"},
    {"POCKET", "TAPE MACHINE", -1, 0, "nami.pocket"},
    {"WORN", "TAPE MACHINE", -1, 0, "nami.worn"},
    {"MEMO", "TAPE MACHINE", -1, 0, "nami.memo"},
    {"VIDEO", "TAPE MACHINE", -1, 0, "nami.video"},
    {"TWELVE", "TAPE MACHINE", -1, 0, "nami.twelve"},
    {"DISC", "TAPE MACHINE", -1, 0, "nami.disc"},
};
const int kExhibitCount = int(sizeof(kExhibits) / sizeof(kExhibits[0]));

// Every module the engines register, for the ones the gallery runs for real.
const ModuleRegistry& registry() {
    static ModuleRegistry r;
    static bool filled = false;
    if (!filled) {
        filled = true;
        registerBuiltinModules(r);
    }
    return r;
}

// A stand-in for a module this build does not have: no parameters, a blank scene.
const PageInfo kBlankPages[1] = {{"", {kNoParam, kNoParam, kNoParam, kNoParam}, {kNoParam, kNoParam, kNoParam, kNoParam}}};
const ModuleInfo kMissingInfo = {"", "missing", ModuleKind::Synth, 1, kBlankPages, ""};

const ModuleInfo& moduleInfo(int m) {
#ifdef NR_GALLERY_ENGINES
    if (m == kModTide) return Tide::moduleInfo();
    if (m == kModCove) return Cove::moduleInfo();
#else
    if (m == kModTide) return kTideInfo;
    if (m == kModCove) return kCoveInfo;
#endif
    const ModuleInfo* info = registry().find(kModuleIds[m]);
    return info ? *info : kMissingInfo;
}

// A tape machine sits at the top of the scene band, as in the TAPE room.
const Rect kMachineArea(0.f, 48.f, 1024.f, 210.f);

const Color kDim = mix(rgb(0xB9B4D0), rgb(0x0B0B0E), 0.42f);

// Tide's oscillator outline (the same morph its scene draws): triangle, saw, square, pulse.
float shapeWave(float ph, float s) {
    static const float k[4][3] = {
        {0.50f, 0.00f, 0.50f}, {0.94f, 0.00f, 0.06f}, {0.04f, 0.46f, 0.04f}, {0.03f, 0.07f, 0.03f}};
    const float x = clamp(s, 0.f, 1.f) * 3.f;
    int i = int(x);
    if (i > 2) i = 2;
    const float t = x - float(i);
    const float rise = lerp(k[i][0], k[i + 1][0], t), hold = lerp(k[i][1], k[i + 1][1], t);
    const float fall = lerp(k[i][2], k[i + 1][2], t);
    if (ph < rise) return -1.f + 2.f * ph / rise;
    if (ph < rise + hold) return 1.f;
    if (ph < rise + hold + fall) return 1.f - 2.f * (ph - rise - hold) / fall;
    return -1.f;
}

void upper(const char* s, char* out, int size) {
    int i = 0;
    for (; s && s[i] && i < size - 1; ++i) out[i] = char(std::toupper((unsigned char)s[i]));
    out[i] = 0;
}

// The drum pattern for the kit: two bars of sixteenths, a bit mask of pads per step, so
// every pad is hit somewhere and both banks move. Pads in note order from 36 (shingle.h).
const uint16_t kDrumSteps[32] = {
    0x0005, 0x0000, 0x0004, 0x0000, 0x0016, 0x0000, 0x0004, 0x1000,   // kick+ch, ch, snare+clap+ch, conga
    0x0105, 0x0000, 0x0408, 0x0000, 0x0006, 0x2000, 0x0044, 0x0080,   // kick2, cowbell+oh, snare, clave, high tom, rim
    0x0005, 0x0800, 0x0004, 0x0000, 0x0016, 0x0000, 0x4004, 0x0000,   // shaker, tambourine
    0x0101, 0x0000, 0x0224, 0x1000, 0x0026, 0x0000, 0x8008, 0x0040};  // snare2, low tom, cymbal+oh
const double kDrumStep = 0.125;   // sixteenths at 120 bpm

}  // namespace

struct App::Impl {
    AppConfig config;
    InputFrame in;
    double time = 0.0;
    double beat = 0.0;
    float dt = 1.f / 60.f;
    int exhibit = 0;
    float params[kModules][kParamsPerModule];
    bool sounding = false, playing = false, recording = false;
    int touched = -1;
    double touchedUntil = -1.0;

    // Fake notes.
    double noteClock = 0.0;
    bool pendingNote = false;
    int noteIndex = 0;
    int chord = 0;
    bool gate = false;
    int ampStage = 0;   // 0 idle, 1 attack, 2 decay and sustain, 3 release
    float amp = 0.f;
    float filterEnv = 0.f;
    float pluck = 0.f;
    // What the note clock did this frame, for the engines that run for real.
    bool noteBegan = false, noteEnded = false;

    // The echo's loop, one value per screen frame.
    float delaySmooth = 0.68f;
    float wowPhase = 0.f;
    float history[256] = {};
    int head = 0;
    float loop = 0.f;

    // The tape.
    double position = 0.0;
    double length = double(kTapeFrames);
    float rate = 0.f;
    float level[2] = {0.f, 0.f};

    // Modules that run for real, made once, and the Tide that plays into the effects.
    std::unique_ptr<Instrument> inst[kModules];
    std::unique_ptr<Effect> fx[kModules];
    std::unique_ptr<Modulator> mods[kModules];   // the modulation sources, ticked once a block
    std::unique_ptr<Instrument> source;
    int held[kModules][4];      // the notes each instrument (or the source, for effects) holds
    int heldCount[kModules] = {};
    double framesOwed = 0.0;    // audio frames due but not yet rendered (dt rarely makes whole frames)
    double drumClock = 0.0;
    int drumStep = 0;
    bool drumPending = false;

    LiveState live;

    const Exhibit& ex() const { return kExhibits[exhibit]; }
    bool isMachine() const { return ex().module < 0; }
    bool runsForReal() const { return ex().module >= kModHalyard; }
    bool altRow() const { return in.isHeld(Btn::R2); }
    int rowBase() const { return ex().page * 8 + (altRow() ? 4 : 0); }

    void setRow(int which);
    void stepNotes(float dt);
    void fakeTide();
    void fakeCove(float dt);
    void fakeMeters();
    void makeEngines();
    void runModule(int m, float dt);
    void runSource(int m, float dt);
    void playNotes(int m, int slot, Instrument& target);
    void releaseNotes(int slot, Instrument& target);
    void drawStatus(Canvas& c);
    void drawTapeStrip(Canvas& c);
    void drawParams(Canvas& c);
    void drawHints(Canvas& c);
};

App::App(const AppConfig& config) : impl_(new Impl()) {
    impl_->config = config;
    for (int m = 0; m < kModules; ++m) defaultParams(moduleInfo(m), impl_->params[m]);
    registerBuiltinScenes();
    impl_->makeEngines();
}

App::~App() {}

void App::Impl::makeEngines() {
    // The sampler takes its samples when it is prepared: the shipped ones, as in the app.
    SampleLibrary& lib = sampleLibrary();
    if (lib.count() == 0 && !config.assetDir.empty()) lib.loadFolder(config.assetDir + "/samples");
    const ModuleRegistry& reg = registry();
    for (int m = kModHalyard; m < kModules; ++m) {
        if (!reg.find(kModuleIds[m])) continue;
        if (moduleInfo(m).kind == ModuleKind::Mod) {
            mods[m].reset(reg.makeModulator(kModuleIds[m]));
            if (mods[m]) mods[m]->prepare(double(kSampleRate));
            continue;
        }
        if (moduleInfo(m).kind == ModuleKind::Effect) {
            fx[m].reset(reg.makeEffect(kModuleIds[m]));
            if (fx[m]) fx[m]->prepare(double(kSampleRate));
        } else {
            inst[m].reset(reg.makeInstrument(kModuleIds[m]));
            if (inst[m]) inst[m]->prepare(double(kSampleRate));
        }
    }
    // The effects hear Tide at its defaults.
    if (reg.find("nami.tide")) {
        source.reset(reg.makeInstrument("nami.tide"));
        if (source) {
            source->prepare(double(kSampleRate));
            float def[kParamsPerModule];
            defaultParams(*reg.find("nami.tide"), def);
            for (int i = 0; i < kParamsPerModule; ++i) source->setParam(i, def[i]);
        }
    }
}

void App::Impl::setRow(int which) {
    const int m = ex().module;
    if (m < 0) return;
    const ModuleInfo& info = moduleInfo(m);
    for (int h = 0; h < 4; ++h) {
        const int idx = rowBase() + h;
        const ParamInfo* p = paramAt(info, idx);
        if (!p) continue;
        params[m][idx] = which == 0 ? 0.f : (which == 1 ? 1.f : p->def);
    }
}

void App::input(const InputFrame& frame) {
    Impl& s = *impl_;
    s.in = frame;
    if (frame.wasPressed(Btn::R1)) s.exhibit = (s.exhibit + 1) % kExhibitCount;
    if (frame.wasPressed(Btn::L1)) s.exhibit = (s.exhibit + kExhibitCount - 1) % kExhibitCount;
    if (frame.wasPressed(Btn::A)) {
        s.sounding = !s.sounding;
        if (s.sounding) {
            s.noteClock = 0.0;
            s.pendingNote = true;
            s.drumClock = 0.0;
            s.drumStep = 0;
            s.drumPending = true;
        }
    }
    if (frame.wasPressed(Btn::Start)) s.playing = !s.playing;
    if (s.isMachine()) {
        if (frame.wasPressed(Btn::X)) s.position = 0.0;
        if (frame.wasPressed(Btn::B)) s.position = s.length * 0.5;
        if (frame.wasPressed(Btn::Y)) s.position = s.length * 0.97;
        if (frame.wasPressed(Btn::Select)) s.recording = !s.recording;
    } else {
        if (frame.wasPressed(Btn::X)) s.setRow(0);
        if (frame.wasPressed(Btn::Y)) s.setRow(1);
        if (frame.wasPressed(Btn::B)) s.setRow(2);
    }
}

void App::Impl::stepNotes(float dt) {
    const bool wasGate = gate;
    noteBegan = false;
    if (sounding) {
        if (!pendingNote) noteClock += dt;
        if (pendingNote || noteClock >= kNotePeriod) {
            if (!pendingNote) noteClock -= kNotePeriod;
            pendingNote = false;
            ++noteIndex;
            chord = 1 + (noteIndex - 1) % 4;
            ampStage = 1;
            filterEnv = 1.f;
            pluck = 1.f;
            noteBegan = true;
        }
        gate = noteClock < kGate;
    } else {
        gate = false;
    }
    noteEnded = wasGate && !gate;

    // The amp envelope follows Tide's AMP page (times on its exponential scales).
    const float* p = params[kModTide];
    const float a = 0.001f * std::pow(5000.f, p[TideP::kAttack]);
    const float d = 0.005f * std::pow(1600.f, p[TideP::kDecay]);
    const float sus = p[TideP::kSustain];
    const float r = 0.005f * std::pow(1600.f, p[TideP::kRelease]);
    if (ampStage == 1) {
        if (!gate) ampStage = 3;
        else {
            amp += dt / a;
            if (amp >= 1.f) {
                amp = 1.f;
                ampStage = 2;
            }
        }
    } else if (ampStage == 2) {
        if (!gate) ampStage = 3;
        else amp = sus + (amp - sus) * std::exp(-dt * 5.f / d);
    }
    if (ampStage == 3) {
        amp *= std::exp(-dt * 5.f / r);
        if (amp < 0.001f) {
            amp = 0.f;
            ampStage = 0;
        }
    }
    const float contour = 0.02f * std::pow(300.f, p[TideP::kContour]);
    filterEnv *= std::exp(-dt * 4.f / contour);
    pluck *= std::exp(-dt / 0.12f);
}

void App::Impl::fakeTide() {
    const float* p = params[kModTide];
    live = LiveState();
    if (ampStage == 0) return;
    const float shape = p[TideP::kShape], cutoff = p[TideP::kCutoff], res = p[TideP::kResonance];
    const float sweep = p[TideP::kSweep], drive = p[TideP::kDrive];
    const float vol = p[TideP::kVolume];
    const float gain = vol < 0.002f ? 0.f : std::pow(10.f, (-48.f + 54.f * vol) / 20.f);
    const float accent = 1.f - p[TideP::kVelocity] * 0.45f * float(noteIndex % 2);
    const float effCut = clamp(cutoff + sweep * filterEnv * 0.74f, 0.f, 1.f);

    live.v[TideP::kLiveCutoff] = effCut;
    live.v[TideP::kLiveResonance] = res;
    live.v[TideP::kLiveFilterEnv] = filterEnv;
    live.v[TideP::kLiveShape] = shape;
    live.voices = uint8_t(chord);
    live.lastNote = uint8_t(57 + noteIndex % 5);
    live.level = clamp(amp * gain * accent * (0.5f + 0.1f * float(chord)), 0.f, 1.f);

    // One cycle of a 220 Hz note through a resonant low-pass, settled over a few cycles.
    const float f0 = 220.f, fc = 40.f * std::pow(450.f, effCut);
    const float g = std::tan(kGalleryPi * std::fmin(fc / (f0 * 128.f), 0.45f));
    const float k = 2.f - 1.9f * res;
    const float a1 = 1.f / (1.f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    float ic1 = 0.f, ic2 = 0.f, buf[128];
    for (int pass = 0; pass < 4; ++pass)
        for (int i = 0; i < 128; ++i) {
            const float x = shapeWave(float(i) / 128.f, shape);
            const float v3 = x - ic2;
            const float v1 = a1 * ic1 + a2 * v3;
            const float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.f * v1 - ic1;
            ic2 = 2.f * v2 - ic2;
            buf[i] = v2;
        }
    float mean = 0.f;
    for (int i = 0; i < 128; ++i) mean += buf[i];
    mean /= 128.f;
    float peak = 0.f;
    const float push = 1.f + 3.f * drive;
    for (int i = 0; i < 128; ++i) {
        buf[i] = std::tanh((buf[i] - mean) * push) / std::tanh(push);
        peak = std::fmax(peak, std::fabs(buf[i]));
    }
    const float norm = (peak > 1.f ? 1.f / peak : 1.f) * amp * accent;
    for (int i = 0; i < 128; ++i) live.scope[i] = buf[i] * norm;
}

void App::Impl::fakeCove(float dt) {
    const float* p = params[kModCove];
    const float input = sounding ? pluck : 0.f;
    delaySmooth += (p[CoveP::kTime] - delaySmooth) * std::fmin(1.f, dt * 3.f);
    float delaySec = 0.02f * std::pow(75.f, delaySmooth);
    static const float kSyncBeats[7] = {0.f, 0.25f, 0.5f, 0.75f, 1.f, 1.5f, 2.f};
    const int sync = stepOf(p[CoveP::kSync], 7);
    if (sync > 0) delaySec = kSyncBeats[sync] * 0.5f;
    const bool hold = stepOf(p[CoveP::kHold], 2) == 1;
    const float age = p[CoveP::kAge];
    const float fb = p[CoveP::kFeedback] * 1.08f * (1.f - 0.1f * age);

    const int d = clamp(int(delaySec * 60.f + 0.5f), 1, 250);
    const float past = history[(head - d) & 255];
    loop = hold ? past : fb * past;
    loop = loop / (1.f + 0.25f * loop);   // the loop's soft clip
    if (loop < 0.002f) loop = 0.f;
    history[head] = (hold ? 0.f : input) + loop;
    head = (head + 1) & 255;
    wowPhase = std::fmod(wowPhase + dt * (0.45f + 0.5f * age), 1.f);

    live = LiveState();
    const float mx = p[CoveP::kMix];
    const float dry = std::cos(mx * kGalleryPi * 0.5f), wet = std::sin(mx * kGalleryPi * 0.5f);
    const float out = clamp(dry * input * 0.9f + wet * loop, 0.f, 1.f);
    if (out <= 0.f && loop <= 0.f) return;
    live.level = out;
    live.v[CoveP::kLiveTime] = clamp(std::log(delaySec / 0.02f) / std::log(75.f), 0.f, 1.f);
    live.v[CoveP::kLiveFeedback] = p[CoveP::kFeedback];
    live.v[CoveP::kLiveWow] = wowPhase;
    live.v[CoveP::kLiveLoop] = clamp(loop, 0.f, 1.f);
    for (int i = 0; i < 128; ++i) {
        const float u = float(i) / 127.f;
        live.scope[i] = out * (0.4f + 0.6f * u) * std::sin(float(i) * 0.45f + float(time) * 9.f);
    }
}

void App::Impl::fakeMeters() {
    level[0] = level[1] = 0.f;
    if (sounding) {
        level[0] = 0.08f + 0.85f * pluck;
        level[1] = 0.06f + 0.72f * pluck * (0.8f + 0.2f * float(noteIndex % 2));
    } else if (playing) {
        const float b = float(std::fmod(beat, 1.0));
        level[0] = 0.12f + 0.3f * std::exp(-b * 4.f);
        level[1] = 0.1f + 0.26f * std::exp(-b * 4.f);
    }
}

// A chord on each note of the clock: one to four notes, as the fake Tide counts its voices.
void App::Impl::playNotes(int m, int slot, Instrument& target) {
    static const int kChord[4] = {0, 7, 12, 16};
    const int root = m == kModHalyard ? 45 + 2 * (noteIndex % 3) : (m == kModDrift ? 60 : 57 + noteIndex % 5);
    const int n = clamp(chord, 1, 4);
    heldCount[slot] = 0;
    for (int i = 0; i < n; ++i) {
        const int note = root + kChord[i];
        target.noteOn(note, i == 0 ? 0.9f : 0.7f);
        held[slot][heldCount[slot]++] = note;
    }
}

void App::Impl::releaseNotes(int slot, Instrument& target) {
    for (int i = 0; i < heldCount[slot]; ++i) target.noteOff(held[slot][i]);
    heldCount[slot] = 0;
}

// Plays the module for this frame's worth of audio and takes what it publishes.
void App::Impl::runModule(int m, float dt) {
    if (mods[m]) {
        runSource(m, dt);
        return;
    }
    Instrument* player = inst[m] ? inst[m].get() : source.get();
    Effect* effect = fx[m].get();
    live = LiveState();
    if (!player && !effect) return;
    const ModuleInfo& info = moduleInfo(m);
    if (inst[m])
        for (int i = 0; i < kParamsPerModule; ++i)
            if (paramAt(info, i)) inst[m]->setParam(i, params[m][i]);
    if (effect)
        for (int i = 0; i < kParamsPerModule; ++i)
            if (paramAt(info, i)) effect->setParam(i, params[m][i]);

    if (m == kModShingle) {
        // Sixteenths from the pattern while sounding; drums play out by themselves.
        if (sounding) {
            if (!drumPending) drumClock += dt;
            while (drumPending || drumClock >= kDrumStep) {
                if (!drumPending) drumClock -= kDrumStep;
                drumPending = false;
                const uint16_t mask = kDrumSteps[drumStep & 31];
                for (int pad = 0; pad < 16; ++pad)
                    if (mask & (1u << pad)) player->noteOn(36 + pad, (drumStep & 3) == 0 ? 0.95f : 0.7f);
                ++drumStep;
            }
        }
    } else if (player) {
        // The effects share one source, so its notes are kept under slot 0 (Tide's, which
        // never runs for real), not under whichever effect is showing.
        const int slot = inst[m] ? m : 0;
        if (noteEnded || (!sounding && heldCount[slot] > 0)) releaseNotes(slot, *player);
        if (noteBegan) {
            releaseNotes(slot, *player);
            playNotes(m, slot, *player);
        }
    }

    HostClock clock;
    clock.bpm = 120.0;
    clock.beat = beat;
    clock.playing = playing;
    clock.tapeRate = 1.f;
    framesOwed += double(dt) * double(kSampleRate);
    float left[kBlock], right[kBlock];
    while (framesOwed >= 1.0) {
        const int n = framesOwed >= double(kBlock) ? kBlock : int(framesOwed);
        if (player) player->render(left, right, n, clock);
        else
            for (int i = 0; i < n; ++i) left[i] = right[i] = 0.f;
        if (effect) effect->process(left, right, n, clock);
        framesOwed -= double(n);
    }
    if (effect) effect->publish(live);
    else if (player) player->publish(live);
}

// A modulation source: ticked once a 64-frame block, as the renderer does, with the gallery's
// clock, a key at each note of the fake playing, and the level of a Tide playing those notes
// (which Wake follows). Whole blocks only; the rest waits for the next frame.
void App::Impl::runSource(int m, float dt) {
    Modulator& src = *mods[m];
    const ModuleInfo& info = moduleInfo(m);
    for (int i = 0; i < kParamsPerModule; ++i)
        if (paramAt(info, i)) src.setParam(i, params[m][i]);
    Instrument* player = source.get();
    int keys = 0;
    if (player) {
        if (noteEnded || (!sounding && heldCount[0] > 0)) releaseNotes(0, *player);
        if (noteBegan) {
            releaseNotes(0, *player);
            playNotes(m, 0, *player);
            keys = heldCount[0];
        }
    }
    float left[kBlock], right[kBlock];
    static float level = 0.f;   // the last block's peak, carried into the next frame
    framesOwed += double(dt) * double(kSampleRate);
    double at = 0.0;
    while (framesOwed >= double(kBlock)) {
        ModInput in;
        in.clock.bpm = 120.0;
        in.clock.beat = beat + at * kBeatsPerSec;
        in.clock.playing = playing;
        in.keys = keys;
        in.levelPre = in.levelPost = level;   // the block before, as the renderer measures it
        keys = 0;
        src.tick(in);
        level = 0.f;
        if (player) {
            player->render(left, right, kBlock, in.clock);
            for (int i = 0; i < kBlock; ++i) level = std::fmax(level, std::fmax(std::fabs(left[i]), std::fabs(right[i])));
        }
        framesOwed -= double(kBlock);
        at += double(kBlock) / double(kSampleRate);
    }
    live = LiveState();
    src.publish(live);
}

void App::update(double dtd) {
    Impl& s = *impl_;
    const float dt = float(dtd);
    s.dt = dt;
    s.time += dtd;
    if (s.playing) s.beat += dtd * kBeatsPerSec;

    const float axis[4] = {s.in.lx, s.in.ly, s.in.rx, s.in.ry};
    if (!s.isMachine()) {
        // Sticks are rate controls: full throw crosses the range in 1.25 s.
        float* p = s.params[s.ex().module];
        const int base = s.rowBase();
        int strongest = -1;
        float most = 0.12f;
        for (int h = 0; h < 4; ++h) {
            const float a = axis[h];
            if (a != 0.f) p[base + h] = clamp(p[base + h] + a * std::fabs(a) * 0.8f * dt, 0.f, 1.f);
            if (std::fabs(a) > most) {
                most = std::fabs(a);
                strongest = h;
            }
        }
        if (strongest >= 0) {
            s.touched = strongest;
            s.touchedUntil = s.time + 0.4;
        } else if (s.time > s.touchedUntil) {
            s.touched = -1;
        }
    } else {
        s.touched = -1;
        // The left stick shuttles the tape either way; otherwise it plays at rate 1.
        const float shuttle = s.in.lx;
        s.rate = std::fabs(shuttle) > 0.05f ? 2.f * shuttle : (s.playing ? 1.f : 0.f);
        // The pocket machine has wow and flutter, and the rate a machine is given includes it.
        if (s.rate != 0.f && std::strcmp(s.ex().machine, "nami.pocket") == 0)
            s.rate *= 1.f + 0.012f * std::sin(float(s.time) * 2.f * kGalleryPi * 0.55f) +
                      0.004f * std::sin(float(s.time) * 2.f * kGalleryPi * 6.3f);
        s.position += double(s.rate) * dtd * double(kSampleRate);
        if (s.position < 0.0) s.position = 0.0;
        if (s.position > s.length) {
            s.position = s.length;
            s.playing = false;
        }
    }

    s.stepNotes(dt);
    if (s.isMachine()) {
        s.live = LiveState();
        s.fakeMeters();
    } else if (s.runsForReal()) {
        s.runModule(s.ex().module, dt);
    } else if (s.ex().module == kModCove) {
        s.fakeCove(dt);
    } else {
        s.fakeTide();
    }
}

void App::draw(Canvas& c) {
    Impl& s = *impl_;
    s.drawStatus(c);
    if (s.isMachine()) {
        TapeMachineView v;
        v.area = kMachineArea;
        v.machineId = s.ex().machine;
        v.positionFrames = s.position;
        v.lengthFrames = s.length;
        v.rate = s.rate;
        v.playing = s.rate != 0.f;
        v.recording = s.recording;
        v.level[0] = s.level[0];
        v.level[1] = s.level[1];
        v.time = s.time;
        v.dt = s.dt;
        drawTapeMachine(c, v);
        s.drawTapeStrip(c);
    } else {
        const ModuleInfo& info = moduleInfo(s.ex().module);
        SceneInput si;
        si.area = layout::kScene;
        si.info = &info;
        si.params = s.params[s.ex().module];
        si.live = &s.live;
        si.page = s.ex().page;
        si.altRow = s.altRow();
        si.touched = s.touched;
        si.time = s.time;
        si.dt = s.dt;
        si.beat = s.beat;
        si.playing = s.playing;
        drawScene(c, info.id, si);
    }
    s.drawParams(c);
    s.drawHints(c);
}

void App::renderAudio(float* out, int frames, const float* in) {
    for (int i = 0; i < frames * 2; ++i) out[i] = 0.f;
}

void App::setOutputLatency(int frames) {}
void App::setAudioHealth(const AudioHealth&) {}
uint64_t App::audioCpus() const { return 0; }   // its one audio thread goes where the system likes
int App::runTool(const AppConfig&, const std::vector<std::string>&) { return -1; }
void App::setCapture(CaptureDevice*) {}   // the gallery records nothing
bool App::wantsQuit() const { return false; }
int App::exitCode() const { return 0; }
void App::saveNow() {}
bool App::selectSheetRow(const std::string&) { return false; }   // no system sheet here
void App::showWelcome(const std::string&) {}                    // no welcome here
void App::putChords(const std::vector<int>&) {}

// --- status strip ---

void App::Impl::drawStatus(Canvas& c) {
    const Theme& t = theme();
    c.fillRect(0.f, 0.f, kCanvasW, 48.f, t.panel);
    c.line(0.f, 48.f, kCanvasW, 48.f, t.body, stroke::kHair, Cap::Butt);
    const float base = 31.f;
    c.text(24.f, base, "GALLERY", Font::Regular, type::kLabel, kDim, AlignLeft | AlignBaseline, type::kLabelSpacing);
    float x = 24.f + c.textWidth("GALLERY", Font::Regular, type::kLabel, type::kLabelSpacing) + 18.f;
    c.text(x, base, ex().title, Font::SemiBold, type::kLabel, t.neutral, AlignLeft | AlignBaseline, type::kLabelSpacing);
    x += c.textWidth(ex().title, Font::SemiBold, type::kLabel, type::kLabelSpacing) + 14.f;
    c.text(x, base, ex().detail, Font::Regular, type::kLabel, t.neutral, AlignLeft | AlignBaseline, type::kLabelSpacing);

    char buf[32];
    std::snprintf(buf, sizeof buf, "%d / %d", exhibit + 1, kExhibitCount);
    c.text(1000.f, base, buf, Font::Medium, type::kLabel, t.neutral, AlignRight | AlignBaseline, 1.f);

    struct Flag { const char* name; bool on; };
    const Flag flags[4] = {{"R2", altRow()}, {"SOUND", sounding}, {"PLAY", playing}, {"REC", recording}};
    float fx = 900.f;
    for (int i = 3; i >= 0; --i) {
        const float w = c.textWidth(flags[i].name, Font::Medium, type::kTiny, 1.f) + 16.f;
        fx -= w;
        if (flags[i].on) c.fillRoundedRect(fx, 12.f, w, 24.f, 6.f, i == 3 ? t.record : t.neutral);
        else c.strokeRoundedRect(fx, 12.f, w, 24.f, 6.f, t.body, stroke::kHair);
        c.text(fx + w * 0.5f, 24.f, flags[i].name, Font::Medium, type::kTiny, flags[i].on ? t.background : kDim,
               AlignCenter | AlignMiddle, 1.f);
        fx -= 8.f;
    }
}

// --- under a tape machine: a plain map of the tape, for context ---

void App::Impl::drawTapeStrip(Canvas& c) {
    const Theme& t = theme();
    const float x0 = 24.f, x1 = 1000.f, top = 282.f, laneH = 30.f;
    for (int i = 0; i <= 12; ++i) {
        const float x = x0 + (x1 - x0) * float(i) / 12.f;
        c.line(x, top - 8.f, x, top + 8.f * laneH, t.body.alpha(i % 3 == 0 ? 0.9f : 0.45f), stroke::kHair, Cap::Butt);
    }
    for (int lane = 0; lane < 8; ++lane) {
        const float y = top + laneH * float(lane);
        c.line(x0, y + laneH, x1, y + laneH, t.body.alpha(0.5f), stroke::kHair, Cap::Butt);
        // A few fixed regions per lane.
        for (int r = 0; r < 3; ++r) {
            const float a = float((lane * 37 + r * 53) % 100) / 100.f;
            const float w = 0.04f + float((lane * 11 + r * 29) % 17) / 100.f;
            const float rx = x0 + (x1 - x0) * (a * 0.85f);
            const float rw = (x1 - x0) * w;
            if (rx + rw > x1) continue;
            c.fillRoundedRect(rx, y + 5.f, rw, laneH - 10.f, 4.f, mix(t.panel, t.body, 0.6f));
        }
    }
    const float frac = length > 0.0 ? float(position / length) : 0.f;
    const float px = x0 + (x1 - x0) * clamp(frac, 0.f, 1.f);
    c.line(px, top - 14.f, px, top + 8.f * laneH + 6.f, recording ? t.record : t.neutral, stroke::kLine, Cap::Butt);
}

// --- four parameter cells ---

void App::Impl::drawParams(Canvas& c) {
    const Theme& t = theme();
    const float top = layout::kParams.y;
    c.fillRect(0.f, top, kCanvasW, layout::kParams.h, t.panel);
    c.line(0.f, top, kCanvasW, top, t.body, stroke::kHair, Cap::Butt);
    for (int h = 0; h < 4; ++h) {
        const float x = 256.f * float(h);
        if (h > 0) c.line(x, top + 16.f, x, top + 112.f, t.body, stroke::kHair, Cap::Butt);
        char name[32], value[16];
        float v = 0.f;
        Color col = t.neutral;
        if (isMachine()) {
            static const char* const kNames[4] = {"POSITION", "SPEED", "LEFT", "RIGHT"};
            upper(kNames[h], name, sizeof name);
            const float vals[4] = {length > 0.0 ? float(position / length) : 0.f, rate, level[0], level[1]};
            v = vals[h];
            col = kDim;
        } else {
            const ModuleInfo& info = moduleInfo(ex().module);
            const int idx = rowBase() + h;
            const ParamInfo* p = paramAt(info, idx);
            upper(p ? p->name : "", name, sizeof name);
            v = params[ex().module][idx];
            col = altRow() ? hueDim(h) : hueColor(h);
        }
        std::snprintf(value, sizeof value, "%d", int(std::lround(v * 100.f)));
        c.text(x + 24.f, top + 34.f, name, Font::Medium, type::kLabel, col, AlignLeft | AlignBaseline, type::kLabelSpacing);
        c.text(x + 22.f, top + 100.f, value, Font::Light, type::kValue, col);
        const float bx0 = x + 24.f, bx1 = x + 232.f, by = top + 114.f;
        c.line(bx0, by, bx1, by, t.body, 2.f);
        c.line(bx0, by, bx0 + (bx1 - bx0) * clamp(std::fabs(v), 0.f, 1.f), by, col, stroke::kLine);
    }
}

// --- hint bar ---

void App::Impl::drawHints(Canvas& c) {
    const Theme& t = theme();
    const float top = layout::kHints.y;
    c.line(0.f, top, kCanvasW, top, t.body, stroke::kHair, Cap::Butt);
    struct Hint { const char* key; const char* what; };
    const Hint sceneHints[5] = {{"L1 R1", "EXHIBIT"}, {"R2", "SECOND ROW"}, {"A", "SOUND"}, {"START", "PLAY"},
                                {"X Y B", "ZERO  ONE  DEFAULT"}};
    const Hint tapeHints[5] = {{"L1 R1", "EXHIBIT"}, {"L STICK", "SHUTTLE"}, {"START", "PLAY"}, {"SELECT", "RECORD"},
                               {"X B Y", "START  MIDDLE  END"}};
    const Hint* hints = isMachine() ? tapeHints : sceneHints;
    float x = 24.f;
    const float mid = top + 40.f;
    for (int i = 0; i < 5; ++i) {
        const float kw = c.textWidth(hints[i].key, Font::Medium, type::kTiny, 1.f) + 20.f;
        c.strokeRoundedRect(x, mid - 14.f, kw, 28.f, 7.f, t.neutral, stroke::kHair);
        c.text(x + kw * 0.5f, mid, hints[i].key, Font::Medium, type::kTiny, t.neutral, AlignCenter | AlignMiddle, 1.f);
        x += kw + 10.f;
        c.text(x, mid, hints[i].what, Font::Regular, type::kTiny, kDim, AlignLeft | AlignMiddle, 1.5f);
        x += c.textWidth(hints[i].what, Font::Regular, type::kTiny, 1.5f) + 26.f;
    }
}

}  // namespace nr
