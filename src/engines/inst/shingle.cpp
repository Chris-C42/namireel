// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/inst/shingle.h"

#include <cmath>
#include <initializer_list>

#include "dsp/fastmath.h"

namespace nr {

namespace {

constexpr const char* kKitLabels[4] = {"clean", "boxy", "electro", "dusty"};

constexpr PageInfo kShinglePages[1] = {
    {"kit",
     {param("tune", "tune", 0.5f, -12.f, 12.f, "st", ParamCurve::Linear, true),
      param("decay", "decay", 0.5f, 25.f, 400.f, "%", ParamCurve::Exp),
      param("tone", "tone", 0.5f, 0.f, 100.f, "%"),
      param("punch", "punch", 0.5f, 0.f, 100.f, "%")},
     {selector("kit", "kit", 4, 0, kKitLabels),
      param("snap", "snap", 0.5f, 0.f, 100.f, "%"),
      param("spread", "spread", 0.35f, 0.f, 100.f, "%"),
      param("volume", "volume", 0.889f, -48.f, 6.f, "db")}}};

// The pads' names, in note order. Each kit plays the same sixteen drums in its own character,
// so the names do not change with the kit; the host asks with the parameters all the same, so
// a kit with other drums could name its own.
constexpr const char* kPadNames[16] = {"kick",    "snare",   "closed hat", "open hat", "clap",  "low tom",
                                       "high tom", "rim",    "kick 2",     "snare 2",  "cowbell", "shaker",
                                       "conga",   "clave",   "tambourine", "cymbal"};

const char* shinglePadName(int pad, const float*) { return pad >= 0 && pad < 16 ? kPadNames[pad] : nullptr; }

constexpr ModuleInfo kShingleInfo = {"nami.shingle", "Shingle", ModuleKind::Drum, 1, kShinglePages,
                                     "Sixteen drums made of pebbles, wire, and weather.", shinglePadName};

constexpr float kTuneSemitones = 12.f;
constexpr float kRetrigFadeSec = 0.003f;  // a retriggered pad's old sound fades out over this
constexpr float kChokeFadeSec = 0.008f;   // the closed hat cuts the open hat over this
constexpr float kBurstSec = 0.010f;       // each clap burst falls 60 dB in this
constexpr float kClickSec = 0.006f;       // the click's length to -60 dB
constexpr float kEndLevel = 1e-5f;        // a pad whose parts are all below this has finished
// The pads' drive: slope 1 at the origin, flat at +-1 from |x| = 1.5 on. A cubic, so no
// division (sixteen pads can be driven at once).
inline float cubicClip(float x) {
    const float u = clamp(x * (2.f / 3.f), -1.f, 1.f);
    return u * (1.5f - 0.5f * u * u);
}

// Many loud pads at once at +6 dB can add up past full scale. Up to kKnee nothing is done;
// beyond it the excess is soft-clipped into the space up to kHeadroom, which no output
// passes. The curve keeps its slope at the knee, so there is no corner.
constexpr float kKnee = 1.5f, kHeadroom = 3.f;
inline float limitOutput(float x) {
    const float a = std::fabs(x);
    if (a <= kKnee) return x;
    const float y = kKnee + (kHeadroom - kKnee) * softClip((a - kKnee) * (1.f / (kHeadroom - kKnee)));
    return x < 0.f ? -y : y;
}

// Where each pad sits when spread is at the top, -1 (left) .. 1 (right).
constexpr float kPadPan[Shingle::kPads] = {0.f,   -0.08f, 0.35f, 0.45f, -0.22f, -0.5f, 0.3f,  -0.35f,
                                           0.f,   0.1f,   0.5f,  0.6f,  -0.4f,  0.4f,  -0.55f, -0.3f};

// The metal bank: six squares at inharmonic ratios to a base that each kit sets.
constexpr float kMetalRatio[6] = {1.f, 1.4471f, 1.6170f, 1.9265f, 2.5028f, 3.0743f};
constexpr float kMetalBase[4] = {317.f, 268.f, 352.f, 296.f};

inline bool isKick(int pad) { return pad == Shingle::kKick || pad == Shingle::kKick2; }
inline bool isSnare(int pad) { return pad == Shingle::kSnare || pad == Shingle::kSnare2; }
inline bool isTom(int pad) { return pad == Shingle::kLowTom || pad == Shingle::kHighTom || pad == Shingle::kConga; }

void scaleDecays(Shingle::Recipe& r, float k) {
    r.toneDecay *= k;
    r.decayB *= k;
    r.noiseDecay *= k;
    r.metalDecay *= k;
}

}  // namespace

const ModuleInfo& Shingle::moduleInfo() { return kShingleInfo; }
const ModuleInfo& Shingle::info() const { return kShingleInfo; }

Shingle::Recipe Shingle::recipe(Kit kit, int pad) {
    Recipe r;
    switch (pad) {
    case kKick:  // a sine that drops two octaves in a few tens of milliseconds, and a tick
        r.toneHz = 52.f; r.sweep = 3.2f; r.sweepSec = 0.028f; r.toneDecay = 0.65f; r.toneLevel = 1.f;
        r.clickLevel = 0.3f; r.clickHz = 2500.f; r.drive = 0.15f; r.level = 0.81f;
        break;
    case kSnare:  // two membrane modes and band-passed wires
        r.toneHz = 182.f; r.sweep = 1.35f; r.sweepSec = 0.015f; r.toneDecay = 0.16f; r.toneLevel = 0.6f;
        r.ratioB = 1.78f; r.levelB = 0.75f; r.decayB = 0.09f;
        r.noiseLevel = 0.75f; r.noiseMode = 1; r.noiseHz = 4200.f; r.noiseQ = 0.55f; r.noiseDecay = 0.28f;
        r.clickLevel = 0.3f; r.clickHz = 4000.f; r.drive = 0.1f; r.level = 0.67f;
        break;
    case kClosedHat:
        r.metalLevel = 1.f; r.metalHz = 9500.f; r.metalQ = 1.2f; r.metalHp = 6500.f; r.metalDecay = 0.07f;
        r.noiseLevel = 0.35f; r.noiseMode = 2; r.noiseHz = 8000.f; r.noiseQ = 0.7f; r.noiseDecay = 0.05f;
        r.clickLevel = 0.1f; r.clickHz = 7000.f; r.level = 1.55f;
        break;
    case kOpenHat:
        r.metalLevel = 1.f; r.metalHz = 9000.f; r.metalQ = 1.f; r.metalHp = 6000.f; r.metalDecay = 0.6f;
        r.noiseLevel = 0.3f; r.noiseMode = 2; r.noiseHz = 7500.f; r.noiseQ = 0.7f; r.noiseDecay = 0.5f;
        r.level = 1.36f;
        break;
    case kClap:  // three quick bursts of band-passed noise, then a tail
        r.noiseLevel = 1.f; r.noiseMode = 1; r.noiseHz = 1250.f; r.noiseQ = 1.4f; r.noiseDecay = 0.3f;
        r.bursts = 3; r.burstGap = 0.0095f; r.level = 0.93f;
        break;
    case kLowTom:  // the first two modes of a drum head (1 : 1.594)
        r.toneHz = 98.f; r.sweep = 1.45f; r.sweepSec = 0.05f; r.toneDecay = 0.55f; r.toneLevel = 1.f;
        r.ratioB = 1.594f; r.levelB = 0.3f; r.decayB = 0.18f;
        r.noiseLevel = 0.08f; r.noiseMode = 0; r.noiseHz = 1500.f; r.noiseDecay = 0.06f;
        r.clickLevel = 0.2f; r.clickHz = 2000.f; r.level = 0.42f;
        break;
    case kHighTom:
        r.toneHz = 148.f; r.sweep = 1.4f; r.sweepSec = 0.045f; r.toneDecay = 0.45f; r.toneLevel = 1.f;
        r.ratioB = 1.594f; r.levelB = 0.28f; r.decayB = 0.15f;
        r.noiseLevel = 0.08f; r.noiseMode = 0; r.noiseHz = 2000.f; r.noiseDecay = 0.05f;
        r.clickLevel = 0.2f; r.clickHz = 2500.f; r.level = 0.44f;
        break;
    case kRim:  // a high, short wooden ring
        r.toneHz = 1650.f; r.toneDecay = 0.035f; r.toneLevel = 0.6f;
        r.ratioB = 0.31f; r.levelB = 0.8f; r.decayB = 0.05f;
        r.noiseLevel = 0.35f; r.noiseMode = 1; r.noiseHz = 3200.f; r.noiseQ = 1.f; r.noiseDecay = 0.02f;
        r.clickLevel = 0.6f; r.clickHz = 5000.f; r.level = 0.44f;
        break;
    case kKick2:  // a long, low boom
        r.toneHz = 41.f; r.sweep = 2.6f; r.sweepSec = 0.06f; r.toneDecay = 1.3f; r.toneLevel = 1.f;
        r.clickLevel = 0.15f; r.clickHz = 2000.f; r.drive = 0.35f; r.level = 0.94f;
        break;
    case kSnare2:  // tighter and brighter, mostly wires
        r.toneHz = 238.f; r.sweep = 1.5f; r.sweepSec = 0.01f; r.toneDecay = 0.09f; r.toneLevel = 0.5f;
        r.ratioB = 1.62f; r.levelB = 0.6f; r.decayB = 0.05f;
        r.noiseLevel = 0.95f; r.noiseMode = 2; r.noiseHz = 2600.f; r.noiseQ = 0.7f; r.noiseDecay = 0.18f;
        r.clickLevel = 0.45f; r.clickHz = 6000.f; r.level = 0.37f;
        break;
    case kCowbell:  // two squares a fifth-and-a-bit apart through a band-pass
        r.toneHz = 562.f; r.toneDecay = 0.35f; r.toneLevel = 0.35f; r.square = true;
        r.ratioB = 1.505f; r.levelB = 0.9f; r.decayB = 0.3f;
        r.toneBpHz = 2300.f; r.toneBpQ = 1.4f; r.level = 0.69f;
        break;
    case kShaker:  // band-passed noise that swells and falls
        r.noiseLevel = 1.f; r.noiseMode = 1; r.noiseHz = 6800.f; r.noiseQ = 1.1f; r.noiseAttack = 0.016f;
        r.noiseDecay = 0.11f; r.level = 0.24f;
        break;
    case kConga:
        r.toneHz = 205.f; r.sweep = 1.18f; r.sweepSec = 0.02f; r.toneDecay = 0.32f; r.toneLevel = 1.f;
        r.ratioB = 1.68f; r.levelB = 0.25f; r.decayB = 0.08f;
        r.noiseLevel = 0.05f; r.noiseMode = 0; r.noiseHz = 2500.f; r.noiseDecay = 0.03f;
        r.clickLevel = 0.25f; r.clickHz = 2500.f; r.level = 0.39f;
        break;
    case kClave:  // one bright ring
        r.toneHz = 2480.f; r.toneDecay = 0.07f; r.toneLevel = 0.55f;
        r.clickLevel = 0.2f; r.clickHz = 5000.f; r.level = 0.69f;
        break;
    case kTambourine:  // jingles: metal and noise in two quick shakes
        r.metalLevel = 0.8f; r.metalHz = 10500.f; r.metalQ = 1.5f; r.metalHp = 7500.f; r.metalDecay = 0.22f;
        r.noiseLevel = 0.6f; r.noiseMode = 2; r.noiseHz = 9000.f; r.noiseQ = 0.7f; r.noiseDecay = 0.16f;
        r.bursts = 2; r.burstGap = 0.022f; r.level = 1.9f;
        break;
    case kCymbal:
    default:
        r.metalLevel = 1.f; r.metalHz = 6500.f; r.metalQ = 0.7f; r.metalHp = 3800.f; r.metalDecay = 1.6f;
        r.noiseLevel = 0.25f; r.noiseMode = 2; r.noiseHz = 6000.f; r.noiseQ = 0.7f; r.noiseDecay = 1.2f;
        r.clickLevel = 0.15f; r.clickHz = 6000.f; r.level = 0.83f;
        break;
    }
    r.pan = kPadPan[clamp(pad, 0, kPads - 1)];

    switch (kit) {
    case Kit::Clean:
        break;
    case Kit::Boxy:  // short and papery: a cardboard kit in a small room
        scaleDecays(r, 0.6f);
        if (isKick(pad)) {
            r.toneHz *= 1.3f;
            r.sweep = 1.f + (r.sweep - 1.f) * 0.6f;
            r.ratioB = 2.4f;
            r.levelB = 0.35f;
            r.decayB = 0.06f;
        }
        if (isTom(pad)) r.levelB *= 1.6f;
        if (r.noiseMode == 2) {  // hiss becomes a papery band
            r.noiseMode = 1;
            r.noiseLevel *= 0.35f;
        }
        r.noiseHz *= 0.6f;
        r.noiseQ *= 1.6f;
        r.metalHz *= 0.75f;
        r.metalHp *= 0.7f;
        r.clickHz *= 0.5f;
        r.drive += 0.1f;
        break;
    case Kit::Electro:  // deep sweeps, crisp metal, more click
        if (isKick(pad)) {
            r.sweep = 1.f + (r.sweep - 1.f) * 1.7f;
            r.sweepSec *= 1.3f;
            r.toneDecay *= 1.4f;
            r.drive += 0.25f;
        }
        if (isSnare(pad)) {
            r.toneLevel *= 1.3f;
            r.noiseMode = 2;
            r.noiseHz *= 1.3f;
        }
        if (isTom(pad)) {
            r.sweep = 1.f + (r.sweep - 1.f) * 2.f;
            r.toneDecay *= 1.2f;
        }
        r.metalHz *= 1.15f;
        r.metalHp *= 1.2f;
        r.clickLevel *= 1.4f;
        r.clickHz *= 1.5f;
        break;
    case Kit::Dusty:  // dark, short, and pushed: off an old record
        scaleDecays(r, 0.8f);
        r.outLpHz = 5200.f;
        r.drive += 0.4f;
        r.noiseHz *= 0.7f;
        r.metalHz *= 0.7f;
        r.metalHp *= 0.75f;
        r.clickLevel *= 0.6f;
        r.level *= 1.15f;
        break;
    }
    return r;
}

Shingle::Shingle() {
    for (int i = 0; i < kParamsPerModule; ++i) {
        const ParamInfo* p = paramAt(kShingleInfo, i);
        target_[i] = smooth_[i] = p ? p->def : 0.f;
    }
    for (int i = 0; i < kPeriod; ++i) metal_[i] = 0.f;
    prepare(kSampleRate);
}

void Shingle::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 1000.0 ? (float)sampleRate : (float)kSampleRate;
    const float ticks = sampleRate_ / (float)kPeriod;
    paramCoef_ = inst::followCoef(0.015f, ticks);
    bendCoef_ = inst::followCoef(0.003f, ticks);
    volumeValue_ = -1.f;
    reset();
}

