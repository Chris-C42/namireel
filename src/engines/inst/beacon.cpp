// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/inst/beacon.h"

#include <cmath>

#include "dsp/fastmath.h"

namespace nr {

const char* const Beacon::kAlgorithmLabels[Beacon::kAlgorithms] = {"pair", "twin",  "stack", "bass",
                                                                    "keys", "bell", "glass", "organ"};
const float Beacon::kRatioValues[Beacon::kRatios] = {0.5f, 1.f, 1.41421356f, 1.5f, 2.f, 2.5f, 3.f, 3.5f,
                                                     4.f,  5.f, 6.f,         7.f,  8.f, 9.f,  11.f, 14.f};

namespace {

constexpr const char* kRatioLabels[Beacon::kRatios] = {"0.5", "1", "1.41", "1.5", "2",  "2.5", "3",  "3.5",
                                                       "4",   "5", "6",    "7",   "8",  "9",   "11", "14"};

constexpr PageInfo kBeaconPages[3] = {
    {"engine",
     {selector("ratio", "ratio", Beacon::kRatios, 1, kRatioLabels),
      param("depth", "depth", 0.4f, 0.f, 100.f, "%"),
      param("strike", "strike", 0.45f, 0.f, 100.f, "%"),
      param("fade", "fade", 0.48f, 20.f, 10000.f, "ms", ParamCurve::Exp)},
     {selector("algorithm", "algorithm", Beacon::kAlgorithms, 0, Beacon::kAlgorithmLabels),
      param("feedback", "feedback", 0.f, 0.f, 100.f, "%"),
      param("detune", "detune", 0.2f, 0.f, 100.f, "%"),
      param("blend", "blend", 0.3f, 0.f, 100.f, "%")}},
    kAmpPage,
    {"tone",
     {param("touch", "touch", 0.5f, 0.f, 100.f, "%"),
      param("taper", "taper", 0.4f, 0.f, 100.f, "%"),
      param("swell", "swell", 0.f, 1.f, 4000.f, "ms", ParamCurve::Exp),
      param("fine", "fine", 0.5f, -50.f, 50.f, "ct", ParamCurve::Linear, true)},
     {kNoParam, kNoParam, kNoParam, kNoParam}}};

constexpr ModuleInfo kBeaconInfo = {"nami.beacon", "Beacon", ModuleKind::Synth, 3, kBeaconPages,
                                    "Four operators turning in the lamp room. Seen for miles."};

// The eight algorithms. Operators are 0..3 (op 1..4).
//   base, free, route, weight, out, outBlend, detune, fast, feedback, trim
const Beacon::Algorithm kAlgorithmTable[Beacon::kAlgorithms] = {
    // pair: 2 -> 1, and an octave-up pair 4 -> 3 that blend brings in.
    {{1.f, 1.f, 2.f, 2.f}, 0x2 | 0x8,
     {{0.f, 1.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 1.f}, {0.f, 0.f, 0.f, 0.f}},
     {0.f, 1.f, 0.f, 0.8f}, {1.f, 0.f, 0.f, 0.f}, {0.f, 0.f, 0.6f, 0.f}, {-1.f, 0.5f, 1.f, -0.5f}, 0x0, 0x2, 1.f},
    // twin: two 2 -> 1 pairs, the second detuned against the first.
    {{1.f, 1.f, 1.f, 1.f}, 0x2 | 0x8,
     {{0.f, 1.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 1.f}, {0.f, 0.f, 0.f, 0.f}},
     {0.f, 1.f, 0.f, 1.f}, {1.f, 0.f, 0.f, 0.f}, {0.f, 0.f, 1.f, 0.f}, {-1.5f, -1.5f, 1.5f, 1.5f}, 0x0, 0x2 | 0x8, 1.f},
    // stack: 4 -> 3 -> 2 -> 1, every modulator at the free ratio; blend lets op 2 be heard.
    {{1.f, 1.f, 1.f, 1.f}, 0x2 | 0x4 | 0x8,
     {{0.f, 1.f, 0.f, 0.f}, {0.f, 0.f, 1.f, 0.f}, {0.f, 0.f, 0.f, 1.f}, {0.f, 0.f, 0.f, 0.f}},
     {0.f, 1.f, 0.55f, 0.35f}, {1.f, 0.f, 0.f, 0.f}, {0.f, 0.5f, 0.f, 0.f}, {-1.f, 0.5f, -0.5f, 1.f}, 0x8, 0x8, 1.f},
    // bass: 4 -> 2 -> 1 with op 2 at 1:1 and op 4 at the free ratio; op 3 a sine an octave down.
    {{1.f, 1.f, 0.5f, 1.f}, 0x8,
     {{0.f, 1.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 1.f}, {0.f, 0.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 0.f}},
     {0.f, 1.f, 0.f, 0.6f}, {1.f, 0.f, 0.f, 0.f}, {0.f, 0.f, 0.9f, 0.f}, {-1.f, 1.f, 0.f, 0.5f}, 0x8, 0x2, 1.f},
    // keys: a 1:1 body 2 -> 1, and a tine 4 -> 3 at the free ratio, fading three times as fast.
    {{1.f, 1.f, 1.f, 1.f}, 0x8,
     {{0.f, 1.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 1.f}, {0.f, 0.f, 0.f, 0.f}},
     {0.f, 0.75f, 0.f, 1.2f}, {1.f, 0.f, 0.f, 0.f}, {0.f, 0.f, 0.8f, 0.f}, {-1.f, 0.f, 1.f, 0.f}, 0x8, 0x2, 1.f},
    // bell: 2 -> 1 at the free ratio, fading three times as fast; a hum an octave down, 4 -> 3.
    {{1.f, 1.f, 0.5f, 0.5f}, 0x2 | 0x8,
     {{0.f, 1.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 1.f}, {0.f, 0.f, 0.f, 0.f}},
     {0.f, 1.f, 0.f, 0.5f}, {1.f, 0.f, 0.f, 0.f}, {0.f, 0.f, 0.7f, 0.f}, {-0.5f, 1.f, 0.5f, -1.f}, 0x2, 0x8, 1.f},
    // glass: op 4 at the free ratio into three carriers at 1, 2, and 3.
    {{1.f, 2.f, 3.f, 1.f}, 0x8,
     {{0.f, 0.f, 0.f, 1.f}, {0.f, 0.f, 0.f, 0.6f}, {0.f, 0.f, 0.f, 0.4f}, {0.f, 0.f, 0.f, 0.f}},
     {0.f, 0.f, 0.f, 1.f}, {1.f, 0.f, 0.f, 0.f}, {0.f, 0.55f, 0.35f, 0.f}, {-1.f, 1.f, -0.5f, 0.25f}, 0x0, 0x8, 1.f},
    // organ: four carriers at 1, 2, 0.5, and the free ratio; op 4 also growls into op 1.
    {{1.f, 2.f, 0.5f, 1.f}, 0x8,
     {{0.f, 0.f, 0.f, 0.5f}, {0.f, 0.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 0.f}},
     {0.f, 0.f, 0.f, 1.f}, {1.f, 0.f, 0.6f, 0.f}, {0.f, 0.75f, 0.f, 0.55f}, {-1.f, 1.f, 0.5f, -0.5f}, 0x0, 0x8, 1.f},
};

constexpr float kTwoPiInv = 1.f / 6.28318530718f;
constexpr float kDepthRad = 7.f;        // index at full depth (radians)
constexpr float kStrikeRad = 10.f;      // what full strike adds at the envelope's top
constexpr float kFastDepth = 0.1f;      // a fast operator (a tine, a bell's shimmer) keeps this share of depth
constexpr float kFeedbackRad = 2.6f;    // feedback at the top of its range
constexpr float kDetuneCents = 22.f;    // the detune control's reach, per unit of an operator's share
constexpr float kFineCents = 50.f;
constexpr float kAliasHz = 16000.f;     // keep each modulator's sidebands under this
constexpr float kNyquistFadeHz = 4000.f;  // a carrier fades out over this much below 20 kHz
constexpr float kCarrierTopHz = 20000.f;
constexpr float kMaxInc = 0.45f;
constexpr float kTouchSpan = 1.5f;      // velocity's pull on the index at full touch, per unit from 0.8
constexpr float kTaperOctaves = 1.25f;  // at full taper the index halves every 0.8 octave above C3
constexpr float kTaperFrom = 48.f;
constexpr float kVibratoHz = 5.6f;
constexpr float kVibratoSemitones = 0.3f;
constexpr float kModIndexBoost = 0.6f;  // full performance modulation raises the index by 60%
constexpr float kBrightScale = 1.f / 12.f;
constexpr float kOpScale = 1.f / 6.f;

inline float cube(float x) { return x * x * x; }

}  // namespace

const Beacon::Algorithm& Beacon::algorithm(int index) { return kAlgorithmTable[clamp(index, 0, kAlgorithms - 1)]; }

const ModuleInfo& Beacon::moduleInfo() { return kBeaconInfo; }

Beacon::Beacon() : PolySynth(kBeaconInfo) {
    setSmoothed(kFade, false);   // times: read as coefficients
    setSmoothed(kSwell, false);
    setSmoothed(kTouch, false);  // read at note-on
    // Sines carry all their energy where the ear hears it best: a little under the usual half
    // scale, so a Beacon sits about as loud as a Tide of the same brightness.
    voiceGain_ = 0.35f;
    for (float& s : scope_) s = 0.f;
    prepare(kSampleRate);
}

void Beacon::onPrepare() { fadeValue_ = swellValue_ = -1.f; }

void Beacon::onReset() {
    for (Voice& vc : voices_) vc = Voice();
    vibratoPhase_ = 0.f;
    vibratoRatio_ = 1.f;
    pendingVelocity_ = 0.8f;
    notes_ = 0;
    for (float& s : scope_) s = 0.f;
    scopePos_ = 0;
    scopeVoice_ = -1;
}

void Beacon::noteOn(int note, float velocity) {
    pendingVelocity_ = velocity > 1.f ? 1.f : (velocity > 0.f ? velocity : 0.f);
    PolySynth::noteOn(note, velocity);
}

void Beacon::onControl(const HostClock&) {
    algo_ = stepOf(value(kAlgorithm), kAlgorithms);
    const Algorithm& a = kAlgorithmTable[algo_];

    // The free ratio, moved by fine.
    const float fine = (value(kFine) - 0.5f) * 2.f * kFineCents;
    ratio_ = kRatioValues[stepOf(value(kRatio), kRatios)] * semitonesToRatio(fine * 0.01f);

    // Detune: each operator by its share of a spread that grows slowly at first.
    const float d = value(kDetune);
    const float cents = kDetuneCents * d * d;
    for (int i = 0; i < 4; ++i) detuneRatio_[i] = semitonesToRatio(a.detune[i] * cents * 0.01f);

    // The index, in radians: depth and strike rise slowly at first, so the low end of each
    // has room for the gentle settings.
    const float depth = value(kDepth), strike = value(kStrike);
    depthRad_ = kDepthRad * depth * depth;
    strikeRad_ = kStrikeRad * strike * strike;

    // Feedback, in turns per unit of the last two outputs summed (so halved for their mean).
    const float fb = value(kFeedback);
    const float beta = kFeedbackRad * fb * std::sqrt(fb) * kTwoPiInv * 0.5f;
    fb1_ = (a.feedback & 0x2) ? beta : 0.f;
    fb3_ = (a.feedback & 0x8) ? beta : 0.f;

    // The output mix: blend brings the second voice in. The sum is held to a steady loudness
    // (sines at different pitches add by power), then trimmed per algorithm.
    const float blend = value(kBlend);
    float power = 0.f;
    for (int i = 0; i < 4; ++i) {
        level_[i] = a.out[i] + blend * a.outBlend[i];
        power += level_[i] * level_[i];
    }
    const float norm = a.trim / std::sqrt(power > 1e-6f ? power : 1e-6f);
    for (float& l : level_) l *= norm;

    touch_ = value(kTouch);
    taper_ = value(kTaper);

    // The modulation envelope: a rise in the swell time, then a fall to nothing in the fade
    // time (the same after note-off). Stepped once per control period.
    if (value(kFade) != fadeValue_ || value(kSwell) != swellValue_) {
        fadeValue_ = value(kFade);
        swellValue_ = value(kSwell);
        const ParamInfo& fp = kBeaconPages[0].main[3];
        const ParamInfo& sp = kBeaconPages[2].main[2];
        const float fadeSec = expMap(fp.lo, fp.hi, fadeValue_) * 0.001f;
        const float swellSec = expMap(sp.lo, sp.hi, swellValue_) * 0.001f;
        modShape_.set(swellSec, fadeSec, 0.f, fadeSec, sampleRate() / (float)kControlPeriod);
    }

    // Performance modulation: vibrato, and a brighter index.
    const float m = mod();
    modBoost_ = 1.f + kModIndexBoost * m;
    vibratoPhase_ += kVibratoHz * (float)kControlPeriod / sampleRate();
    if (vibratoPhase_ >= 1.f) vibratoPhase_ -= 1.f;
    vibratoRatio_ = m > 0.f ? semitonesToRatio(m * kVibratoSemitones * fastSin01(vibratoPhase_)) : 1.f;

    scopeVoice_ = leadVoice();
}

// The voice's operator frequencies, indices, and output levels for the coming control period.
void Beacon::setVoice(Voice& vc, const VoicePitch& pitch, bool ramp) {
    const Algorithm& a = kAlgorithmTable[algo_];
    const float sr = sampleRate();
    const float base = pitch.freq * vibratoRatio_;
    const float inv = 1.f / (float)kControlPeriod;

    // The index for this note: depth plus strike times the envelope, times touch, key scale,
    // and mod. A fast operator follows the envelope's cube (three times as many decibels per
    // second) and keeps only a little of depth, so it is mostly the start of the note.
    const float env = vc.envLevel;
    const float scale = vc.velScale * vc.keyScale * modBoost_;
    const float slow = (depthRad_ + strikeRad_ * env) * scale;
    const float fast = (kFastDepth * depthRad_ + strikeRad_ * cube(env)) * scale;
    float bright = 0.f;

    for (int i = 0; i < 4; ++i) {
        const float ratio = a.base[i] * ((a.free >> i) & 1u ? ratio_ : 1.f) * detuneRatio_[i];
        const float hz = base * ratio;
        const float inc = clamp(hz / sr, 0.f, kMaxInc);
        // As a modulator: limited so its sidebands stay under kAliasHz.
        float idx = 0.f;
        if (a.weight[i] > 0.f) {
            idx = a.weight[i] * ((a.fast >> i) & 1u ? fast : slow);
            const float limit = hz > 1.f ? kAliasHz / hz - 1.f : 1e6f;
            idx = clamp(idx, 0.f, limit > 0.f ? limit : 0.f);
            bright += idx;
        }
        const float turns = idx * kTwoPiInv;
        // As a carrier: fades out before 20 kHz.
        vc.level[i] = level_[i] * clamp((kCarrierTopHz - hz) * (1.f / kNyquistFadeHz), 0.f, 1.f);
        if (ramp) {
            vc.incStep[i] = (inc - vc.inc[i]) * inv;
            vc.indexStep[i] = (turns - vc.index[i]) * inv;
        } else {
            vc.inc[i] = inc;
            vc.incStep[i] = 0.f;
            vc.index[i] = turns;
            vc.indexStep[i] = 0.f;
        }
    }
    vc.bright = bright;
    vc.lockInc = clamp(0.5f * base / sr, 0.f, kMaxInc);
}

void Beacon::voiceStart(int v, const VoicePitch& pitch, bool fromSilence) {
    Voice& vc = voices_[v];
    if (fromSilence) {
        // Every note from silence starts the same way: every operator at phase 0, so the
        // output starts at zero.
        for (int i = 0; i < 4; ++i) vc.phase[i] = 0.f;
        for (int i = 0; i < 2; ++i) vc.fb0[i] = vc.fb1[i] = vc.fb2[i] = vc.fb3[i] = 0.f;
        vc.modEnv.reset();
        vc.envLevel = 0.f;
        vc.lockPhase = 0.f;
    }
    vc.velocity = pendingVelocity_;
    vc.velScale = clamp(1.f + touch_ * kTouchSpan * (vc.velocity - 0.8f), 0.05f, 1.3f);
    vc.keyScale = fastExp2(-taper_ * kTaperOctaves * (pitch.note > kTaperFrom ? pitch.note - kTaperFrom : 0.f) * (1.f / 12.f));
    vc.modEnv.gateOn();
    setVoice(vc, pitch, false);
    vc.fresh = true;
    ++notes_;
}

void Beacon::voiceRelease(int v) { voices_[v].modEnv.gateOff(); }

void Beacon::voiceControl(int v, const VoicePitch& pitch) {
    Voice& vc = voices_[v];
    vc.envLevel = vc.modEnv.next(modShape_);
    // The key scale follows the pitch (bends, glides, and the tape), so it never jumps.
    vc.keyScale = fastExp2(-taper_ * kTaperOctaves * (pitch.note > kTaperFrom ? pitch.note - kTaperFrom : 0.f) * (1.f / 12.f));
    const bool ramp = !vc.fresh;
    vc.fresh = false;
    setVoice(vc, pitch, ramp);
}

namespace {

// One operator over n samples: its output into o[], its phase and its (ramping) increment carried
// on. mod[i] is what the operators above add to its phase, in turns (null: nothing). With fb not
// 0, the sum of its own last two outputs (hist) times fb is added too; otherwise hist is only
// kept up to date, so feedback turned on later starts from the true history.
//
// Operators are run one after another over the whole stretch rather than sample by sample, so
// the samples of one operator do not wait on each other: the sines of a stretch can be worked
// out side by side.
inline void runOperator(float* o, const float* mod, int n, float& phase, float& inc, float step, float fb, float* hist) {
    float p = phase, i = inc;
    if (fb != 0.f) {
        float ya = hist[0], yb = hist[1];
        for (int k = 0; k < n; ++k) {
            const float x = fastSinTurns(p + (mod ? mod[k] : 0.f) + fb * (ya + yb));
            yb = ya;
            ya = x;
            o[k] = x;
            p += i;
            if (p >= 1.f) p -= 1.f;
            i += step;
        }
        hist[0] = ya;
        hist[1] = yb;
    } else {
        if (mod) {
            for (int k = 0; k < n; ++k) {
                o[k] = fastSinTurns(p + mod[k]);
                p += i;
                if (p >= 1.f) p -= 1.f;
                i += step;
            }
        } else {
            for (int k = 0; k < n; ++k) {
                o[k] = fastSinTurns(p);
                p += i;
                if (p >= 1.f) p -= 1.f;
                i += step;
            }
        }
        hist[1] = n > 1 ? o[n - 2] : hist[0];
        hist[0] = o[n - 1];
    }
    phase = p;
    inc = i;
}

// An operator nobody hears this stretch: its phase moves on all the same, so it is in step
// when it is wanted again.
inline void skipOperator(int n, float& phase, float& inc, float step) {
    float p = phase, i = inc;
    for (int k = 0; k < n; ++k) {
        p += i;
        if (p >= 1.f) p -= 1.f;
        i += step;
    }
    phase = p;
    inc = i;
}

// A modulator's output scaled by its (ramping) index, in turns.
inline void scaleByIndex(float* m, const float* o, int n, float& index, float step) {
    float x = index;
    for (int k = 0; k < n; ++k) {
        m[k] = o[k] * x;
        x += step;
    }
    index = x;
}

// The index of a modulator nobody hears moves on as it would have, a sample at a time, so it is
// the same however the stretch is cut.
inline void advanceIndex(int n, float& index, float step) {
    float x = index;
    for (int k = 0; k < n; ++k) x += step;
    index = x;
}

}  // namespace

void Beacon::voiceRender(int v, float* out, int n) {
    Voice& vc = voices_[v];
    const Algorithm& a = kAlgorithmTable[algo_];
    const float* c = vc.level;

    // Which operators matter this stretch: a carrier that is heard, or a modulator with an
    // index that moves one that matters. (Op 1 is a carrier in every algorithm.)
    auto moving = [&](int j) { return vc.index[j] != 0.f || vc.indexStep[j] != 0.f; };
    bool live[4];
    live[0] = true;
    for (int j = 1; j < 4; ++j) {
        bool feeds = false;
        for (int k = 0; k < j; ++k) feeds = feeds || (a.route[k][j] > 0.f && live[k]);
        live[j] = c[j] != 0.f || (moving(j) && feeds);
    }

    float o3[kControlPeriod], o2[kControlPeriod], o1[kControlPeriod], o0[kControlPeriod];
    float m3[kControlPeriod], m2[kControlPeriod], m1[kControlPeriod], mod[kControlPeriod];
    const float r01 = a.route[0][1], r02 = a.route[0][2], r03 = a.route[0][3];
    const float r12 = a.route[1][2], r13 = a.route[1][3], r23 = a.route[2][3];
    const bool use3 = live[3] && moving(3), use2 = live[2] && moving(2), use1 = live[1] && moving(1);

    // Op 4: nothing above it.
    if (live[3]) {
        runOperator(o3, nullptr, n, vc.phase[3], vc.inc[3], vc.incStep[3], fb3_, vc.fb3);
        if (use3) scaleByIndex(m3, o3, n, vc.index[3], vc.indexStep[3]);
    } else {
        skipOperator(n, vc.phase[3], vc.inc[3], vc.incStep[3]);
    }
    if (!use3) advanceIndex(n, vc.index[3], vc.indexStep[3]);
    // Op 3: moved by op 4.
    if (live[2]) {
        const bool moved = use3 && r23 != 0.f;
        if (moved)
            for (int k = 0; k < n; ++k) mod[k] = r23 * m3[k];
        runOperator(o2, moved ? mod : nullptr, n, vc.phase[2], vc.inc[2], vc.incStep[2], 0.f, vc.fb2);
        if (use2) scaleByIndex(m2, o2, n, vc.index[2], vc.indexStep[2]);
    } else {
        skipOperator(n, vc.phase[2], vc.inc[2], vc.incStep[2]);
    }
    if (!use2) advanceIndex(n, vc.index[2], vc.indexStep[2]);
    // Op 2: moved by ops 3 and 4.
    if (live[1]) {
        const bool by3 = use3 && r13 != 0.f, by2 = use2 && r12 != 0.f;
        if (by3 && by2)
            for (int k = 0; k < n; ++k) mod[k] = r13 * m3[k] + r12 * m2[k];
        else if (by3)
            for (int k = 0; k < n; ++k) mod[k] = r13 * m3[k];
        else if (by2)
            for (int k = 0; k < n; ++k) mod[k] = r12 * m2[k];
        runOperator(o1, by3 || by2 ? mod : nullptr, n, vc.phase[1], vc.inc[1], vc.incStep[1], fb1_, vc.fb1);
        if (use1) scaleByIndex(m1, o1, n, vc.index[1], vc.indexStep[1]);
    } else {
        skipOperator(n, vc.phase[1], vc.inc[1], vc.incStep[1]);
    }
    if (!use1) advanceIndex(n, vc.index[1], vc.indexStep[1]);
    // Op 1: moved by any of the others.
    {
        const bool by3 = use3 && r03 != 0.f, by2 = use2 && r02 != 0.f, by1 = use1 && r01 != 0.f;
        for (int k = 0; k < n; ++k) mod[k] = 0.f;
        if (by3)
            for (int k = 0; k < n; ++k) mod[k] += r03 * m3[k];
        if (by2)
            for (int k = 0; k < n; ++k) mod[k] += r02 * m2[k];
        if (by1)
            for (int k = 0; k < n; ++k) mod[k] += r01 * m1[k];
        runOperator(o0, by3 || by2 || by1 ? mod : nullptr, n, vc.phase[0], vc.inc[0], vc.incStep[0], 0.f, vc.fb0);
    }

    // The carriers, mixed.
    for (int k = 0; k < n; ++k) out[k] = c[0] * o0[k];
    if (live[1] && c[1] != 0.f)
        for (int k = 0; k < n; ++k) out[k] += c[1] * o1[k];
    if (live[2] && c[2] != 0.f)
        for (int k = 0; k < n; ++k) out[k] += c[2] * o2[k];
    if (live[3] && c[3] != 0.f)
        for (int k = 0; k < n; ++k) out[k] += c[3] * o3[k];

    if (v == scopeVoice_) {
        for (int i = 0; i < n; ++i) scope_[(scopePos_ + (uint32_t)i) & (kScopeRing - 1)] = out[i];
        scopePos_ += (uint32_t)n;
        vc.lockPhase += vc.lockInc * (float)n;
        vc.lockPhase -= (float)(int)vc.lockPhase;
    }
}

void Beacon::publish(LiveState& out) const {
    PolySynth::publish(out);
    out.v[kLiveNotes] = (float)(notes_ & 4095u);
    out.v[kLiveRatio] = kRatioValues[stepOf(value(kRatio), kRatios)] *
                        semitonesToRatio((value(kFine) - 0.5f) * 2.f * kFineCents * 0.01f);
    const int lead = scopeVoice_;
    if (lead < 0 || !voiceActive(lead)) {
        // At rest: what the controls alone give.
        const float depth = value(kDepth);
        out.v[kLiveBright] = clamp(kDepthRad * depth * depth * kBrightScale, 0.f, 1.f);
        out.v[kLiveEnv] = 0.f;
        out.v[kLiveVelocity] = 0.f;
        out.v[kLiveKeyScale] = 1.f;
        for (int i = 0; i < 4; ++i) out.v[kLiveOp0 + i] = 0.f;
        for (float& s : out.scope) s = 0.f;
        return;
    }
    const Voice& vc = voices_[lead];
    const float amp = voiceLevel(lead);
    out.v[kLiveBright] = clamp(vc.bright * kBrightScale, 0.f, 1.f);
    out.v[kLiveEnv] = clamp(vc.envLevel, 0.f, 1.f);
    out.v[kLiveVelocity] = vc.velocity;
    out.v[kLiveKeyScale] = clamp(vc.keyScale, 0.f, 1.f);
    const Algorithm& a = kAlgorithmTable[algo_];
    float levels = 0.f;
    for (int i = 0; i < 4; ++i) levels += std::fabs(vc.level[i]);
    for (int i = 0; i < 4; ++i) {
        const float asMod = a.weight[i] > 0.f ? vc.index[i] * 6.28318530718f * kOpScale : 0.f;
        const float asOut = levels > 0.f ? std::fabs(vc.level[i]) / levels : 0.f;
        out.v[kLiveOp0 + i] = clamp((asMod > asOut ? asMod : asOut) * amp, 0.f, 1.f);
    }

    // The last whole cycle at the note's pitch, read back from the ring and resampled to 128
    // points. A clock at half the pitch keeps time (operators an octave down repeat every
    // second cycle), and always showing the cycle that ends where that clock last crossed 0.5
    // keeps the picture still. A cycle too long for the ring is shown as the ring's newest
    // stretch.
    const float inc = vc.lockInc > 1e-6f ? vc.lockInc : 1e-6f;
    float period = 0.5f / inc;
    float back = (vc.lockPhase >= 0.5f ? vc.lockPhase - 0.5f : vc.lockPhase + 0.5f) / inc;
    const float room = (float)(kScopeRing - 8);
    if (period + back > room) {
        back = 0.f;
        if (period > room) period = room;
    }
    const float start = (float)(scopePos_ & (kScopeRing - 1)) + (float)(2 * kScopeRing) - back - period;
    const float step = period * (1.f / 128.f);
    for (int k = 0; k < 128; ++k) {
        const float pos = start + step * (float)k;
        const int i = (int)pos;
        const float f = pos - (float)i;
        const float s0 = scope_[i & (kScopeRing - 1)], s1 = scope_[(i + 1) & (kScopeRing - 1)];
        out.scope[k] = clamp((s0 + (s1 - s0) * f) * amp, -1.f, 1.f);
    }
}

}  // namespace nr
