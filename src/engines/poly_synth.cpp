// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/poly_synth.h"

#include <cmath>

#include "dsp/fastmath.h"

namespace nr {

namespace {

// Stereo position of each voice, -1..1. The first voice sits in the middle, so single lines
// and the mono modes are centred and chords spread a little to either side.
constexpr float kVoicePan[kSynthVoices] = {0.f, -0.35f, 0.35f, -0.6f, 0.6f, -0.15f, 0.15f, 0.f};

constexpr float kGlideOff = 0.002f;     // glide values below this mean no glide
constexpr float kSnapEpsilon = 1e-5f;   // a smoothed value this close to its target lands on it

// Per-step coefficient of a one-pole follower with time constant `seconds`.
float followCoef(float seconds, float stepsPerSecond) {
    const float n = seconds * stepsPerSecond;
    return n > 0.01f ? 1.f - std::exp(-1.f / n) : 1.f;
}

inline void follow(float& value, float target, float coef) {
    const float d = target - value;
    if (std::fabs(d) < kSnapEpsilon) value = target;
    else value += d * coef;
}

inline float expValue(const ParamInfo& p, float v) { return expMap(p.lo, p.hi, v); }

}  // namespace

PolySynth::PolySynth(const ModuleInfo& info) : info_(info) {
    for (int i = 0; i < kParamsPerModule; ++i) {
        const ParamInfo* p = paramAt(info, i);
        target_[i] = smooth_[i] = p ? p->def : 0.f;
        smoothed_[i] = p && p->curve != ParamCurve::Stepped;
    }
    // Times and velocity response are only ever read as coefficients or at note-on.
    smoothed_[kAmpAttack] = smoothed_[kAmpDecay] = smoothed_[kAmpRelease] = false;
    smoothed_[kAmpGlide] = smoothed_[kAmpVelocity] = false;
    mode_ = PlayMode(stepOf(target_[kAmpMode], 3));
    for (int i = 0; i < 16; ++i) held_[i] = 0;
    for (int v = 0; v < kSynthVoices; ++v) {
        // Equal-power pan, scaled so the centre is unity on both sides.
        const float angle = (kVoicePan[v] + 1.f) * 0.125f;  // in turns: 0..0.25
        slots_[v].panL = 1.41421356f * fastSin01(0.25f - angle);
        slots_[v].panR = 1.41421356f * fastSin01(angle);
    }
    slots_[0].panL = slots_[0].panR = 1.f;
    slots_[kSynthVoices - 1].panL = slots_[kSynthVoices - 1].panR = 1.f;
}

void PolySynth::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 1000.0 ? (float)sampleRate : (float)kSampleRate;
    const float ticks = sampleRate_ / (float)kControlPeriod;
    paramCoef_ = followCoef(0.015f, ticks);
    bendCoef_ = followCoef(0.003f, ticks);
    transposeCoef_ = followCoef(0.002f, ticks);
    modCoef_ = followCoef(0.020f, ticks);
    gainCoef_ = followCoef(0.002f, sampleRate_);
    shapeAttack_ = shapeDecay_ = shapeRelease_ = shapeSustain_ = -1.f;
    glideValue_ = volumeValue_ = -1.f;
    onPrepare();
    reset();
}

void PolySynth::reset() {
    for (Slot& s : slots_) {
        s.amp.reset();
        s.active = s.gate = false;
        s.note = 60;
        s.pitch = 60.f;
        s.gain = s.gainTarget = 0.f;
        s.age = 0;
    }
    heldCount_ = 0;
    lastPitch_ = 60.f;
    havePrev_ = false;
    clock_ = 0;
    peak_ = 0.f;
    untilTick_ = 0;
    onReset();
}

bool PolySynth::anyActive() const {
    for (const Slot& s : slots_)
        if (s.active) return true;
    return false;
}

void PolySynth::setParam(int index, float value) {
    if (index < 0 || index >= kParamsPerModule) return;
    if (!(value >= 0.f)) value = 0.f;  // also catches NaN
    if (value > 1.f) value = 1.f;
    target_[index] = value;
    if (smoothed_[index]) moving_ = true;
    else smooth_[index] = value;
    if (index == kAmpMode) {
        const PlayMode m = PlayMode(stepOf(value, 3));
        if (m != mode_) {
            // Voices mean different things in the two kinds of mode; let go of everything
            // rather than leave a note that no key owns.
            allNotesOff();
            mode_ = m;
        }
    }
}