void Shingle::reset() {
    for (int p = 0; p < kPads; ++p) {
        main_[p] = Voice();
        tail_[p] = Voice();
        hits_[p] = 0;
    }
    for (float& ph : metalPhase_) ph = 0.f;
    active_ = metalRun_ = false;
    lpL_ = lpR_ = 0.f;
    for (float& s : scope_) s = 0.f;
    scopePos_ = 0;
    frame_ = 0;
    peak_ = 0.f;
    untilTick_ = 0;
    lastNote_ = kFirstNote;
    moving_ = true;
    snapControls();
}

void Shingle::setParam(int index, float value) {
    if (index < 0 || index >= kParamsPerModule) return;
    if (!(value >= 0.f)) value = 0.f;  // also catches NaN
    if (value > 1.f) value = 1.f;
    target_[index] = value;
    if (index == kKit) smooth_[index] = value;  // stepped: at once (for the next hit)
    moving_ = true;
}

void Shingle::setPitchBend(float semitones) {
    if (!(semitones == semitones)) return;
    bendTarget_ = clamp(semitones, -48.f, 48.f);
    moving_ = true;
}

void Shingle::setMod(float amount) {
    if (!(amount == amount)) return;
    modTarget_ = clamp(amount, 0.f, 1.f);
    moving_ = true;
}

