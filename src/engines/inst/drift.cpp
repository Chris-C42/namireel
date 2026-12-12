// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/inst/drift.h"

#include <cmath>
#include <cstring>

#include "dsp/delay.h"
#include "dsp/fastmath.h"

namespace nr {

namespace {

constexpr const char* kTuneLabels[49] = {
    "-24 st", "-23 st", "-22 st", "-21 st", "-20 st", "-19 st", "-18 st", "-17 st", "-16 st", "-15 st",
    "-14 st", "-13 st", "-12 st", "-11 st", "-10 st", "-9 st",  "-8 st",  "-7 st",  "-6 st",  "-5 st",
    "-4 st",  "-3 st",  "-2 st",  "-1 st",  "0 st",   "+1 st",  "+2 st",  "+3 st",  "+4 st",  "+5 st",
    "+6 st",  "+7 st",  "+8 st",  "+9 st",  "+10 st", "+11 st", "+12 st", "+13 st", "+14 st", "+15 st",
    "+16 st", "+17 st", "+18 st", "+19 st", "+20 st", "+21 st", "+22 st", "+23 st", "+24 st"};
constexpr const char* kLoopLabels[3] = {"off", "forward", "back & forth"};
constexpr const char* kReverseLabels[2] = {"off", "on"};
constexpr const char* kLetGoLabels[2] = {"loop", "play out"};
constexpr const char* kBitsLabels[9] = {"off", "12", "10", "8", "6", "5", "4", "3", "2"};
constexpr int kBitsSteps[9] = {0, 12, 10, 8, 6, 5, 4, 3, 2};

constexpr PageInfo kDriftPages[3] = {
    {"engine",
     {selector("sample", "sample", Drift::kSlots, 0),
      param("start", "start", 0.f, 0.f, 100.f, "%"),
      param("length", "length", 1.f, 0.f, 100.f, "%"),
      param("tone", "tone", 0.9f, 150.f, 20000.f, "hz", ParamCurve::Exp)},
     {selector("tune", "tune", 49, 24, kTuneLabels),
      selector("loop", "loop", 3, 0, kLoopLabels),
      selector("reverse", "reverse", 2, 0, kReverseLabels),
      param("fade", "fade", 0.1f, 0.f, 100.f, "%")}},
    kAmpPage,
    // Wave 6. Every default is 0, which is what a sound saved before this page holds there, so
    // it plays exactly as it did.
    {"sample",
     {param("loopfrom", "loop from", 0.f, 0.f, 100.f, "%"), selector("letgo", "let go", 2, 0, kLetGoLabels),
      param("rate", "rate", 0.f, 48000.f, 1000.f, "hz", ParamCurve::Exp), selector("bits", "bits", 9, 0, kBitsLabels)},
     {kNoParam, kNoParam, kNoParam, kNoParam}}};

constexpr ModuleInfo kDriftInfo = {"nami.drift", "Drift", ModuleKind::Synth, 3, kDriftPages,
                                   "Plays whatever washed up, at any pitch."};
constexpr double kMinLoop = 64.0;         // shortest loop, frames

constexpr float kJumpSec = 0.0025f;       // crossfade when a sounding voice starts again
constexpr float kEdgeSec = 0.002f;        // shortest fade at the end of a one-shot or a loop
constexpr float kEdgeSmoothSec = 0.0005f; // the edge gain follower
constexpr float kMaxInc = 32.f;           // fastest read, sample frames per output frame
constexpr float kMinInc = 1.f / 4096.f;
constexpr double kMinStretch = 64.0;      // shortest played stretch, frames
constexpr float kEndGain = 1e-5f;         // a one-shot past its end stops once its edge is this quiet

constexpr int kOff = (int)Drift::LoopMode::Off;
constexpr int kForward = (int)Drift::LoopMode::Forward;
constexpr int kBackForth = (int)Drift::LoopMode::BackForth;

// The floor of a position (also for negative positions) and the fraction above it.
inline int floorPos(double pos, float& frac) {
    int i = (int)pos;
    if ((double)i > pos) --i;
    frac = (float)(pos - (double)i);
    return i;
}

// One frame of a sample at a fractional position, Hermite interpolated; silence outside it.
inline float readMono(const SampleData& s, double pos) {
    const int frames = s.frameCount();
    float t;
    const int i = floorPos(pos, t);
    const float* d = s.frames.data();
    if (i >= 1 && i + 2 < frames) return hermite4(d[i - 1], d[i], d[i + 1], d[i + 2], t);
    float y[4];
    for (int k = 0; k < 4; ++k) {
        const int j = i - 1 + k;
        y[k] = j >= 0 && j < frames ? d[j] : 0.f;
    }
    return hermite4(y[0], y[1], y[2], y[3], t);
}

inline void readFrame(const SampleData& s, double pos, float& left, float& right) {
    if (s.channels == 1) {
        left = right = readMono(s, pos);
        return;
    }
    const int frames = s.frameCount();
    float t;
    const int i = floorPos(pos, t);
    const float* d = s.frames.data();
    float l[4], r[4];
    for (int k = 0; k < 4; ++k) {
        const int j = i - 1 + k;
        const bool in = j >= 0 && j < frames;
        l[k] = in ? d[2 * j] : 0.f;
        r[k] = in ? d[2 * j + 1] : 0.f;
    }
    left = hermite4(l[0], l[1], l[2], l[3], t);
    right = hermite4(r[0], r[1], r[2], r[3], t);
}

// The played stretch the controls pick on a sample of `frames` frames at `rate`.
void stretchOf(double frames, int rate, float startValue, float lengthValue, double& start, double& end) {
    double minStretch = kMinStretch > 0.002 * rate ? kMinStretch : 0.002 * rate;
    if (minStretch > frames) minStretch = frames;
    start = (double)startValue * frames;
    if (start > frames - minStretch) start = frames - minStretch;
    if (start < 0.0) start = 0.0;
    double len = (double)lengthValue * (frames - start);
    if (len < minStretch) len = minStretch;
    if (start + len > frames) len = frames - start;
    end = start + len;
}

}  // namespace

const ModuleInfo& Drift::moduleInfo() { return kDriftInfo; }

DriftData::DriftData() : ModuleData(kDriftInfo.id) {}

void Drift::setData(const ModuleData* data) {
    if (data && data->module && std::strcmp(data->module, kDriftInfo.id) == 0) {
        const DriftData* d = static_cast<const DriftData*>(data);
        pinned_ = d->sample;
        pinnedSlot_ = d->slot;
    } else {
        pinned_ = nullptr;
        pinnedSlot_ = -1;
    }
}

Drift::Drift() : PolySynth(kDriftInfo) {
    for (int i = 0; i < kBlock; ++i) {
        side_[i] = 0.f;
        covered_[i] = false;
    }
    prepare(kSampleRate);
}

void Drift::onPrepare() {
    // Take references to the library's samples now, off the audio thread.
    // The slots are the loose samples (a kit folder's never fill one), which at start-up are the
    // library's first: slot k is sample k for them, as it always was.
    const SampleLibrary& lib = sampleLibrary();
    for (int k = 0; k < kSlots; ++k) slots_[k] = lib.at(lib.looseAt(k));
    const float sr = sampleRate();
    edgeCoef_ = inst::followCoef(kEdgeSmoothSec, sr);
    toneValue_ = -1.f;
    // The mirror of PolySynth's shared state: the same expressions it uses.
    shapeA_ = shapeD_ = shapeS_ = shapeR_ = -1.f;
    volValue_ = -1.f;
    const float steps = 0.002f * sr;
    gainCoef_ = steps > 0.01f ? 1.f - std::exp(-1.f / steps) : 1.f;
}

void Drift::onReset() {
    for (Voice& vc : voices_) vc = Voice();
    volume_.snap(0.f);
    callStart_ = framesDone_ = 0;
    peak_ = 0.f;
    pendingGain_ = 0.f;
}

void Drift::noteOn(int note, float velocity) {
    // The gain PolySynth will give the voice, worked out the same way, for the side mirror.
    if (velocity > 0.f) {
        const float vel = velocity > 1.f ? 1.f : velocity;
        const float sens = value(kAmpVelocity);
        pendingGain_ = voiceGain_ * ((1.f - sens) + sens * vel * vel);
    }
    PolySynth::noteOn(note, velocity);
}

// The selectors. Stepped values change at once in setParam(), so a note that arrives between
// control ticks reads them here afresh rather than using the last tick's.
void Drift::readSelectors() {
    slot_ = stepOf(value(kSample), kSlots);
    loop_ = LoopMode(stepOf(value(kLoop), 3));
    reverse_ = stepOf(value(kReverse), 2) == 1;
    tuneRatio_ = semitonesToRatio((float)(stepOf(value(kTune), 49) - 24));
    playOut_ = stepOf(value(kLetGo), 2) == 1;
    const int bits = kBitsSteps[stepOf(value(kBits), 9)];
    quant_ = bits > 0 ? std::ldexp(1.f, 1 - bits) : 0.f;
}

void Drift::onControl(const HostClock&) {
    readSelectors();
    {
        const float r = value(kRate);
        holdInc_ = r <= 0.0005f ? 0.f : expMap(48000.f, 1000.f, r) / 48000.f;
    }
    if (value(kTone) != toneValue_) {
        toneValue_ = value(kTone);
        const ParamInfo& p = kDriftPages[0].main[3];
        // At the very top the filter steps aside altogether.
        if (toneValue_ >= 0.999f) tone_.a = 1.f;
        else tone_.set(expMap(p.lo, p.hi, toneValue_), sampleRate());
    }

    // Mirror PolySynth::updateShared(): the amp envelope's shape and the volume ramp.
    const float a = value(kAmpAttack), d = value(kAmpDecay), s = value(kAmpSustain), r = value(kAmpRelease);
    const ParamInfo* amp = kAmpPage.main;
    if (a != shapeA_ || d != shapeD_ || r != shapeR_) {
        shapeA_ = a;
        shapeD_ = d;
        shapeR_ = r;
        shapeS_ = s;
        ampShape_.set(expMap(amp[0].lo, amp[0].hi, a) * 0.001f, expMap(amp[1].lo, amp[1].hi, d) * 0.001f, s,
                      expMap(amp[3].lo, amp[3].hi, r) * 0.001f, sampleRate());
    } else if (s != shapeS_) {
        shapeS_ = s;
        ampShape_.setSustain(s);
    }
    // PolySynth snaps the volume when a note breaks a silence, which is exactly when this
    // runs with no voice sounding yet. Otherwise this is a tick inside render(): first step
    // the mirror's ramp over the frames rendered since the last tick, as PolySynth has.
    const bool snap = leadVoice() < 0;
    if (!snap && inRender_) {
        uint32_t now = callStart_;
        for (const Voice& vc : voices_)
            if (vc.frame - callStart_ <= (uint32_t)kBlock && vc.frame > now) now = vc.frame;
        catchUpVolume(now);
    }
    const float vol = value(kAmpVolume);
    if (snap || vol != volValue_) {
        volValue_ = vol;
        const ParamInfo& volInfo = kAmpPage.alt[3];
        const float fade = vol < 0.04f ? vol * 25.f : 1.f;
        const float gain = dbToGain(lerp(volInfo.lo, volInfo.hi, vol)) * fade;
        if (snap) volume_.snap(gain);
        else volume_.setTarget(gain, kControlPeriod);
    }
}

// The played stretch, the fades, and the read speed for a voice's current sample.
void Drift::place(Voice& vc, const VoicePitch& pitch, bool ramp) {
    const SampleData* smp = vc.head[0].smp;
    if (!smp) return;
    const float sr = sampleRate();
    float inc = (float)smp->sampleRate / sr * semitonesToRatio(pitch.note - 60.f) * tuneRatio_;
    inc = clamp(inc, kMinInc, kMaxInc);
    if (ramp) {
        vc.incStep = (inc - vc.inc) * (1.f / (float)kControlPeriod);
    } else {
        vc.inc = inc;
        vc.incStep = 0.f;
    }

    stretchOf((double)smp->frameCount(), smp->sampleRate, value(kStart), value(kLength), vc.start, vc.end);
    // The loop inside the stretch: all of it, or from `loop from` on (from the end, in reverse).
    vc.loopLo = vc.start;
    vc.loopHi = vc.end;
    const float from = value(kLoopFrom);
    if (from > 0.f) {
        double into = (double)from * (vc.end - vc.start);
        const double most = vc.end - vc.start - kMinLoop;
        if (into > most) into = most > 0.0 ? most : 0.0;
        if (reverse_) vc.loopHi = vc.end - into;
        else vc.loopLo = vc.start + into;
    }
    const float half = (float)(0.5 * (vc.end - vc.start));
    const float fade = value(kFade) * half;
    float shortest = kEdgeSec * sr * inc;
    if (shortest > half) shortest = half;
    vc.xfade = fade > shortest ? fade : shortest;
    if (vc.xfade < 1.f) vc.xfade = 1.f;
    if (vc.loopHi - vc.loopLo < vc.end - vc.start) {
        // A loop shorter than the stretch: its crossfade fits inside it.
        const float halfLoop = (float)(0.5 * (vc.loopHi - vc.loopLo));
        if (vc.xfade > halfLoop) vc.xfade = halfLoop > 1.f ? halfLoop : 1.f;
    }
    vc.fadeOut = vc.xfade;
    vc.fadeIn = fade;
}

// Moves the main head to `pos`, handing what it was playing to the fading head, with a
// crossfade over `frames` output frames.
void Drift::jump(Voice& vc, double pos, int dir, float frames) {
    Head& a = vc.head[0];
    Head& b = vc.head[1];
    int nf = (int)frames;
    if (nf < 1) nf = 1;
    if (a.on) {  // (if the main head had already stopped, a fade in progress carries on)
        b = a;
        b.xfLeft = nf;
        b.xfStep = -b.xf / (float)nf;
    }
    a.pos = pos;
    a.dir = dir;
    a.xf = 0.f;
    a.xfStep = 1.f / (float)nf;
    a.xfLeft = nf;
    a.on = true;
    a.ended = false;
}

void Drift::voiceStart(int v, const VoicePitch& pitch, bool fromSilence) {
    Voice& vc = voices_[v];
    // The mirror of PolySynth's start(): gain and envelope.
    if (fromSilence) {
        vc.env.reset();
        vc.gain = pendingGain_;
    }
    vc.gainTarget = pendingGain_;
    vc.env.gateOn();
    vc.frame = framesDone_;
    vc.released = false;   // a new note loops again
    if (fromSilence) {
        vc.holdPhase = 1.f;
        vc.holdM = vc.holdS = 0.f;
    }

    readSelectors();
    const SampleData* smp = slotSample(slot_);
    const bool sounding = !fromSilence && (vc.head[0].on || vc.head[1].on);
    // Whether to keep the mirror running changes only here, never with where a render call
    // happens to end.
    const bool stereo = smp && smp->channels == 2;
    vc.mirror = fromSilence ? stereo : (vc.mirror || stereo);
    if (!smp || smp->frameCount() < 1) {
        // An empty slot: let whatever was playing fade away and start nothing.
        if (sounding && vc.head[0].on) jump(vc, 0.0, 1, kJumpSec * sampleRate());
        vc.head[0].on = false;
        vc.head[0].smp = nullptr;
        if (!sounding) vc.head[1] = Head();
        return;
    }
    if (sounding) {
        // A retrigger on a sounding voice: the old head fades out over 2.5 ms (reading its
        // own sample) while the new one fades in from the start of the stretch.
        Head old = vc.head[0];
        vc.head[0].smp = smp;
        place(vc, pitch, false);
        const int dir = reverse_ ? -1 : 1;
        const double pos = dir > 0 ? vc.start : vc.end - 1.0;
        vc.head[0] = old;
        jump(vc, pos, dir, kJumpSec * sampleRate());
        vc.head[0].smp = smp;
        vc.head[0].edge = 1.f;
    } else {
        vc.head[0] = Head();
        vc.head[1] = Head();
        vc.head[0].smp = smp;
        place(vc, pitch, false);
        const int dir = reverse_ ? -1 : 1;
        vc.head[0].pos = dir > 0 ? vc.start : vc.end - 1.0;
        vc.head[0].dir = dir;
        vc.head[0].on = true;
        vc.head[0].edge = vc.fadeIn > 0.f && loop_ == LoopMode::Off ? 0.f : 1.f;
        vc.filt[0].reset();
        vc.filt[1].reset();
    }
    vc.fresh = true;
}

void Drift::voiceRelease(int v) {
    voices_[v].env.gateOff();
    // "play out": the note leaves its loop and plays on to the end of the stretch.
    if (playOut_) voices_[v].released = true;
}

// Lo-fi: the voice's output held at a lower rate and cut to fewer bits (mid, and side when the
// voice is stereo).
void Drift::crush(Voice& vc, float* mid, float* side, int n, bool stereo) const {
    const float inc = holdInc_, q = quant_, invQ = q > 0.f ? 1.f / q : 0.f;
    for (int i = 0; i < n; ++i) {
        if (inc > 0.f) {
            vc.holdPhase += inc;
            if (vc.holdPhase >= 1.f) {
                vc.holdPhase -= 1.f;
                vc.holdM = mid[i];
                vc.holdS = side[i];
            }
            mid[i] = vc.holdM;
            side[i] = vc.holdS;
        }
        if (q > 0.f) {
            mid[i] = std::floor(mid[i] * invQ + 0.5f) * q;
            if (stereo) side[i] = std::floor(side[i] * invQ + 0.5f) * q;
        }
    }
}

void Drift::voiceControl(int v, const VoicePitch& pitch) {
    Voice& vc = voices_[v];
    if (!vc.head[0].smp) return;
    place(vc, pitch, !vc.fresh);
    vc.fresh = false;
    // Reverse can be flipped under a playing note (it simply turns round), except in back
    // and forth, where it only says which way a note sets off.
    Head& h = vc.head[0];
    if (loop_ != LoopMode::BackForth && h.on && !h.ended) h.dir = reverse_ ? -1 : 1;
}

// The usual case: the main head alone, a mono sample, no crossfade under way. Returns how
// many of the n frames it rendered: it stops right after a frame on which a forward loop
// wrapped (starting a crossfade), and the general path does the rest.
template <int Mode>
int Drift::runFast(Voice& vc, float* out, int n) {
    Head& a = vc.head[0];
    const SampleData& smp = *a.smp;
    const double S = vc.start, E = vc.end;
    const double LS = vc.loopLo, LE = vc.loopHi;   // where back and forth turns
    const float edgeCoef = edgeCoef_;
    const float invOut = 1.f / vc.fadeOut, fadeIn = vc.fadeIn, invIn = vc.fadeIn > 0.f ? 1.f / vc.fadeIn : 0.f;
    float inc = vc.inc;
    const float incStep = vc.incStep;
    double pos = a.pos;
    int dir = a.dir;
    float edge = a.edge;
    int i = 0;
    for (; i < n; ++i) {
        float target = 1.f;
        if (Mode == kOff) {
            if (a.ended) {
                target = 0.f;
            } else {
                const float toEnd = (float)(dir > 0 ? E - pos : pos - S);
                target = toEnd * invOut;
                target = target > 1.f ? 1.f : (target > 0.f ? target : 0.f);
                if (fadeIn > 0.f) {
                    const float fromStart = (float)(dir > 0 ? pos - S : E - pos);
                    if (fromStart < fadeIn) target *= fromStart > 0.f ? fromStart * invIn : 0.f;
                }
            }
        }
        edge += (target - edge) * edgeCoef;
        out[i] = readMono(smp, pos) * edge;
        pos += (double)(inc * (float)dir);
        if (Mode == kOff) {
            if (!a.ended && (dir > 0 ? pos >= E : pos <= S)) a.ended = true;
            if (a.ended && edge < kEndGain) {
                // Stopped: the rest is silence, but the read speed keeps its ramp.
                a.on = false;
                inc += incStep;
                for (++i; i < n; ++i) {
                    out[i] = 0.f;
                    inc += incStep;
                }
                break;
            }
        } else if (Mode == kBackForth) {
            if (dir > 0 && pos >= LE) {
                const double over = pos - LE;
                dir = -1;
                if (over <= 2.0 * inc) pos = LE - over;
            } else if (dir < 0 && pos <= LS) {
                const double over = LS - pos;
                dir = 1;
                if (over <= 2.0 * inc) pos = LS + over;
            }
        } else {
            const double x = (double)vc.xfade;
            if ((dir > 0 && pos >= LE - x) || (dir < 0 && pos <= LS + x)) {
                a.pos = pos;
                a.dir = dir;
                a.edge = edge;
                vc.inc = inc;
                wrap(vc);
                vc.inc = inc + incStep;
                return i + 1;
            }
        }
        inc += incStep;
    }
    a.pos = pos;
    a.dir = dir;
    a.edge = edge;
    vc.inc = inc;
    return n;
}

// A forward loop wraps a crossfade's length early, into the stretch before the start (or
// after the end, in reverse), so the jump is covered by the crossfade.
void Drift::wrap(Voice& vc) {
    Head& a = vc.head[0];
    // The loop's ends: the stretch's own unless `loop from` moved one in.
    const double S = vc.loopLo, E = vc.loopHi, len = E - S, x = (double)vc.xfade;
    const double inc = (double)vc.inc;
    if (a.dir > 0) {
        double to = a.pos - len;
        if (to > E - x || to < S - x - 2.0 * inc) to = S - x;
        jump(vc, to, 1, vc.xfade / vc.inc);
    } else {
        double to = a.pos + len;
        if (to < S + x || to > E + x + 2.0 * inc) to = E + x;
        jump(vc, to, -1, vc.xfade / vc.inc);
    }
}

// Everything else: two heads, stereo, crossfades. Frames [from, n) of mid and side.
void Drift::runGeneral(Voice& vc, float* mid, float* side, int from, int n) {
    const double S = vc.start, E = vc.end;
    const double LS = vc.loopLo, LE = vc.loopHi;   // where back and forth turns
    const LoopMode mode = modeOf(vc);
    const float edgeCoef = edgeCoef_;
    // (The same arithmetic as runFast(), so the two paths agree to the bit.)
    const float invOut = 1.f / vc.fadeOut, fadeIn = vc.fadeIn, invIn = vc.fadeIn > 0.f ? 1.f / vc.fadeIn : 0.f;
    float inc = vc.inc;
    const float incStep = vc.incStep;
    for (int i = from; i < n; ++i) {
        float m = 0.f, s = 0.f;
        // The main head.
        Head& a = vc.head[0];
        if (a.on && a.smp) {
            float target = 1.f;
            if (mode == LoopMode::Off) {
                if (a.ended) {
                    target = 0.f;
                } else {
                    const float toEnd = (float)(a.dir > 0 ? E - a.pos : a.pos - S);
                    target = toEnd * invOut;
                    target = target > 1.f ? 1.f : (target > 0.f ? target : 0.f);
                    if (fadeIn > 0.f) {
                        const float fromStart = (float)(a.dir > 0 ? a.pos - S : E - a.pos);
                        if (fromStart < fadeIn) target *= fromStart > 0.f ? fromStart * invIn : 0.f;
                    }
                }
            }
            a.edge += (target - a.edge) * edgeCoef;
            float l, r;
            readFrame(*a.smp, a.pos, l, r);
            const float w = a.edge * a.xf;
            m += 0.5f * (l + r) * w;
            s += 0.5f * (l - r) * w;
            if (a.xfLeft > 0) {
                a.xf += a.xfStep;
                if (--a.xfLeft == 0) a.xf = 1.f;
            }
            a.pos += (double)(inc * (float)a.dir);
            if (mode == LoopMode::Off) {
                if (!a.ended && (a.dir > 0 ? a.pos >= E : a.pos <= S)) a.ended = true;
                if (a.ended && a.edge < kEndGain) a.on = false;
            } else if (mode == LoopMode::BackForth) {
                if (a.dir > 0 && a.pos >= LE) {
                    const double over = a.pos - LE;
                    a.dir = -1;
                    if (over <= 2.0 * inc) a.pos = LE - over;
                } else if (a.dir < 0 && a.pos <= LS) {
                    const double over = LS - a.pos;
                    a.dir = 1;
                    if (over <= 2.0 * inc) a.pos = LS + over;
                }
            }
        }
        // The head fading out, if any: no edges, no turning, just the fade.
        Head& b = vc.head[1];
        if (b.on) {
            if (b.smp) {
                float l, r;
                readFrame(*b.smp, b.pos, l, r);
                const float w = b.edge * b.xf;
                m += 0.5f * (l + r) * w;
                s += 0.5f * (l - r) * w;
            }
            b.xf += b.xfStep;
            b.pos += (double)(inc * (float)b.dir);
            if (--b.xfLeft <= 0) b.on = false;
        }
        if (mode == LoopMode::Forward && a.on && a.smp) {
            const double x = (double)vc.xfade;
            if ((a.dir > 0 && a.pos >= LE - x) || (a.dir < 0 && a.pos <= LS + x)) {
                vc.inc = inc;
                wrap(vc);
            }
        }
        inc += incStep;
        mid[i] = m;
        side[i] = s;
    }
    vc.inc = inc;
}

void Drift::voiceRender(int v, float* out, int n) {
    Voice& vc = voices_[v];
    float side[kControlPeriod];
    const Head& a = vc.head[0];
    const Head& b = vc.head[1];
    const bool mainOn = a.on && a.smp, fadeOn = b.on && b.smp;
    const bool stereoHeads = (mainOn && a.smp->channels == 2) || (fadeOn && b.smp->channels == 2);
    const bool mirror = vc.mirror;
    if (!mainOn && !fadeOn) {
        vc.head[1].on = false;
        for (int i = 0; i < n; ++i) {
            out[i] = side[i] = 0.f;
            vc.inc += vc.incStep;
        }
    } else {
        int done = 0;
        if (!stereoHeads && !fadeOn && a.xfLeft == 0) {
            switch (modeOf(vc)) {
            case LoopMode::Off: done = runFast<kOff>(vc, out, n); break;
            case LoopMode::Forward: done = runFast<kForward>(vc, out, n); break;
            case LoopMode::BackForth: done = runFast<kBackForth>(vc, out, n); break;
            }
        }
        for (int i = 0; i < done; ++i) side[i] = 0.f;
        if (done < n) runGeneral(vc, out, side, done, n);
    }
    // Lo-fi (wave 6), only when it is on, so a sound without it is as it was to the bit. Over
    // every frame the voice renders, sounding or not, so where the hold falls never depends on
    // how the calls were cut.
    if (holdInc_ > 0.f || quant_ > 0.f) crush(vc, out, side, n, mirror);

    // Tone: two one-pole low-passes, or nothing at all at the top of the control.
    const inst::OnePoleCoef tone = tone_;
    if (tone.a < 1.f) {
        inst::LowPass2 f = vc.filt[0];
        for (int i = 0; i < n; ++i) out[i] = f.run(tone, out[i]);
        vc.filt[0] = f;
        if (mirror) {
            inst::LowPass2 g = vc.filt[1];
            for (int i = 0; i < n; ++i) side[i] = g.run(tone, side[i]);
            vc.filt[1] = g;
        }
    }

    // The mirror: this voice's envelope and gain, stepped exactly as PolySynth steps them,
    // applied to the side signal. Only a voice that has played stereo needs it; others skip
    // the stepping (a voice that turns stereo on a steal starts its mirror from silence).
    const uint32_t off = vc.frame - callStart_;
    const bool fits = off + (uint32_t)n <= (uint32_t)kBlock;
    if (fits)
        for (int i = 0; i < n; ++i) covered_[off + (uint32_t)i] = true;
    if (mirror) {
        const AdsrShape& shape = ampShape_;
        float gain = vc.gain;
        const float gainTarget = vc.gainTarget, gainCoef = gainCoef_;
        for (int i = 0; i < n; ++i) {
            gain += (gainTarget - gain) * gainCoef;
            const float e = vc.env.next(shape) * gain;
            if (fits) side_[off + (uint32_t)i] += side[i] * e;
        }
        vc.gain = gain;
    }
    vc.frame += (uint32_t)n;
}

// PolySynth steps its volume ramp once on every frame a voice rendered; so does the mirror,
// recording the gain for each.
void Drift::catchUpVolume(uint32_t upTo) {
    while (volFrame_ < upTo) {
        const uint32_t f = volFrame_ - callStart_;
        if (f < (uint32_t)kBlock && covered_[f]) volGain_[f] = volume_.next();
        ++volFrame_;
    }
}

void Drift::renderPiece(float* left, float* right, int frames, const HostClock& clock) {
    for (int i = 0; i < frames; ++i) {
        side_[i] = 0.f;
        covered_[i] = false;
        volGain_[i] = 0.f;
    }
    callStart_ = volFrame_ = framesDone_;
    inRender_ = true;
    PolySynth::render(left, right, frames, clock);
    inRender_ = false;
    catchUpVolume(callStart_ + (uint32_t)frames);
    for (int i = 0; i < frames; ++i) {
        if (!covered_[i]) continue;
        const float s = side_[i] * volGain_[i];
        left[i] += s;
        right[i] -= s;
    }
    framesDone_ += (uint32_t)frames;
}

void Drift::render(float* left, float* right, int frames, const HostClock& clock) {
    float peak = 0.f;
    for (int at = 0; at < frames; at += kBlock) {
        const int n = frames - at < kBlock ? frames - at : kBlock;
        renderPiece(left + at, right + at, n, clock);
        for (int i = 0; i < n; ++i) {
            const float l = std::fabs(left[at + i]), r = std::fabs(right[at + i]);
            if (l > peak) peak = l;
            if (r > peak) peak = r;
        }
    }
    peak_ = peak;
}

void Drift::publish(LiveState& out) const {
    PolySynth::publish(out);
    out.level = peak_ < 1.f ? peak_ : 1.f;
    const int slot = stepOf(value(kSample), kSlots);
    out.v[kLiveSlot] = (float)slot / (float)(kSlots - 1);
    const SampleData* smp = slotSample(slot);
    if (!smp || smp->frameCount() < 1) {
        out.v[kLiveStart] = out.v[kLiveEnd] = out.v[kLivePlay] = out.v[kLiveLoaded] = 0.f;
        for (float& s : out.scope) s = 0.f;
        return;
    }
    out.v[kLiveLoaded] = 1.f;
    for (int k = 0; k < 128; ++k) out.scope[k] = clamp(smp->outline[k], 0.f, 1.f);

    // The stretch the controls select on this sample (what place() works out for a voice).
    const double frames = (double)smp->frameCount();
    double start, end;
    stretchOf(frames, smp->sampleRate, value(kStart), value(kLength), start, end);
    out.v[kLiveStart] = (float)(start / frames);
    out.v[kLiveEnd] = (float)(end / frames);

    const int lead = leadVoice();
    out.v[kLivePlay] = 0.f;
    if (lead >= 0) {
        const Head& h = voices_[lead].head[0];
        if (h.smp && h.on) out.v[kLivePlay] = clamp((float)(h.pos / (double)h.smp->frameCount()), 0.f, 1.f);
    }
}

}  // namespace nr