void PolySynth::setPitchBend(float semitones) {
    if (!(semitones == semitones)) return;  // NaN
    bendTarget_ = clamp(semitones, -48.f, 48.f);
    moving_ = true;
}

void PolySynth::setMod(float amount) {
    if (!(amount == amount)) return;
    modTarget_ = clamp(amount, 0.f, 1.f);
    moving_ = true;
}

void PolySynth::setTranspose(float semitones) {
    if (!(semitones == semitones)) return;
    transposeTarget_ = clamp(semitones, -60.f, 60.f);
    moving_ = true;
}

bool PolySynth::glideOn() const { return smooth_[kAmpGlide] > kGlideOff; }

PolySynth::VoicePitch PolySynth::pitchOf(const Slot& s) const {
    VoicePitch p;
    p.note = s.pitch + bend_ + transpose_;
    p.freq = noteToHz(p.note);
    return p;
}

int PolySynth::leadVoice() const {
    int best = -1;
    for (int v = 0; v < kSynthVoices; ++v)
        if (slots_[v].active && (best < 0 || slots_[v].age > slots_[best].age)) best = v;
    return best;
}

// Which voice a new note gets in poly mode.
int PolySynth::pickVoice(int note) const {
    // The same note again: reuse its voice rather than stack two copies.
    for (int v = 0; v < kSynthVoices; ++v)
        if (slots_[v].active && slots_[v].note == note) return v;
    // A free voice, lowest first.
    for (int v = 0; v < kSynthVoices; ++v)
        if (!slots_[v].active) return v;
    // All busy: steal the quietest voice whose key is up...
    int best = -1;
    for (int v = 0; v < kSynthVoices; ++v)
        if (!slots_[v].gate && (best < 0 || slots_[v].amp.level() < slots_[best].amp.level())) best = v;
    if (best >= 0) return best;
    // ...and if every key is still down, the oldest.
    best = 0;
    for (int v = 1; v < kSynthVoices; ++v)
        if (slots_[v].age < slots_[best].age) best = v;
    return best;
}

void PolySynth::start(int v, float gain, bool fromSilence) {
    if (!anyActive()) {
        // Breaking a silence: nothing has been kept up to date while it lasted, and there
        // is no sound to protect from a jump, so bring everything to its target now.
        snapControls();
        updateShared(true);
        onControl(hostClock_);
    }
    Slot& s = slots_[v];
    s.gate = true;
    s.active = true;
    s.age = ++clock_;
    s.gainTarget = gain;
    if (fromSilence) s.gain = gain;  // otherwise the level slides, so a steal cannot click
    s.amp.gateOn();
    voiceStart(v, pitchOf(s), fromSilence);
}

void PolySynth::release(int v) {
    Slot& s = slots_[v];
    s.gate = false;
    s.amp.gateOff();
    voiceRelease(v);
}

void PolySynth::pushHeld(int note) {
    removeHeld(note);
    if (heldCount_ == 16) {  // forget the oldest key
        for (int i = 1; i < 16; ++i) held_[i - 1] = held_[i];
        heldCount_ = 15;
    }
    held_[heldCount_++] = note;
}

void PolySynth::removeHeld(int note) {
    int n = 0;
    for (int i = 0; i < heldCount_; ++i)
        if (held_[i] != note) held_[n++] = held_[i];
    heldCount_ = n;
}