void Shingle::setTranspose(float semitones) {
    if (!(semitones == semitones)) return;
    transposeTarget_ = clamp(semitones, -60.f, 60.f);
    moving_ = true;
}

bool Shingle::anyActive() const {
    for (int p = 0; p < kPads; ++p)
        if (main_[p].on || tail_[p].on) return true;
    return false;
}

void Shingle::snapControls() {
    if (!moving_) return;
    for (int i = 0; i < kParamsPerModule; ++i) smooth_[i] = target_[i];
    bend_ = bendTarget_;
    transpose_ = transposeTarget_;
    mod_ = modTarget_;
    moving_ = false;
    updateShared(true);
}

void Shingle::updateShared(bool snap) {
    pitchRatio_ = semitonesToRatio(2.f * kTuneSemitones * (smooth_[kTune] - 0.5f) + bend_ + transpose_);
    decayScale_ = expMap(0.25f, 4.f, smooth_[kDecay]);
    // Tone, and the performance modulation, which brightens.
    toneScale_ = fastExp2(2.5f * (smooth_[kTone] - 0.5f) + mod_);
    punch_ = smooth_[kPunch];
    snap_ = smooth_[kSnap];
    spread_ = smooth_[kSpread];
    kit_ = Kit(stepOf(target_[kKit], 4));
    // The kit's low-pass on the mix (only the dusty kit has one), following tone and pitch.
    const float lpHz = recipe(kit_, kKick).outLpHz;
    if (lpHz > 0.f) mixLp_.set(lpHz * toneScale_ * pitchRatio_, sampleRate_);
    else mixLp_.a = 1.f;
    const float vol = smooth_[kVolume];
    if (snap || vol != volumeValue_) {
        volumeValue_ = vol;
        const ParamInfo& p = kShinglePages[0].alt[3];
        const float fade = vol < 0.04f ? vol * 25.f : 1.f;
        const float gain = dbToGain(lerp(p.lo, p.hi, vol)) * fade;
        if (snap) volume_.snap(gain);
        else volume_.setTarget(gain, kPeriod);
    }
    dirty_ = true;
}

