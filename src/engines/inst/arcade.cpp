// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/inst/arcade.h"

#include <cmath>

#include "dsp/fastmath.h"
#include "dsp/osc.h"

namespace nr {

const int Arcade::kSpeedFrames[Arcade::kSpeeds] = {1, 2, 3, 4, 6, 8};

namespace {

constexpr const char* kWaveLabels[Arcade::kWaves] = {"pulse 12", "pulse 25", "square", "triangle",
                                                     "saw",      "noise",    "metal"};
constexpr const char* kArpLabels[Arcade::kArpModes] = {"off", "up", "down", "bounce", "played"};
constexpr const char* kSpeedLabels[Arcade::kSpeeds] = {"1 frame", "2 frames", "3 frames", "4 frames", "6 frames", "8 frames"};
constexpr const char* kFrameLabels[2] = {"60 hz", "50 hz"};

constexpr PageInfo kArcadePages[3] = {
    {"engine",
     {selector("wave", "wave", Arcade::kWaves, Arcade::kSquare, kWaveLabels),
      selector("arp", "arp", Arcade::kArpModes, Arcade::kArpOff, kArpLabels),
      param("slide", "slide", 0.5f, -48.f, 48.f, "st", ParamCurve::Linear, true),
      param("raw", "raw", 0.6f, 0.f, 100.f, "%")},
     {param("sweep", "sweep", 0.f, 0.f, 100.f, "%"),
      selector("speed", "speed", Arcade::kSpeeds, 1, kSpeedLabels),
      param("time", "slide time", 0.4f, 5.f, 2000.f, "ms", ParamCurve::Exp),
      param("detune", "detune", 0.f, 0.f, 100.f, "%")}},
    kAmpPage,
    {"vibrato",
     {param("vibrato", "vibrato", 0.f, 0.f, 100.f, "%"),
      param("delay", "delay", 0.3f, 0.f, 2000.f, "ms"),
      param("rate", "rate", 0.55f, 2.f, 12.f, "hz", ParamCurve::Exp),
      selector("frame", "frame", 2, 0, kFrameLabels)},
     {kNoParam, kNoParam, kNoParam, kNoParam}}};

constexpr ModuleInfo kArcadeInfo = {"nami.arcade", "Arcade", ModuleKind::Synth, 3, kArcadePages,
                                    "The machines at the end of the pier. Insert coin."};

constexpr float kSlideSemitones = 48.f;
constexpr float kDetuneCents = 30.f;
constexpr float kVibratoSemitones = 1.f;
constexpr float kMaxInc = 0.45f;
constexpr float kMaxClockInc = 0.5f;      // the noise clock at most 24 kHz
constexpr float kNoiseClock = 8.f;        // a long noise is clocked at eight times the note
constexpr float kMetalClock = 15.5f;      // a metal one 31 / 2 times: it sounds an octave down
constexpr float kSweepSlowSec = 4.f, kSweepFastSec = 0.08f;   // a whole sweep there and back
constexpr float kRawHold = 0.75f;         // from here up the output is held for two samples
constexpr float kRawPitchSteps = 0.5f;    // and from here up the pitch effects move once a frame
constexpr float kModVibrato = 0.5f;       // the stick's modulation: vibrato in semitones at full
constexpr float kModVibratoHz = 6.f;
// Each wave's level, so they sit at about the same loudness (their RMS times these is near 0.55).
constexpr float kWaveGain[Arcade::kWaves] = {0.83f, 0.63f, 0.55f, 0.95f, 0.95f, 0.5f, 0.5f};
constexpr float kWidths[3] = {0.125f, 0.25f, 0.5f};

inline uint32_t stepLong(uint32_t s) { return (s >> 1) | (((s ^ (s >> 1)) & 1u) << 14); }   // 32767 steps
inline uint32_t stepShort(uint32_t s) { return (s >> 1) | (((s ^ (s >> 2)) & 1u) << 4); }   // 31 steps

inline float bitLevel(uint32_t s) { return (s & 1u) ? 1.f : -1.f; }

// A triangle 0..1..0 over one cycle.
inline float pingPong(float u) {
    u -= std::floor(u);
    return u < 0.5f ? 2.f * u : 2.f - 2.f * u;
}

}  // namespace

const ModuleInfo& Arcade::moduleInfo() { return kArcadeInfo; }

Arcade::Arcade() : PolySynth(kArcadeInfo) {
    setSmoothed(kSlideTime, false);   // a time, read as a coefficient
    setSmoothed(kDelay, false);
    setSmoothed(kSweep, false);
    shapesEnvelope_ = true;           // the stepped volume
    // A square's crest factor is 1: as loud as it looks. A little under the usual half scale,
    // as for Beacon's sines.
    voiceGain_ = 0.35f;
    for (int& h : held_) h = 0;
    for (float& s : scope_) s = 0.f;
    prepare(kSampleRate);
}

void Arcade::onPrepare() {}

void Arcade::onReset() {
    for (Voice& vc : voices_) vc = Voice();
    heldCount_ = 0;
    arpVoice_ = -1;
    arpBase_ = arpNote_ = 60;
    arpStep_ = 0;
    pendingVelocity_ = 0.8f;
    notes_ = 0;
    for (float& s : scope_) s = 0.f;
    scopePos_ = 0;
    scopeVoice_ = -1;
}

// ---- the arpeggio's keys ----

void Arcade::setParam(int index, float value) {
    const bool wasArp = stepOf(this->value(kArp), kArpModes) != kArpOff;
    PolySynth::setParam(index, value);
    if (index == kArp && (stepOf(this->value(kArp), kArpModes) != kArpOff) != wasArp) {
        // One voice for every key, or a voice each: let go of everything rather than leave a
        // note no key owns.
        allNotesOff();
    }
}

void Arcade::noteOn(int note, float velocity) {
    if (!(velocity > 0.f)) {
        noteOff(note);
        return;
    }
    note = clamp(note, 0, 127);
    pendingVelocity_ = velocity > 1.f ? 1.f : velocity;
    if (stepOf(value(kArp), kArpModes) == kArpOff) {
        PolySynth::noteOn(note, velocity);
        return;
    }
    // The arpeggio: the key joins the pattern; the first key down starts the one voice.
    int n = 0;
    for (int i = 0; i < heldCount_; ++i)
        if (held_[i] != note) held_[n++] = held_[i];
    if (n == kMaxHeld) {
        for (int i = 1; i < kMaxHeld; ++i) held_[i - 1] = held_[i];
        --n;
    }
    held_[n++] = note;
    const bool starting = heldCount_ == 0;
    heldCount_ = n;
    if (starting) {
        arpBase_ = arpNote_ = note;
        arpStep_ = 0;
        PolySynth::noteOn(note, velocity);
    }
}

void Arcade::noteOff(int note) {
    note = clamp(note, 0, 127);
    if (stepOf(value(kArp), kArpModes) == kArpOff) {
        PolySynth::noteOff(note);
        return;
    }
    const int before = heldCount_;
    int n = 0;
    for (int i = 0; i < heldCount_; ++i)
        if (held_[i] != note) held_[n++] = held_[i];
    heldCount_ = n;
    // The last key up lets the voice go.
    if (before > 0 && n == 0) PolySynth::noteOff(arpBase_);
}

void Arcade::allNotesOff() {
    heldCount_ = 0;
    PolySynth::allNotesOff();
}

int Arcade::arpPattern(int* out) const {
    const int n = heldCount_;
    if (n == 0) return 0;
    int sorted[kMaxHeld];
    for (int i = 0; i < n; ++i) sorted[i] = held_[i];
    for (int i = 1; i < n; ++i)
        for (int j = i; j > 0 && sorted[j - 1] > sorted[j]; --j) {
            const int t = sorted[j];
            sorted[j] = sorted[j - 1];
            sorted[j - 1] = t;
        }
    switch (arp_) {
    case kArpDown:
        for (int i = 0; i < n; ++i) out[i] = sorted[n - 1 - i];
        return n;
    case kArpBounce: {
        // Up, then down without playing the top or bottom twice.
        int k = 0;
        for (int i = 0; i < n; ++i) out[k++] = sorted[i];
        for (int i = n - 2; i >= 1; --i) out[k++] = sorted[i];
        return k;
    }
    case kArpPlayed:
        for (int i = 0; i < n; ++i) out[i] = held_[i];
        return n;
    default:
        for (int i = 0; i < n; ++i) out[i] = sorted[i];
        return n;
    }
}

// ---- control rate ----

void Arcade::onControl(const HostClock&) {
    wave_ = stepOf(value(kWave), kWaves);
    arp_ = stepOf(value(kArp), kArpModes);
    speed_ = stepOf(value(kSpeed), kSpeeds);
    ticksPerFrame_ = stepOf(value(kFrame), 2) == 0 ? 50 : 60;   // 800 or 960 samples: 60 or 50 Hz
    const float ticksPerSec = sampleRate() / (float)kControlPeriod;

    // Raw: the band-limiting goes, the volume steps (in fewer levels and longer frames as it
    // rises), the pitch effects step once a frame from half way, and the output is held from
    // three quarters.
    raw_ = value(kRaw);
    blep_ = 1.f - raw_;
    if (raw_ <= 0.001f) {
        holdLevels_ = 0;
        holdSamples_ = 1;
    } else {
        holdLevels_ = (int)(15.f * fastExp2(4.f * (1.f - raw_)) + 0.5f);
        holdSamples_ = 1 + (int)(raw_ * raw_ * (float)(ticksPerFrame_ * kControlPeriod - 1));
    }
    stepPitch_ = raw_ >= kRawPitchSteps;

    slide_ = (value(kSlide) - 0.5f) * 2.f * kSlideSemitones;
    const ParamInfo& tp = kArcadePages[0].alt[2];
    slideTicks_ = expMap(tp.lo, tp.hi, value(kSlideTime)) * 0.001f * ticksPerSec;
    if (slideTicks_ < 1.f) slideTicks_ = 1.f;

    const float d = value(kDetune);
    detuneRatio_ = semitonesToRatio(kDetuneCents * d * d * 0.01f);
    twin_ = d > 0.001f ? 0.5f : 0.f;

    const float sweep = value(kSweep);
    sweepTicks_ = sweep > 0.001f ? expMap(kSweepSlowSec, kSweepFastSec, sweep) * ticksPerSec : 0.f;

    const float vib = value(kVibrato);
    vibrato_ = kVibratoSemitones * vib * vib;
    vibratoDelayTicks_ = value(kDelay) * 2.f * ticksPerSec;
    const ParamInfo& rp = kArcadePages[2].main[2];
    vibratoTurnsPerTick_ = expMap(rp.lo, rp.hi, value(kRate)) / ticksPerSec;

    waveGain_ = kWaveGain[wave_];
    scopeVoice_ = leadVoice();
}

// Slide and vibrato, in semitones, a number of control periods into the note.
float Arcade::modOffset(const Voice& vc, int ticks) const {
    const float t = (float)ticks;
    float semis = 0.f;
    if (slide_ != 0.f && t < slideTicks_) semis += slide_ * (1.f - t / slideTicks_);
    if (vibrato_ > 0.f && t > vibratoDelayTicks_) {
        const float since = t - vibratoDelayTicks_;
        const float in = clamp(since / (6.f * (float)ticksPerFrame_), 0.f, 1.f);   // comes in over six frames
        const float turns = since * vibratoTurnsPerTick_;
        semis += vibrato_ * in * fastSin01(turns - std::floor(turns));
    }
    // The stick's modulation: a vibrato of its own, from the note's start.
    const float m = mod();
    if (m > 0.f) {
        const float turns = t * kModVibratoHz * (float)kControlPeriod / sampleRate();
        semis += m * kModVibrato * fastSin01(turns - std::floor(turns));
    }
    return semis;
}

void Arcade::setVoicePitch(Voice& vc, const VoicePitch& pitch, float semitones, bool ramp) {
    const float sr = sampleRate();
    const float hz = pitch.freq * semitonesToRatio(semitones);
    const float inc = clamp(hz / sr, 0.f, kMaxInc);
    const float inc2 = clamp(inc * detuneRatio_, 0.f, kMaxInc);
    const float clock = clamp(hz * (wave_ == kMetal ? kMetalClock : kNoiseClock) / sr, 0.f, kMaxClockInc);
    const float inv = 1.f / (float)kControlPeriod;
    if (ramp) {
        vc.incStep = (inc - vc.inc) * inv;
        vc.inc2Step = (inc2 - vc.inc2) * inv;
    } else {
        vc.inc = inc;
        vc.inc2 = inc2;
        vc.incStep = vc.inc2Step = 0.f;
    }
    vc.clockInc = clock;
}

void Arcade::voiceStart(int v, const VoicePitch& pitch, bool fromSilence) {
    Voice& vc = voices_[v];
    if (fromSilence) {
        // Every note from silence starts the same way, each wave as near zero as it has.
        const float start = wave_ == kTriangle ? 0.25f : (wave_ == kSaw ? 0.5f : 0.f);
        vc.phase = vc.phase2 = start;
        vc.clock = 0.f;
        vc.lfsr = 1u;
        vc.lfsrNext = wave_ == kMetal ? stepShort(1u) : stepLong(1u);
        vc.noisePrev = 1.f;
        vc.held = 0.f;
        vc.samples = 0;
    }
    if (stepOf(value(kArp), kArpModes) != kArpOff) arpVoice_ = v;
    vc.velocity = pendingVelocity_;
    vc.arpSemis = 0.f;
    vc.ticks = 0;
    vc.envLeft = 0;
    vc.offset = modOffset(vc, 0);
    const float base = wave_ == kPulse12 ? kWidths[0] : (wave_ == kPulse25 ? kWidths[1] : kWidths[2]);
    vc.width = base;
    vc.widthStep = 0.f;
    vc.dc = 2.f * base - 1.f;
    vc.dcStep = 0.f;
    setVoicePitch(vc, pitch, vc.offset, false);
    vc.fresh = true;
    ++notes_;
}

void Arcade::voiceRelease(int v) {}

void Arcade::voiceControl(int v, const VoicePitch& pitch) {
    Voice& vc = voices_[v];
    const int t = vc.ticks;
    const bool frameTick = t % ticksPerFrame_ == 0;
    bool jump = vc.fresh;

    // The arpeggio steps on the frame clock: the voice's pitch is moved to the pattern's note.
    if (arp_ != kArpOff && v == arpVoice_) {
        const int ticksPerStep = kSpeedFrames[speed_] * ticksPerFrame_;
        if (t > 0 && t % ticksPerStep == 0) ++arpStep_;
        int pattern[2 * kMaxHeld];
        const int len = arpPattern(pattern);
        if (len > 0) {
            const int note = pattern[arpStep_ % len];
            if (note != arpNote_) jump = true;
            arpNote_ = note;
        }
        vc.arpSemis = (float)(arpNote_ - arpBase_);
    }
    // (A voice the arpeggio has left, still in its release, keeps the note it was on.)
    const float semis = vc.arpSemis;

    // Slide and vibrato: every control period at the clean end, once a frame towards raw.
    if (!stepPitch_ || frameTick) {
        const float before = vc.offset;
        vc.offset = modOffset(vc, t);
        if (stepPitch_ && vc.offset != before) jump = true;
    }
    setVoicePitch(vc, pitch, semis + vc.offset, !jump);

    // The duty sweep: the width moves back and forth between 12.5 % and 50 %, from where the
    // wave sets it; smoothly at the clean end, through the three widths a frame at a time
    // towards raw.
    if (wave_ <= kSquare) {
        const float base = kWidths[wave_];
        float w = base;
        bool widthJump = jump;
        if (sweepTicks_ > 0.f) {
            const float start = (base - kWidths[0]) / (kWidths[2] - kWidths[0]) * 0.5f;   // where base lies on the way up
            const float u = pingPong((float)t / sweepTicks_ + start);
            w = lerp(kWidths[0], kWidths[2], u);
            if (stepPitch_) {
                w = frameTick ? kWidths[u < 0.25f ? 0 : (u < 0.62f ? 1 : 2)] : vc.width;   // held between frames
                widthJump = true;
            }
        }
        const float inv = 1.f / (float)kControlPeriod;
        if (widthJump) {
            vc.width = w;
            vc.widthStep = 0.f;
            vc.dc = 2.f * w - 1.f;
            vc.dcStep = 0.f;
        } else {
            vc.widthStep = (w - vc.width) * inv;
            vc.dcStep = (2.f * w - 1.f - vc.dc) * inv;
        }
    }
    vc.fresh = false;
    if (t < (1 << 30)) vc.ticks = t + 1;
}

// ---- audio rate ----

void Arcade::shapeEnvelope(int v, float* env, int n) {
    if (holdLevels_ <= 0) return;
    Voice& vc = voices_[v];
    const float levels = (float)holdLevels_, full = voiceGain_;
    const float toLevel = levels / full, fromLevel = full / levels;
    float heldEnv = vc.envHeld;
    int left = vc.envLeft;
    // The volume is set at each frame and held through it; but a volume going up (an attack)
    // goes up at once, a level at a time, as a chip's is set at key-on.
    for (int i = 0; i < n; ++i) {
        const float q = std::floor(env[i] * toLevel + 0.5f) * fromLevel;
        if (left <= 0) {
            heldEnv = q;
            left = holdSamples_;
        } else if (q > heldEnv) {
            heldEnv = q;
        }
        env[i] = heldEnv;
        --left;
    }
    vc.envHeld = heldEnv;
    vc.envLeft = left;
}

void Arcade::voiceRender(int v, float* out, int n) {
    Voice& vc = voices_[v];
    const float b = blep_, r = raw_, g = waveGain_;
    float p = vc.phase, inc = vc.inc;
    const float dInc = vc.incStep;
    float p2 = vc.phase2, inc2 = vc.inc2;
    const float dInc2 = vc.inc2Step;
    const bool twin = twin_ > 0.f && wave_ < kNoise;
    const float mainShare = twin ? 0.5f : 1.f;

    switch (wave_) {
    case kPulse12:
    case kPulse25:
    case kSquare: {
        float w = vc.width, dc = vc.dc;
        const float dw = vc.widthStep, ddc = vc.dcStep;
        for (int i = 0; i < n; ++i) {
            float t2 = p + 1.f - w;
            if (t2 >= 1.f) t2 -= 1.f;
            float x = (p < w ? 1.f : -1.f) + b * (polyBlep(p, inc) - polyBlep(t2, inc));
            if (twin) {
                float u2 = p2 + 1.f - w;
                if (u2 >= 1.f) u2 -= 1.f;
                x = 0.5f * (x + (p2 < w ? 1.f : -1.f) + b * (polyBlep(p2, inc2) - polyBlep(u2, inc2)));
            }
            out[i] = g * (x - dc);
            p += inc;
            if (p >= 1.f) p -= 1.f;
            p2 += inc2;
            if (p2 >= 1.f) p2 -= 1.f;
            inc += dInc;
            inc2 += dInc2;
            w += dw;
            dc += ddc;
        }
        vc.width = w;
        vc.dc = dc;
        break;
    }
    case kTriangle:
    case kSaw: {
        const bool tri = wave_ == kTriangle;
        for (int i = 0; i < n; ++i) {
            float x = 0.f;
            for (int k = 0; k < (twin ? 2 : 1); ++k) {
                const float ph = k ? p2 : p, dt = k ? inc2 : inc;
                float clean, stepped;
                if (tri) {
                    clean = blampTriangle(ph, dt);
                    const float naive = ph < 0.5f ? 4.f * ph - 1.f : 3.f - 4.f * ph;
                    stepped = std::floor((naive + 1.f) * 7.5f + 0.5f) * (1.f / 7.5f) - 1.f;   // sixteen levels
                } else {
                    clean = blepSaw(ph, dt);
                    stepped = std::floor(ph * 16.f) * (2.f / 15.f) - 1.f;
                }
                x += (clean + r * (stepped - clean)) * mainShare;
            }
            out[i] = g * x;
            p += inc;
            if (p >= 1.f) p -= 1.f;
            p2 += inc2;
            if (p2 >= 1.f) p2 -= 1.f;
            inc += dInc;
            inc2 += dInc2;
        }
        break;
    }
    default: {
        // Noise: a shift register stepped by a clock at the note's pitch. Each step is a jump
        // between -1 and +1, band-limited as a pulse's edge is at the clean end.
        const bool metal = wave_ == kMetal;
        float c = vc.clock, prev = vc.noisePrev;
        const float ci = vc.clockInc;
        uint32_t s = vc.lfsr, next = vc.lfsrNext;
        for (int i = 0; i < n; ++i) {
            c += ci;
            if (c >= 1.f) {
                c -= 1.f;
                prev = bitLevel(s);
                s = next;
                next = metal ? stepShort(s) : stepLong(s);
                if (!next) next = 1u;   // (a register left from the other kind of noise could empty)
            }
            const float level = bitLevel(s);
            float x = level;
            if (b > 0.f && ci > 0.f) {
                if (c < ci) x += b * 0.5f * (level - prev) * polyBlep(c, ci);
                else if (c > 1.f - ci) x += b * 0.5f * (bitLevel(next) - level) * polyBlep(c, ci);
            }
            out[i] = g * x;
            p += inc;
            if (p >= 1.f) p -= 1.f;
            inc += dInc;
        }
        vc.clock = c;
        vc.noisePrev = prev;
        vc.lfsr = s;
        vc.lfsrNext = next;
        p2 = p;
        break;
    }
    }
    if (!twin) p2 = p;   // the twin keeps step, so turning detune on starts it in phase
    vc.phase = p;
    vc.inc = inc;
    vc.phase2 = p2;
    vc.inc2 = inc2;

    // At the raw end, every other sample is held: 24 kHz.
    if (r >= kRawHold) {
        uint32_t k = vc.samples;
        float held = vc.held;
        for (int i = 0; i < n; ++i, ++k) {
            if (k & 1u) out[i] = held;
            else held = out[i];
        }
        vc.held = held;
    }
    vc.samples += (uint32_t)n;

    if (v == scopeVoice_) {
        for (int i = 0; i < n; ++i) scope_[(scopePos_ + (uint32_t)i) & (kScopeRing - 1)] = out[i];
        scopePos_ += (uint32_t)n;
    }
}

void Arcade::publish(LiveState& out) const {
    PolySynth::publish(out);
    out.v[kLiveNotes] = (float)(notes_ & 4095u);
    int pattern[2 * kMaxHeld];
    const int len = arp_ != kArpOff ? arpPattern(pattern) : 0;
    const bool arping = len > 0 && arpVoice_ >= 0 && voiceActive(arpVoice_);
    out.v[kLiveArpStep] = arping ? (float)(arpStep_ % len) : -1.f;
    out.v[kLiveHeld] = (float)(len < kLiveHeldShown ? len : kLiveHeldShown);
    for (int i = 0; i < kLiveHeldShown; ++i) out.v[kLiveHeld0 + i] = i < len ? (float)pattern[i] : 0.f;
    const int lead = scopeVoice_;
    const float baseWidth = wave_ <= kSquare ? kWidths[wave_] : 0.5f;
    if (lead < 0 || !voiceActive(lead)) {
        out.v[kLiveDuty] = stepOf(value(kWave), kWaves) <= kSquare ? kWidths[stepOf(value(kWave), kWaves)] : 0.5f;
        out.v[kLiveSlide] = 0.f;
        out.v[kLiveVibrato] = 0.f;
        out.v[kLiveVolume] = 0.f;
        out.v[kLiveFrames] = 0.f;
        for (float& s : out.scope) s = 0.f;
        return;
    }
    const Voice& vc = voices_[lead];
    out.v[kLiveDuty] = wave_ <= kSquare ? vc.width : baseWidth;
    const float t = (float)vc.ticks;
    const float slideNow = slide_ != 0.f && t < slideTicks_ ? slide_ * (1.f - t / slideTicks_) : 0.f;
    out.v[kLiveSlide] = clamp(slideNow / kSlideSemitones, -1.f, 1.f);
    out.v[kLiveVibrato] = clamp(vc.offset - slideNow, -1.f, 1.f);
    out.v[kLiveVolume] = clamp(holdLevels_ > 0 ? vc.envHeld / voiceGain_ : voiceLevel(lead), 0.f, 1.f);
    out.v[kLiveFrames] = (float)((vc.ticks / ticksPerFrame_) & 4095);

    // One cycle at the voice's pitch now, read back from the ring and resampled to 128 points,
    // ending where the oscillator last wrapped, so a steady note holds still.
    // (Noise has no cycle to speak of: six of the note's, so the picture shows its grain; a
    // metal loop repeats every two.)
    const float inc = vc.inc > 1e-6f ? vc.inc : 1e-6f;
    const float cycles = wave_ == kNoise ? 6.f : (wave_ == kMetal ? 2.f : 1.f);
    float period = cycles / inc;
    float back = vc.phase / inc;
    const float room = (float)(kScopeRing - 8);
    if (period + back > room) {
        back = 0.f;
        if (period > room) period = room;
    }
    const float start = (float)(scopePos_ & (kScopeRing - 1)) + (float)(2 * kScopeRing) - back - period;
    const float step = period * (1.f / 128.f);
    const float gain = voiceLevel(lead);
    for (int k = 0; k < 128; ++k) {
        const float pos = start + step * (float)k;
        const int i = (int)pos;
        const float f = pos - (float)i;
        const float a = scope_[i & (kScopeRing - 1)], c = scope_[(i + 1) & (kScopeRing - 1)];
        out.scope[k] = clamp((a + (c - a) * f) * gain * 1.6f, -1.f, 1.f);
    }
}

}  // namespace nr