void PolySynth::noteOn(int note, float velocity) {
    note = clamp(note, 0, 127);
    if (!(velocity > 0.f)) {
        noteOff(note);
        return;
    }
    if (velocity > 1.f) velocity = 1.f;
    lastNote_ = (uint8_t)note;

    const float sens = smooth_[kAmpVelocity];
    const float gain = voiceGain_ * ((1.f - sens) + sens * velocity * velocity);
    const bool glide = glideOn();

    if (mode_ == PlayMode::Poly) {
        const int v = pickVoice(note);
        Slot& s = slots_[v];
        const bool fromSilence = !s.active;
        s.note = note;
        // Poly glide: each new note slides in from the one played before it.
        s.pitch = glide && havePrev_ ? lastPitch_ : (float)note;
        start(v, gain, fromSilence);
    } else {
        pushHeld(note);
        Slot& s = slots_[0];
        const bool sounding = s.active;
        const bool tied = s.gate;  // another key is still down
        const bool legato = mode_ == PlayMode::Legato && tied;
        // Mono glides between any two notes; legato only between tied ones. A glide
        // carries on from wherever the pitch is now.
        const bool slide = glide && (mode_ == PlayMode::Mono ? havePrev_ : tied);
        if (!slide) s.pitch = (float)note;
        s.note = note;
        if (legato) s.age = ++clock_;  // same envelopes, same velocity: only the pitch moves
        else start(0, gain, !sounding);
    }
    lastPitch_ = (float)note;
    havePrev_ = true;
}

void PolySynth::noteOff(int note) {
    note = clamp(note, 0, 127);
    if (mode_ == PlayMode::Poly) {
        for (int v = 0; v < kSynthVoices; ++v)
            if (slots_[v].gate && slots_[v].note == note) release(v);
        return;
    }
    removeHeld(note);
    Slot& s = slots_[0];
    if (!s.gate || s.note != note) return;  // not the note that is sounding
    if (heldCount_ > 0) {
        // Fall back to the newest key still down, without retriggering.
        s.note = held_[heldCount_ - 1];
        if (!glideOn()) s.pitch = (float)s.note;
    } else {
        release(0);
    }
}

void PolySynth::allNotesOff() {
    for (int v = 0; v < kSynthVoices; ++v)
        if (slots_[v].gate) release(v);
    heldCount_ = 0;
}

void PolySynth::snapControls() {
    if (!moving_) return;
    for (int i = 0; i < kParamsPerModule; ++i) smooth_[i] = target_[i];
    bend_ = bendTarget_;
    transpose_ = transposeTarget_;
    mod_ = modTarget_;
    moving_ = false;
}

void PolySynth::followControls() {
    if (!moving_) return;  // everything has arrived: the usual case
    bool moving = false;
    for (int i = 0; i < kParamsPerModule; ++i) {
        if (!smoothed_[i]) continue;
        follow(smooth_[i], target_[i], paramCoef_);
        moving = moving || smooth_[i] != target_[i];
    }
    follow(bend_, bendTarget_, bendCoef_);
    follow(transpose_, transposeTarget_, transposeCoef_);
    follow(mod_, modTarget_, modCoef_);
    moving_ = moving || bend_ != bendTarget_ || transpose_ != transposeTarget_ || mod_ != modTarget_;
}

// The amp envelope's coefficients, the glide rate, and the volume, from the smoothed values.
void PolySynth::updateShared(bool snap) {
    // Amp envelope: the times cost a few exp() calls, so only when one has moved.
    const ParamInfo* amp = kAmpPage.main;
    if (smooth_[kAmpAttack] != shapeAttack_ || smooth_[kAmpDecay] != shapeDecay_ || smooth_[kAmpRelease] != shapeRelease_) {
        shapeAttack_ = smooth_[kAmpAttack];
        shapeDecay_ = smooth_[kAmpDecay];
        shapeRelease_ = smooth_[kAmpRelease];
        shapeSustain_ = smooth_[kAmpSustain];
        ampShape_.set(expValue(amp[0], shapeAttack_) * 0.001f, expValue(amp[1], shapeDecay_) * 0.001f, shapeSustain_,
                      expValue(amp[3], shapeRelease_) * 0.001f, sampleRate_);
    } else if (smooth_[kAmpSustain] != shapeSustain_) {
        shapeSustain_ = smooth_[kAmpSustain];
        ampShape_.setSustain(shapeSustain_);
    }

    // Glide: a one-pole slide that covers 95% of the interval in the set time.
    if (smooth_[kAmpGlide] != glideValue_) {
        glideValue_ = smooth_[kAmpGlide];
        const float seconds = expValue(kAmpPage.alt[1], glideValue_) * 0.001f;
        glideCoef_ = followCoef(seconds / 3.f, sampleRate_ / (float)kControlPeriod);
    }

    // Volume, in decibels as displayed, fading to nothing over the bottom 4% of the range.
    const float vol = smooth_[kAmpVolume];
    if (snap || vol != volumeValue_) {
        volumeValue_ = vol;
        const ParamInfo& volInfo = kAmpPage.alt[3];
        const float fade = vol < 0.04f ? vol * 25.f : 1.f;
        const float gain = dbToGain(lerp(volInfo.lo, volInfo.hi, vol)) * fade;
        if (snap) volume_.snap(gain);
        else volume_.setTarget(gain, kControlPeriod);
    }
}