void Shingle::controlTick() {
    active_ = anyActive();
    metalRun_ = false;
    if (!active_) {
        snapControls();
        return;
    }
    if (moving_) {
        bool moving = false;
        for (int i = 0; i < kParamsPerModule; ++i) {
            if (i == kKit) continue;
            const float d = target_[i] - smooth_[i];
            if (std::fabs(d) < 1e-5f) smooth_[i] = target_[i];
            else smooth_[i] += d * paramCoef_;
            moving = moving || smooth_[i] != target_[i];
        }
        auto follow = [&](float& v, float t, float c) {
            const float d = t - v;
            if (std::fabs(d) < 1e-5f) v = t;
            else v += d * c;
            moving = moving || v != t;
        };
        follow(bend_, bendTarget_, bendCoef_);
        follow(transpose_, transposeTarget_, bendCoef_);
        follow(mod_, modTarget_, paramCoef_);
        moving_ = moving;
        updateShared(false);
    }
    for (int p = 0; p < kPads; ++p) {
        for (Voice* vc : {&main_[p], &tail_[p]}) {
            if (!vc->on) continue;
            if (dirty_) setCoefficients(*vc, p);
            // Finished when every part has died away (and no swell or burst is still to come).
            if (vc->attackLeft <= 0 && vc->burstsLeft <= 0 && envelopeOf(*vc) < kEndLevel) vc->on = false;
            if (vc->on && vc->gainM > 0.f) metalRun_ = true;
        }
    }
    dirty_ = false;
}

