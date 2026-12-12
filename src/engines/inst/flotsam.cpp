// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/inst/flotsam.h"

#include <cmath>
#include <cstring>

#include "dsp/delay.h"
#include "dsp/fastmath.h"
#include "engines/registry.h"

namespace nr {

namespace {

constexpr const char* kTuneLabels[49] = {
    "-24 st", "-23 st", "-22 st", "-21 st", "-20 st", "-19 st", "-18 st", "-17 st", "-16 st", "-15 st",
    "-14 st", "-13 st", "-12 st", "-11 st", "-10 st", "-9 st",  "-8 st",  "-7 st",  "-6 st",  "-5 st",
    "-4 st",  "-3 st",  "-2 st",  "-1 st",  "0 st",   "+1 st",  "+2 st",  "+3 st",  "+4 st",  "+5 st",
    "+6 st",  "+7 st",  "+8 st",  "+9 st",  "+10 st", "+11 st", "+12 st", "+13 st", "+14 st", "+15 st",
    "+16 st", "+17 st", "+18 st", "+19 st", "+20 st", "+21 st", "+22 st", "+23 st", "+24 st"};
constexpr const char* kOffOn[2] = {"off", "on"};
constexpr const char* kBitsLabels[9] = {"off", "12", "10", "8", "6", "5", "4", "3", "2"};
constexpr int kBitsSteps[9] = {0, 12, 10, 8, 6, 5, 4, 3, 2};
constexpr const char* kChopLabels[3] = {"off", "8", "16"};

constexpr PageInfo kFlotsamPages[3] = {
    {"pad",
     {selector("pad", "pad", 16, 0), selector("sample", "sample", 2, 0), param("start", "start", 0.f, 0.f, 100.f, "%"),
      param("end", "end", 1.f, 0.f, 100.f, "%")},
     {selector("tune", "tune", 49, 24, kTuneLabels), param("level", "level", 0.8f, -24.f, 6.f, "db"),
      param("pan", "pan", 0.5f, -100.f, 100.f, "", ParamCurve::Linear, true), selector("reverse", "reverse", 2, 0, kOffOn)}},
    {"lo-fi",
     {param("rate", "rate", 0.f, 48000.f, 1000.f, "hz", ParamCurve::Exp), selector("bits", "bits", 9, 0, kBitsLabels),
      param("decay", "decay", 1.f, 20.f, 4000.f, "ms", ParamCurve::Exp), kNoParam},
     {kNoParam, kNoParam, kNoParam, kNoParam}},
    {"kit",
     {selector("kit", "kit", 2, 0), selector("chop", "chop", 3, 0, kChopLabels),
      param("tone", "tone", 1.f, 150.f, 20000.f, "hz", ParamCurve::Exp), param("volume", "volume", 0.889f, -48.f, 6.f, "db")},
     {param("pitch", "pitch", 0.5f, -12.f, 12.f, "st", ParamCurve::Linear, true), param("drive", "drive", 0.f, 0.f, 100.f, "%"),
      selector("choke", "choke", 2, 0, kOffOn), kNoParam}}};

// The pads are named by the samples on them, which the host knows (ui/sound/kit_ui.h).
const char* flotsamPadName(int, const float*) { return nullptr; }

constexpr ModuleInfo kFlotsamInfo = {"nami.flotsam", "Flotsam",     ModuleKind::Drum, 3, kFlotsamPages,
                                     "Sixteen pads of whatever the tide left.", flotsamPadName, Flotsam::kHostCells};

constexpr float kRetrigFadeSec = 0.003f;  // a retriggered pad's old sound fades out over this
constexpr float kChokeFadeSec = 0.008f;   // a choked pad fades out over this
constexpr float kFadeInSec = 0.0005f;     // a stretch starting inside the sample fades in over this
constexpr float kEdgeSec = 0.002f;        // and every stretch fades out over its last 2 ms
constexpr float kPitchSec = 0.005f;       // the kit's pitch glides with this time constant
constexpr float kEndEnv = 1e-4f;          // a decaying pad below this has finished
constexpr double kMinStretch = 32.0;      // shortest stretch, frames

// One frame of a sample at a fractional position, Hermite interpolated; silence outside it.
inline void readFrame(const SampleData& s, double pos, float& left, float& right) {
    const int frames = s.frameCount();
    int i = (int)pos;
    if ((double)i > pos) --i;
    const float t = (float)(pos - (double)i);
    const float* d = s.frames.data();
    if (s.channels == 1) {
        if (i >= 1 && i + 2 < frames) {
            left = right = hermite4(d[i - 1], d[i], d[i + 1], d[i + 2], t);
            return;
        }
        float y[4];
        for (int k = 0; k < 4; ++k) {
            const int j = i - 1 + k;
            y[k] = j >= 0 && j < frames ? d[j] : 0.f;
        }
        left = right = hermite4(y[0], y[1], y[2], y[3], t);
        return;
    }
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

}  // namespace

FlotsamData::FlotsamData() : ModuleData(kFlotsamInfo.id) {}

const ModuleInfo& Flotsam::moduleInfo() { return kFlotsamInfo; }
const ModuleInfo& Flotsam::info() const { return kFlotsamInfo; }

float Flotsam::tuneSemitones(float v) { return (float)(stepOf(v, 49) - 24); }
float Flotsam::levelDb(float v) { return -24.f + 30.f * clamp(v, 0.f, 1.f); }
float Flotsam::decaySeconds(float v) { return 0.001f * expMap(20.f, 4000.f, clamp(v, 0.f, 1.f)); }
float Flotsam::rateHz(float v) { return expMap(48000.f, 1000.f, clamp(v, 0.f, 1.f)); }
int Flotsam::bits(float v) { return kBitsSteps[stepOf(v, 9)]; }

FlotsamPad Flotsam::padFrom(const SampleData* sample, const float* v) {
    FlotsamPad p;
    if (!sample || sample->frameCount() < 1 || sample->sampleRate <= 0) return p;
    const double frames = (double)sample->frameCount();
    double a = clamp((double)v[0], 0.0, 1.0) * frames, b = clamp((double)v[1], 0.0, 1.0) * frames;
    if (b < a) std::swap(a, b);
    const double least = kMinStretch < frames ? kMinStretch : frames;
    if (b - a < least) {
        b = a + least;
        if (b > frames) {
            b = frames;
            a = frames - least;
        }
    }
    p.sample = sample;
    p.start = a;
    p.end = b;
    p.ratio = (float)sample->sampleRate / (float)kSampleRate * semitonesToRatio(tuneSemitones(v[2]));
    const float gain = dbToGain(levelDb(v[3]));
    const float pan = clamp(v[4], 0.f, 1.f);
    // A balance: the centre is unity on both sides, a hard pan silences the other side.
    p.gainL = gain * (pan <= 0.5f ? 1.f : 2.f * (1.f - pan));
    p.gainR = gain * (pan >= 0.5f ? 1.f : 2.f * pan);
    p.reverse = v[5] >= 0.5f;
    p.decay = v[6] >= 0.999f ? 1.f : inst::decay60(decaySeconds(v[6]), (float)kSampleRate);
    p.holdInc = v[7] <= 0.0005f ? 0.f : rateHz(v[7]) / (float)kSampleRate;
    const int n = bits(v[8]);
    p.quant = n > 0 ? std::ldexp(1.f, 1 - n) : 0.f;
    return p;
}

const float* Flotsam::padDefaults() {
    // start, end, tune (0 st), level (0 dB), pan, reverse, decay (off), rate (off), bits (off)
    static const float kDefaults[9] = {0.f, 1.f, 0.5f, 0.8f, 0.5f, 0.f, 1.f, 0.f, 0.f};
    return kDefaults;
}

void Flotsam::defaultSamples(int out[16]) {
    // Off the audio thread, maybe on a worker (a print): the library's own copy of the kit.
    const SampleLibrary& lib = sampleLibrary();
    for (int p = 0; p < kPads; ++p) out[p] = -1;
    KitFolder k;
    if (lib.kitCopy(0, &k)) {
        for (int p = 0; p < k.count && p < kPads; ++p) out[p] = k.members[p];
        return;
    }
    for (int p = 0; p < kPads && p < lib.count(); ++p) out[p] = p;
}

Flotsam::Flotsam() {
    defaultParams(kFlotsamInfo, params_);
    for (int i = 0; i < kBlock; ++i) rbuf_[i] = 1.f;
    prepare(kSampleRate);
}

void Flotsam::prepare(double sampleRate) {
    sr_ = (float)sampleRate;
    // The default kit, for a sound that has none.
    if (data_ == fallback_.get()) data_ = nullptr;
    fallback_.reset(new FlotsamData);
    int samples[kPads];
    defaultSamples(samples);
    for (int p = 0; p < kPads; ++p) {
        fallback_->keep[p] = sampleLibrary().at(samples[p]);
        fallback_->pads[p] = padFrom(fallback_->keep[p].get(), padDefaults());
    }
    if (!data_) data_ = fallback_.get();
    ratioCoef_ = inst::followCoef(kPitchSec, sr_);
    edgeOut_ = kEdgeSec * sr_;
    toneValue_ = volumeValue_ = -1.f;
    for (int i = 0; i < kParamsPerModule; ++i) setParam(i, params_[i]);
    reset();
}

void Flotsam::reset() {
    for (int p = 0; p < kPads; ++p) {
        main_[p] = Voice();
        tail_[p] = Voice();
    }
    ratio_ = ratioTarget_;
    lpL_.reset();
    lpR_.reset();
    volume_.snap(volume_.target());
    peak_ = 0.f;
}

void Flotsam::setParam(int index, float value) {
    if (index < 0 || index >= kParamsPerModule) return;
    value = clamp(value, 0.f, 1.f);
    params_[index] = value;
    switch (index) {
    case kPad: shown_ = stepOf(value, kPads); break;   // only for what publish() shows
    case kTone:
        if (value != toneValue_) {
            toneValue_ = value;
            if (value >= 0.999f) tone_.a = 1.f;   // at the top the filter steps aside
            else tone_.set(expMap(150.f, 20000.f, value), sr_);
        }
        break;
    case kVolume:
        if (value != volumeValue_) {
            const bool first = volumeValue_ < 0.f;
            volumeValue_ = value;
            const float fade = value < 0.04f ? value * 25.f : 1.f;
            const float gain = dbToGain(-48.f + 54.f * value) * fade;
            if (first) volume_.snap(gain);
            else volume_.setTarget(gain, kBlock);
        }
        break;
    case kPitch:
        pitchSemis_ = -12.f + 24.f * value;
        ratioTarget_ = semitonesToRatio(pitchSemis_ + bend_ + transpose_);
        break;
    case kDrive: drive_ = value; break;
    case kChoke: choke_ = stepOf(value, 2) == 1; break;
    default: break;   // the pad cells are the host's: their values come with setData()
    }
}

void Flotsam::setPitchBend(float semitones) {
    bend_ = semitones;
    ratioTarget_ = semitonesToRatio(pitchSemis_ + bend_ + transpose_);
}

void Flotsam::setTranspose(float semitones) {
    transpose_ = semitones;
    ratioTarget_ = semitonesToRatio(pitchSemis_ + bend_ + transpose_);
}

void Flotsam::setData(const ModuleData* data) {
    data_ = data && data->module && std::strcmp(data->module, kFlotsamInfo.id) == 0
                ? static_cast<const FlotsamData*>(data)
                : fallback_.get();
}

void Flotsam::toTail(int pad, float seconds) {
    Voice& m = main_[pad];
    if (!m.on) return;
    Voice& t = tail_[pad];
    t = m;
    t.tailLeft = (int)(seconds * sr_);
    if (t.tailLeft < 1) t.tailLeft = 1;
    t.tailStep = t.tail / (float)t.tailLeft;
    m.on = false;
}

void Flotsam::startVoice(int pad, float velocity) {
    const FlotsamPad& p = data_->pads[pad];
    if (choke_)
        for (int q = 0; q < kPads; ++q)
            if (q != pad) toTail(q, kChokeFadeSec);
    toTail(pad, kRetrigFadeSec);
    if (!p.sample) return;
    Voice& v = main_[pad];
    v = Voice();
    v.on = true;
    v.pad = p;
    v.dir = p.reverse ? -1 : 1;
    v.pos = p.reverse ? p.end - 1.0 : p.start;
    if (v.pos < p.start) v.pos = p.start;
    const float vel = clamp(velocity, 0.f, 1.f);
    v.gain = vel * vel;
    // A stretch that starts inside the sample (a slice) fades in, so it does not click.
    const bool inside = p.reverse ? p.end < (double)p.sample->frameCount() : p.start > 0.0;
    if (inside) {
        v.fadeIn = 0.f;
        v.fadeInStep = 1.f / (kFadeInSec * sr_);
    }
    v.light = v.gain;
}

void Flotsam::noteOn(int note, float velocity) {
    const int pad = note - kFirstNote;
    if (pad < 0 || pad >= kPads || velocity <= 0.f) return;
    lastNote_ = (uint8_t)note;
    if (data_) startVoice(pad, velocity);
}

bool Flotsam::runVoice(Voice& v, float* left, float* right, int n) {
    const SampleData& smp = *v.pad.sample;
    const double S = v.pad.start, E = v.pad.end;
    const float gl = v.pad.gainL, gr = v.pad.gainR, decay = v.pad.decay;
    const float holdInc = v.pad.holdInc, q = v.pad.quant, invQ = q > 0.f ? 1.f / q : 0.f;
    const float ratio = v.pad.ratio, invEdge = 1.f / edgeOut_;
    for (int i = 0; i < n; ++i) {
        float l, r;
        readFrame(smp, v.pos, l, r);
        if (holdInc > 0.f) {
            v.holdPhase += holdInc;
            if (v.holdPhase >= 1.f) {
                v.holdPhase -= 1.f;
                v.holdL = l;
                v.holdR = r;
            }
            l = v.holdL;
            r = v.holdR;
        }
        if (q > 0.f) {
            l = std::floor(l * invQ + 0.5f) * q;
            r = std::floor(r * invQ + 0.5f) * q;
        }
        const float inc = ratio * rbuf_[i];
        // The last 2 ms of the stretch fade out, measured in output frames at the speed now.
        const float toEnd = (float)(v.dir > 0 ? E - v.pos : v.pos - S) / inc;
        const float edge = toEnd < edgeOut_ ? (toEnd > 0.f ? toEnd * invEdge : 0.f) : 1.f;
        const float g = v.gain * v.env * v.fadeIn * v.tail * edge;
        left[i] += l * g * gl;
        right[i] += r * g * gr;
        v.pos += (double)(inc * (float)v.dir);
        v.env *= decay;
        if (v.fadeIn < 1.f) {
            v.fadeIn += v.fadeInStep;
            if (v.fadeIn > 1.f) v.fadeIn = 1.f;
        }
        if (v.tailLeft > 0) {
            v.tail -= v.tailStep;
            if (--v.tailLeft == 0) return false;
        }
        if (v.dir > 0 ? v.pos >= E : v.pos < S) return false;
        if (v.env < kEndEnv) return false;
    }
    v.light = v.gain * v.env * v.tail;
    return true;
}

void Flotsam::render(float* left, float* right, int frames, const HostClock&) {
    for (int i = 0; i < frames; ++i) {
        left[i] = right[i] = 0.f;
        ratio_ += (ratioTarget_ - ratio_) * ratioCoef_;
        rbuf_[i] = ratio_;
    }
    for (int p = 0; p < kPads; ++p) {
        if (main_[p].on && !runVoice(main_[p], left, right, frames)) main_[p].on = false;
        if (tail_[p].on && !runVoice(tail_[p], left, right, frames)) tail_[p].on = false;
    }
    const inst::OnePoleCoef tone = tone_;
    if (tone.a < 1.f) {
        for (int i = 0; i < frames; ++i) {
            left[i] = lpL_.run(tone, left[i]);
            right[i] = lpR_.run(tone, right[i]);
        }
    }
    if (drive_ > 0.0005f) {
        const float k = 1.f + 5.f * drive_, out = 1.f / std::sqrt(k);
        for (int i = 0; i < frames; ++i) {
            left[i] = softClip(left[i] * k) * out;
            right[i] = softClip(right[i] * k) * out;
        }
    }
    float peak = 0.f;
    for (int i = 0; i < frames; ++i) {
        const float g = volume_.next();
        left[i] *= g;
        right[i] *= g;
        const float a = std::fabs(left[i]), b = std::fabs(right[i]);
        if (a > peak) peak = a;
        if (b > peak) peak = b;
    }
    peak_ = peak;
}

void Flotsam::publish(LiveState& out) const {
    int voices = 0;
    for (int p = 0; p < kPads; ++p) {
        float light = 0.f;
        if (main_[p].on) {
            light = main_[p].light;
            ++voices;
        }
        if (tail_[p].on && tail_[p].light > light) light = tail_[p].light;
        out.v[p] = clamp(light, 0.f, 1.f);
        const Voice& v = main_[p];
        const int frames = v.on && v.pad.sample ? v.pad.sample->frameCount() : 0;
        const bool loaded = data_ && data_->pads[p].sample;
        out.scope[kOutline + p] = frames > 0 ? clamp((float)(v.pos / (double)frames), 0.f, 1.f) : (loaded ? -0.5f : -1.f);
    }
    const SampleData* shown = data_ ? data_->pads[shown_].sample : nullptr;
    for (int k = 0; k < kOutline; ++k) {
        float o = 0.f;
        if (shown) {
            const int a = k * kSampleOutlinePoints / kOutline, b = (k + 1) * kSampleOutlinePoints / kOutline;
            for (int j = a; j < b || j == a; ++j) o = std::fmax(o, shown->outline[j < kSampleOutlinePoints ? j : kSampleOutlinePoints - 1]);
        }
        out.scope[k] = clamp(o, 0.f, 1.f);
    }
    out.level = peak_ < 1.f ? peak_ : 1.f;
    out.voices = (uint8_t)voices;
    out.lastNote = lastNote_;
}

}  // namespace nr