void PolySynth::controlTick(const HostClock& clock) {
    if (!anyActive()) {
        // Silence: controls take effect at once and the engine is left alone. start() does
        // the rest of this work when the next note arrives.
        snapControls();
        return;
    }
    followControls();
    updateShared(false);
    onControl(clock);

    const bool glide = glideOn();
    for (int v = 0; v < kSynthVoices; ++v) {
        Slot& s = slots_[v];
        if (!s.active) continue;
        const float d = (float)s.note - s.pitch;
        if (!glide || std::fabs(d) < 0.001f) s.pitch = (float)s.note;
        else s.pitch += d * glideCoef_;
        voiceControl(v, pitchOf(s));
    }
}

void PolySynth::render(float* left, float* right, int frames, const HostClock& clock) {
    hostClock_ = clock;
    float peak = 0.f;
    int pos = 0;
    while (pos < frames) {
        if (untilTick_ <= 0) {
            controlTick(clock);
            untilTick_ = kControlPeriod;
        }
        const int n = frames - pos < untilTick_ ? frames - pos : untilTick_;

        if (!anyActive()) {
            for (int i = 0; i < n; ++i) left[pos + i] = right[pos + i] = 0.f;
            pos += n;
            untilTick_ -= n;
            continue;
        }

        float mixL[kControlPeriod], mixR[kControlPeriod], raw[kControlPeriod], env[kControlPeriod];
        for (int i = 0; i < n; ++i) mixL[i] = mixR[i] = 0.f;

        for (int v = 0; v < kSynthVoices; ++v) {
            Slot& s = slots_[v];
            if (!s.active) continue;
            // The envelope goes first, because it says how many of these frames the voice
            // has left. The engine is asked for exactly that many, so a voice's state at
            // the end of a note does not depend on where the call boundaries fell.
            Adsr amp = s.amp;
            float gain = s.gain;
            const float gainTarget = s.gainTarget;
            int live = n;
            for (int i = 0; i < n; ++i) {
                gain += (gainTarget - gain) * gainCoef_;
                env[i] = amp.next(ampShape_) * gain;
                if (!amp.active()) {  // the release has finished
                    live = i;
                    break;
                }
            }
            s.amp = amp;
            s.gain = gain;
            if (shapesEnvelope_ && live > 0) shapeEnvelope(v, env, live);
            if (live > 0 && stereoVoices_) {
                float rawR[kControlPeriod];
                voiceRenderStereo(v, raw, rawR, live);
                const float panL = s.panL, panR = s.panR;
                for (int i = 0; i < live; ++i) {
                    mixL[i] += raw[i] * env[i] * panL;
                    mixR[i] += rawR[i] * env[i] * panR;
                }
            } else if (live > 0) {
                voiceRender(v, raw, live);
                const float panL = s.panL, panR = s.panR;
                for (int i = 0; i < live; ++i) {
                    const float x = raw[i] * env[i];
                    mixL[i] += x * panL;
                    mixR[i] += x * panR;
                }
            }
            if (live < n) s.active = s.gate = false;
        }
        if (stereoVoices_) finishMix(mixL, mixR, n);

        for (int i = 0; i < n; ++i) {
            const float g = volume_.next();
            const float l = mixL[i] * g, r = mixR[i] * g;
            left[pos + i] = l;
            right[pos + i] = r;
            const float al = std::fabs(l), ar = std::fabs(r);
            if (al > peak) peak = al;
            if (ar > peak) peak = ar;
        }
        pos += n;
        untilTick_ -= n;
    }
    peak_ = peak;
}

void PolySynth::publish(LiveState& out) const {
    int n = 0;
    for (const Slot& s : slots_)
        if (s.active) ++n;
    out.voices = (uint8_t)n;
    out.lastNote = lastNote_;
    out.level = peak_ < 1.f ? peak_ : 1.f;
}

}  // namespace nr