float Shingle::envelopeOf(const Voice& vc) const {
    float e = 0.f;
    if (vc.gainA > 0.f && vc.envA > e) e = vc.envA;
    if (vc.gainB > 0.f && vc.envB > e) e = vc.envB;
    if (vc.gainN > 0.f && vc.envN > e) e = vc.envN;
    if (vc.gainM > 0.f && vc.envM > e) e = vc.envM;
    return e * vc.light * vc.fade;
}

void Shingle::setCoefficients(Voice& vc, int pad) {
    const float sr = sampleRate_;
    const float nyq = 0.45f * sr;
    const Recipe& r = vc.r;
    const float fr = pitchRatio_;
    const float ds = decayScale_;
    const float bright = toneScale_ * vc.bright;

    if (r.toneLevel > 0.f) {
        vc.incA = clamp(r.toneHz * fr / sr, 0.f, 0.45f);
        vc.kA = inst::decay60(r.toneDecay * ds, sr);
        vc.kB = inst::decay60(r.decayB * ds, sr);
        vc.sweepCoef = inst::fastExpE(-1.f / (r.sweepSec * sr));
        vc.sweepDepth = (r.sweep - 1.f) * lerp(0.35f, 1.65f, punch_);
        vc.gainA = r.toneLevel;
        vc.gainB = r.toneLevel * r.levelB;
        if (r.toneBpHz > 0.f) vc.toneBpC.set(clamp(r.toneBpHz * fr, 20.f, nyq), r.toneBpQ, sr);
    } else {
        vc.gainA = vc.gainB = 0.f;
    }
    if (r.noiseLevel > 0.f) {
        const float hz = clamp(r.noiseHz * fr * bright, 20.f, nyq);
        if (r.noiseMode == 1) vc.noiseBand.set(hz, r.noiseQ, sr);
        else vc.noisePole.set(hz, sr);
        vc.kN = inst::decay60(r.noiseDecay * ds, sr);
        vc.kBurst = inst::decay60(kBurstSec, sr);
        vc.gainN = r.noiseLevel * lerp(0.15f, 1.85f, snap_);
    } else {
        vc.gainN = 0.f;
    }
    if (r.metalLevel > 0.f) {
        vc.metalC.set(clamp(r.metalHz * fr * bright, 20.f, nyq), r.metalQ, sr);
        vc.metalHpC.set(clamp(r.metalHp * fr * bright, 20.f, nyq), sr);
        vc.kM = inst::decay60(r.metalDecay * ds, sr);
        vc.gainM = r.metalLevel;
    } else {
        vc.gainM = 0.f;
    }
    if (r.clickLevel > 0.f) {
        vc.clickC.set(clamp(r.clickHz * bright, 20.f, nyq), sr);
        vc.kC = inst::decay60(kClickSec, sr);
        vc.gainC = r.clickLevel * lerp(0.3f, 1.7f, punch_) * lerp(0.4f, 1.6f, snap_) * (0.4f + 0.6f * vc.vel);
    } else {
        vc.gainC = 0.f;
    }
    float drive = r.drive + 0.5f * (punch_ - 0.5f);
    if (drive < 0.f) drive = 0.f;
    vc.driveIn = 1.f + 4.f * drive;
    vc.driveOut = drive > 0.f ? 1.f / std::sqrt(vc.driveIn) : 1.f;

    const float pan = r.pan * spread_;
    const float angle = (pan + 1.f) * 0.125f;  // turns, 0..0.25
    vc.panL = 1.41421356f * fastSin01(0.25f - angle);
    vc.panR = 1.41421356f * fastSin01(angle);
    (void)pad;
}

void Shingle::startVoice(Voice& vc, int pad, float velocity) {
    vc = Voice();
    vc.on = true;
    vc.r = recipe(Kit(stepOf(target_[kKit], 4)), pad);
    vc.vel = velocity;
    vc.light = velocity * (0.35f + 0.65f * velocity);
    vc.velGain = vc.light * vc.r.level;
    vc.bright = fastExp2(1.5f * (velocity - 0.8f));
    vc.noise.seed(0x3c6ef372u + 0x2545f491u * (uint32_t)(pad + 1) + 0x7a3d5e1bu * hits_[pad]);
    vc.clickNoise.seed(0x1b873593u + 0x3b1f9c27u * (uint32_t)(pad + 1) + 0x6c8e9cf5u * hits_[pad]);
    vc.clickLeft = (int)(kClickSec * sampleRate_);
    vc.sweepEnv = 1.f;
    vc.envA = vc.envB = 1.f;
    if (vc.r.noiseAttack > 0.f) {
        vc.attackLeft = (int)(vc.r.noiseAttack * sampleRate_);
        if (vc.attackLeft < 1) vc.attackLeft = 1;
        vc.attackStep = 1.f / (float)vc.attackLeft;
        vc.envN = 0.f;
    } else {
        vc.envN = 1.f;
    }
    vc.burstsLeft = vc.r.bursts;
    vc.burstGap = (int)(vc.r.burstGap * sampleRate_);
    vc.burstTimer = vc.burstGap;
    vc.envM = 1.f;
    vc.envC = 1.f;
    setCoefficients(vc, pad);
}

void Shingle::noteOn(int note, float velocity) {
    if (note < kFirstNote || note >= kFirstNote + kPads) return;  // not a pad
    if (!(velocity > 0.f)) return;                                  // a note-off: drums play out
    if (velocity > 1.f) velocity = 1.f;
    // Breaking a silence: nothing has been kept up to date while it lasted.
    if (!anyActive()) snapControls();
    const int pad = note - kFirstNote;
    lastNote_ = (uint8_t)note;
    Voice& m = main_[pad];
    if (m.on) {
        tail_[pad] = m;
        tail_[pad].fadeStep = -1.f / (kRetrigFadeSec * sampleRate_);
    }
    ++hits_[pad];
    startVoice(m, pad, velocity);
    if (pad == kClosedHat && main_[kOpenHat].on) {
        tail_[kOpenHat] = main_[kOpenHat];
        tail_[kOpenHat].fadeStep = -1.f / (kChokeFadeSec * sampleRate_);
        main_[kOpenHat].on = false;
    }
    active_ = true;
    if (m.gainM > 0.f) metalRun_ = true;
}

void Shingle::runMetal(int n) {
    float inc[6];
    const float base = kMetalBase[(int)kit_] * pitchRatio_ / sampleRate_;
    for (int k = 0; k < 6; ++k) inc[k] = clamp(base * kMetalRatio[k], 0.f, 0.45f);
    float p0 = metalPhase_[0], p1 = metalPhase_[1], p2 = metalPhase_[2], p3 = metalPhase_[3], p4 = metalPhase_[4],
          p5 = metalPhase_[5];
    for (int i = 0; i < n; ++i) {
        float s = (p0 < 0.5f ? 1.f : -1.f) + (p1 < 0.5f ? 1.f : -1.f) + (p2 < 0.5f ? 1.f : -1.f) +
                  (p3 < 0.5f ? 1.f : -1.f) + (p4 < 0.5f ? 1.f : -1.f) + (p5 < 0.5f ? 1.f : -1.f);
        metal_[i] = s * (1.f / 6.f);
        p0 += inc[0]; if (p0 >= 1.f) p0 -= 1.f;
        p1 += inc[1]; if (p1 >= 1.f) p1 -= 1.f;
        p2 += inc[2]; if (p2 >= 1.f) p2 -= 1.f;
        p3 += inc[3]; if (p3 >= 1.f) p3 -= 1.f;
        p4 += inc[4]; if (p4 >= 1.f) p4 -= 1.f;
        p5 += inc[5]; if (p5 >= 1.f) p5 -= 1.f;
    }
    metalPhase_[0] = p0;
    metalPhase_[1] = p1;
    metalPhase_[2] = p2;
    metalPhase_[3] = p3;
    metalPhase_[4] = p4;
    metalPhase_[5] = p5;
}

void Shingle::runVoice(Voice& vc, float* out, int n) {
    float buf[kPeriod];
    for (int i = 0; i < n; ++i) buf[i] = 0.f;
    const Recipe& r = vc.r;

    // Tone: one or two partials under a falling pitch.
    if (vc.gainA > 0.f) {
        float ph = vc.phA, phB = vc.phB, sw = vc.sweepEnv, eA = vc.envA, eB = vc.envB;
        const float inc0 = vc.incA, depth = vc.sweepDepth, ks = vc.sweepCoef, kA = vc.kA, kB = vc.kB;
        const float gA = vc.gainA, gB = vc.gainB, ratio = r.ratioB;
        if (!r.square) {
            for (int i = 0; i < n; ++i) {
                float inc = inc0 * (1.f + depth * sw);
                if (inc > 0.45f) inc = 0.45f;
                float x = gA * eA * fastSin01(ph);
                ph += inc;
                if (ph >= 1.f) ph -= 1.f;
                if (gB > 0.f) {
                    x += gB * eB * fastSin01(phB);
                    float ib = inc * ratio;
                    if (ib > 0.45f) ib = 0.45f;
                    phB += ib;
                    if (phB >= 1.f) phB -= 1.f;
                }
                sw *= ks;
                eA *= kA;
                eB *= kB;
                buf[i] = x;
            }
        } else {
            for (int i = 0; i < n; ++i) {
                float inc = inc0 * (1.f + depth * sw);
                if (inc > 0.45f) inc = 0.45f;
                float ib = inc * ratio;
                if (ib > 0.45f) ib = 0.45f;
                float x = gA * eA * blepPulse(ph, inc, 0.5f);
                if (gB > 0.f) x += gB * eB * blepPulse(phB, ib, 0.5f);
                ph += inc;
                if (ph >= 1.f) ph -= 1.f;
                phB += ib;
                if (phB >= 1.f) phB -= 1.f;
                sw *= ks;
                eA *= kA;
                eB *= kB;
                buf[i] = x;
            }
        }
        if (r.toneBpHz > 0.f) {
            const inst::BandCoef c = vc.toneBpC;
            inst::BandState f = vc.toneBp;
            for (int i = 0; i < n; ++i) buf[i] = f.run(c, buf[i]);
            vc.toneBp = f;
        }
        vc.phA = ph;
        vc.phB = phB;
        vc.sweepEnv = sw;
        vc.envA = eA;
        vc.envB = eB;
    }

    // Noise, with its swell or bursts: the envelope first, then the filtered noise under it.
    if (vc.gainN > 0.f) {
        float env[kPeriod];
        float e = vc.envN;
        int attackLeft = vc.attackLeft, burstsLeft = vc.burstsLeft, burstTimer = vc.burstTimer;
        const float kN = vc.kN, kBurst = vc.kBurst, attackStep = vc.attackStep;
        const int burstGap = vc.burstGap;
        for (int i = 0; i < n; ++i) {
            if (attackLeft > 0) {
                e += attackStep;
                if (--attackLeft == 0) e = 1.f;
            } else if (burstsLeft > 0) {
                e *= kBurst;
                if (--burstTimer <= 0) {
                    e = 1.f;
                    --burstsLeft;
                    burstTimer = burstGap;
                }
            } else {
                e *= kN;
            }
            env[i] = e;
        }
        vc.envN = e;
        vc.attackLeft = attackLeft;
        vc.burstsLeft = burstsLeft;
        vc.burstTimer = burstTimer;

        Noise noise = vc.noise;
        const float g = vc.gainN;
        if (r.noiseMode == 1) {
            inst::BandState f = vc.noiseBandF;
            const inst::BandCoef c = vc.noiseBand;
            for (int i = 0; i < n; ++i) buf[i] += 1.5f * g * env[i] * f.run(c, noise.next());
            vc.noiseBandF = f;
        } else if (r.noiseMode == 0) {
            inst::LowPass2 f = vc.noiseLp;
            const inst::OnePoleCoef c = vc.noisePole;
            for (int i = 0; i < n; ++i) buf[i] += g * env[i] * f.run(c, noise.next());
            vc.noiseLp = f;
        } else {
            inst::HighPass2 f = vc.noiseHp;
            const inst::OnePoleCoef c = vc.noisePole;
            for (int i = 0; i < n; ++i) buf[i] += g * env[i] * f.run(c, noise.next());
            vc.noiseHp = f;
        }
        vc.noise = noise;
    }

    // Metal from the shared bank.
    if (vc.gainM > 0.f) {
        inst::BandState f = vc.metalF;
        inst::HighPass2 h = vc.metalHpF;
        const inst::BandCoef c = vc.metalC;
        const inst::OnePoleCoef hc = vc.metalHpC;
        float e = vc.envM;
        const float g = vc.gainM * 2.f, k = vc.kM;
        for (int i = 0; i < n; ++i) {
            buf[i] += g * e * h.run(hc, f.run(c, metal_[i]));
            e *= k;
        }
        vc.metalF = f;
        vc.metalHpF = h;
        vc.envM = e;
    }

    // Click: a few milliseconds of high-passed noise, for a fixed number of samples.
    if (vc.clickLeft > 0) {
        Noise noise = vc.clickNoise;
        inst::HighPass2 f = vc.clickF;
        const inst::OnePoleCoef c = vc.clickC;
        float e = vc.envC;
        const float g = vc.gainC, k = vc.kC;
        const int m = n < vc.clickLeft ? n : vc.clickLeft;
        for (int i = 0; i < m; ++i) {
            buf[i] += g * e * f.run(c, noise.next());
            e *= k;
        }
        vc.clickLeft -= m;
        vc.clickNoise = noise;
        vc.clickF = f;
        vc.envC = e;
    }

    // Drive, level, and a tail's fade. (The dusty kit's low-pass is on the mix: see render().)
    const bool drive = vc.driveOut != 1.f;
    const float dIn = vc.driveIn, dOut = vc.driveOut, level = vc.velGain;
    float fade = vc.fade;
    const float fadeStep = vc.fadeStep;
    for (int i = 0; i < n; ++i) {
        float x = buf[i];
        if (drive) x = cubicClip(x * dIn) * dOut;
        if (fadeStep != 0.f) {
            fade += fadeStep;
            if (fade < 0.f) fade = 0.f;
        }
        out[i] = x * level * fade;
    }
    vc.fade = fade;
    if (fadeStep != 0.f && fade <= 0.f) vc.on = false;
}

void Shingle::render(float* left, float* right, int frames, const HostClock&) {
    float peak = 0.f;
    int pos = 0;
    while (pos < frames) {
        if (untilTick_ <= 0) {
            controlTick();
            untilTick_ = kPeriod;
        }
        const int n = frames - pos < untilTick_ ? frames - pos : untilTick_;
        float mixL[kPeriod], mixR[kPeriod];
        for (int i = 0; i < n; ++i) mixL[i] = mixR[i] = 0.f;

        if (active_) {
            if (metalRun_) runMetal(n);
            float buf[kPeriod];
            for (int p = 0; p < kPads; ++p) {
                for (Voice* vc : {&main_[p], &tail_[p]}) {
                    if (!vc->on) continue;
                    runVoice(*vc, buf, n);
                    const float pl = vc->panL, pr = vc->panR;
                    for (int i = 0; i < n; ++i) {
                        mixL[i] += buf[i] * pl;
                        mixR[i] += buf[i] * pr;
                    }
                }
            }
            // The dusty kit's low-pass, on the whole mix. In other kits it steps aside, but
            // its state keeps following the mix so switching kits does not jump.
            if (mixLp_.a < 1.f) {
                for (int i = 0; i < n; ++i) {
                    lpL_ += mixLp_.a * (mixL[i] - lpL_);
                    lpR_ += mixLp_.a * (mixR[i] - lpR_);
                    mixL[i] = lpL_;
                    mixR[i] = lpR_;
                }
            } else if (n > 0) {
                lpL_ = mixL[n - 1];
                lpR_ = mixR[n - 1];
            }
            for (int i = 0; i < n; ++i) {
                const float g = volume_.next();
                mixL[i] = limitOutput(mixL[i] * g);
                mixR[i] = limitOutput(mixR[i] * g);
            }
        } else {
            lpL_ = lpR_ = 0.f;
        }

        for (int i = 0; i < n; ++i) {
            const float l = mixL[i], r = mixR[i];
            left[pos + i] = l;
            right[pos + i] = r;
            const float al = std::fabs(l), ar = std::fabs(r);
            if (al > peak) peak = al;
            if (ar > peak) peak = ar;
            if ((frame_ & 7u) == 0u) scope_[(scopePos_++) & 127u] = clamp(0.5f * (l + r), -1.f, 1.f);
            ++frame_;
        }
        pos += n;
        untilTick_ -= n;
    }
    peak_ = peak;
}

void Shingle::publish(LiveState& out) const {
    int sounding = 0;
    for (int p = 0; p < kPads; ++p) {
        if (main_[p].on) ++sounding;
        float e = main_[p].on ? envelopeOf(main_[p]) : 0.f;
        if (tail_[p].on) {
            const float t = envelopeOf(tail_[p]);
            if (t > e) e = t;
        }
        out.v[p] = clamp(e, 0.f, 1.f);
    }
    for (int k = 0; k < 128; ++k) out.scope[k] = scope_[(scopePos_ + (uint32_t)k) & 127u];
    out.level = peak_ < 1.f ? peak_ : 1.f;
    out.voices = (uint8_t)sounding;
    out.lastNote = lastNote_;
}

}  // namespace nr
