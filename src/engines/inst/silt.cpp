// SPDX-License-Identifier: GPL-3.0-or-later
#include "engines/inst/silt.h"

#include <cmath>
#include <cstring>

#include "dsp/fastmath.h"

namespace nr {

namespace {

constexpr const char* kTuneLabels[49] = {
    "-24 st", "-23 st", "-22 st", "-21 st", "-20 st", "-19 st", "-18 st", "-17 st", "-16 st", "-15 st",
    "-14 st", "-13 st", "-12 st", "-11 st", "-10 st", "-9 st",  "-8 st",  "-7 st",  "-6 st",  "-5 st",
    "-4 st",  "-3 st",  "-2 st",  "-1 st",  "0 st",   "+1 st",  "+2 st",  "+3 st",  "+4 st",  "+5 st",
    "+6 st",  "+7 st",  "+8 st",  "+9 st",  "+10 st", "+11 st", "+12 st", "+13 st", "+14 st", "+15 st",
    "+16 st", "+17 st", "+18 st", "+19 st", "+20 st", "+21 st", "+22 st", "+23 st", "+24 st"};

// What some grains are moved by: one or two intervals to choose between.
constexpr const char* kIntervalLabels[Silt::kIntervals] = {"off",    "-12",     "+12",     "+-12", "+24",
                                                           "+7",     "+7 +12",  "+5 +12",  "+12 +19"};
struct Interval {
    float a, b;
};
constexpr Interval kIntervalSteps[Silt::kIntervals] = {{0.f, 0.f},  {-12.f, -12.f}, {12.f, 12.f},
                                                       {-12.f, 12.f}, {24.f, 24.f},  {7.f, 7.f},
                                                       {7.f, 12.f}, {5.f, 12.f},    {12.f, 19.f}};

constexpr const char* kClockLabels[Silt::kClocks] = {"free", "1/4", "1/4 t", "1/8", "1/8 t", "1/16", "1/16 t", "1/32", "1/32 t"};
constexpr double kClockBeats[Silt::kClocks] = {0.0, 1.0, 2.0 / 3.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125, 1.0 / 12.0};

constexpr float kMinSizeMs = 10.f, kMaxSizeMs = 1000.f;
constexpr float kMinDensity = 0.25f, kMaxDensity = 8.f;
constexpr float kMinScatterMs = 1.f, kMaxScatterMs = 2000.f;
constexpr float kMaxWaver = 2.f;             // semitones
constexpr float kFrozen = 0.004f;            // scan this close to the middle stands still
constexpr float kEdgeSec = 0.002f;           // the shortest rise or fall of a grain
constexpr float kComeIn = 1.f / 8.f;         // a grain begun part-way comes in over 8 control periods (2.7 ms)
constexpr float kHurry = -1.f / 120.f;       // a taken voice's grains go over 120 (40 ms)
constexpr float kRunOut = 960.f;             // output frames: see segment()
constexpr float kMaxInc = 16.f;              // the fastest read, sample frames per output frame
constexpr float kMinInc = 1.f / 1024.f;
constexpr int kShortest = 64;                // the shortest grain, output frames
constexpr int kMinSample = 48;               // a shorter sample is not worth a grain

constexpr PageInfo kSiltPages[3] = {
    {"engine",
     {selector("sample", "sample", Silt::kSlots, 0),
      param("position", "position", 0.15f, 0.f, 100.f, "%"),
      param("size", "size", 0.65f, kMinSizeMs, kMaxSizeMs, "ms", ParamCurve::Exp),        // 200 ms
      param("density", "density", 0.8f, kMinDensity, kMaxDensity, "", ParamCurve::Exp)},  // 4 at once
     {selector("tune", "tune", 49, 24, kTuneLabels),
      param("scan", "scan", 0.5f, -100.f, 100.f, "%", ParamCurve::Linear, true),
      param("scatter", "scatter", 0.5f, kMinScatterMs, kMaxScatterMs, "ms", ParamCurve::Exp),   // 45 ms; the bottom is off
      param("spread", "spread", 0.6f, 0.f, 100.f, "%")}},
    kAmpPage,
    {"grains",
     {param("waver", "waver", 0.03f, 0.f, kMaxWaver, "st"),
      param("reverse", "reverse", 0.f, 0.f, 100.f, "%"),
      param("shape", "shape", 0.5f, -100.f, 100.f, "%", ParamCurve::Linear, true),
      param("tone", "tone", 1.f, 150.f, 20000.f, "hz", ParamCurve::Exp)},
     {selector("interval", "interval", Silt::kIntervals, 0, kIntervalLabels),
      param("share", "share", 0.4f, 0.f, 100.f, "%"),
      param("timing", "timing", 0.5f, 0.f, 100.f, "%"),
      selector("clock", "clock", Silt::kClocks, 0, kClockLabels)}}};

constexpr ModuleInfo kSiltInfo = {"nami.silt", "Silt", ModuleKind::Synth, 3, kSiltPages,
                                  "Stirs up the bottom and lets it hang there."};

// What each random choice of a grain is for: its own stream of the hash.
enum Choice : uint32_t { kWhere = 1, kPitch = 2, kWay = 3, kPan = 4, kMoved = 5, kWhich = 6, kWhen = 7 };

// A repeatable value in [-1, 1) for grain `k` of a note.
inline float choose(uint32_t seed, uint32_t k, Choice what) {
    return inst::hashNoise(seed + k * 0x9e3779b9u + (uint32_t)what * 0x85ebca6bu);
}

inline float smooth(float x) { return x * x * (3.f - 2.f * x); }

// x folded back into 0..top.
inline double fold(double x, double top) {
    if (!(top > 0.0)) return 0.0;
    if (x < 0.0) x = -x;
    if (x > top) {
        const double turns = x / (2.0 * top);
        x -= 2.0 * top * (double)(int64_t)turns;
        if (x > top) x = 2.0 * top - x;
    }
    return x;
}

}  // namespace

const ModuleInfo& Silt::moduleInfo() { return kSiltInfo; }

SiltData::SiltData() : ModuleData(kSiltInfo.id) {}

Silt::Silt() : PolySynth(kSiltInfo) {
    stereoVoices_ = true;
    voiceGain_ = 0.4f;
    prepare(kSampleRate);
}

void Silt::setData(const ModuleData* data) {
    if (data && data->module && std::strcmp(data->module, kSiltInfo.id) == 0) {
        const SiltData* d = static_cast<const SiltData*>(data);
        pinned_ = d->sample;
        pinnedSlot_ = d->slot;
    } else {
        pinned_ = nullptr;
        pinnedSlot_ = -1;
    }
}

void Silt::onPrepare() {
    const SampleLibrary& lib = sampleLibrary();
    for (int k = 0; k < kSlots; ++k) slots_[k] = lib.at(lib.looseAt(k));
    sizeFor_ = densityFor_ = scatterFor_ = toneFor_ = -1.f;
}

void Silt::onReset() {
    for (Voice& vc : voices_) vc = Voice();
    filt_[0].reset();
    filt_[1].reset();
    notes_ = 0;
    most_ = 0;
}

void Silt::readSelectors() {
    slot_ = stepOf(value(kSample), kSlots);
    tuneRatio_ = semitonesToRatio((float)(stepOf(value(kTune), 49) - 24));
    interval_ = stepOf(value(kInterval), kIntervals);
    clock_ = stepOf(value(kClock), kClocks);
}

void Silt::onControl(const HostClock& clock) {
    const float sr = sampleRate();
    readSelectors();
    if (value(kSize) != sizeFor_) {
        sizeFor_ = value(kSize);
        lenFrames_ = expMap(kMinSizeMs, kMaxSizeMs, sizeFor_) * 0.001f * sr;
    }
    if (value(kDensity) != densityFor_) {
        densityFor_ = value(kDensity);
        density_ = expMap(kMinDensity, kMaxDensity, densityFor_);
    }
    if (value(kScatter) != scatterFor_) {
        scatterFor_ = value(kScatter);
        scatterSec_ = scatterFor_ <= 0.002f ? 0.f : expMap(kMinScatterMs, kMaxScatterMs, scatterFor_) * 0.001f;
    }
    if (clock_ > 0) {
        // As the tape runs: at half speed the grains fall half as often, on the same steps.
        const double bpm = clock.bpm >= 20.0 ? (clock.bpm <= 400.0 ? clock.bpm : 400.0) : 20.0;
        double rate = clock.playing ? std::fabs((double)clock.tapeRate) : 1.0;
        if (!(rate > 0.05)) rate = 1.0;
        period_ = kClockBeats[clock_] * 60.0 / bpm * (double)sr / rate;
    } else {
        period_ = (double)(lenFrames_ / density_);
    }
    const float s = 2.f * value(kScan) - 1.f;
    scan_ = std::fabs(s) < 2.f * kFrozen ? 0.f : s;
    waver_ = value(kWaver) * kMaxWaver;

    // The window: flat (short edges, full between), a bell in the middle, and a pluck (a quick
    // rise and a long fall that drops away sooner and sooner).
    const float shape = 2.f * value(kShape) - 1.f;
    const float edge = clamp(kEdgeSec * sr / lenFrames_, 0.f, 0.5f);
    if (shape <= 0.f) {
        rise_ = fall_ = lerp(0.5f, 0.06f, -shape);
        pluck_ = 0.f;
    } else {
        rise_ = lerp(0.5f, 0.f, shape);
        if (rise_ < edge) rise_ = edge;
        fall_ = 1.f - rise_;
        pluck_ = shape;
    }
    if (rise_ < edge) rise_ = edge;
    if (fall_ < edge) fall_ = edge;
    invRise_ = 1.f / rise_;
    invFall_ = 1.f / fall_;

    if (value(kTone) != toneFor_) {
        toneFor_ = value(kTone);
        // At the very top the filter steps aside altogether.
        if (toneFor_ >= 0.999f) tone_.a = 1.f;
        else tone_.set(expMap(150.f, 20000.f, toneFor_), sr);
    }
    if (leadVoice() < 0) {   // a note is breaking a silence
        filt_[0].reset();
        filt_[1].reset();
    }
}

float Silt::window(float x) const {
    if (x <= 0.f || x >= 1.f) return 0.f;
    if (x < rise_) return smooth(x * invRise_);
    const float left = (1.f - x) * invFall_;
    if (left >= 1.f) return 1.f;
    const float f = smooth(left);
    return pluck_ > 0.f ? f * lerp(1.f, f * f, pluck_) : f;
}

// How loud a grain born now is: see "Loudness" at the top of silt.h.
float Silt::level(const Voice& vc) const {
    float at = (float)((double)lenFrames_ / period_);
    if (at > kMaxDensity) at = kMaxDensity;
    // The window's mean and mean square (its smooth edges: 0.5 and 0.371 of a flat one's; a
    // pluck's fall, cubed at the full: 0.25 and 0.17).
    const float mean = rise_ * 0.5f + fall_ * lerp(0.5f, 0.25f, pluck_) + (1.f - rise_ - fall_);
    const float square = rise_ * 0.371f + fall_ * lerp(0.371f, 0.17f, pluck_) + (1.f - rise_ - fall_);
    // How far two grains in a row are the same sound in step: how much later the second one's
    // sound is than the scan has moved, against a millisecond and a half.
    const float rate = vc.smp ? (float)vc.smp->sampleRate / sampleRate() : 1.f;
    const float slip = std::fabs(vc.inc / rate - scan_) * (float)period_ / sampleRate() + scatterSec_;
    float same = fastExp2(-slip * (1.f / 0.0015f)) * (1.f - clamp(value(kReverse), 0.f, 1.f));
    same *= clamp(1.f - waver_ * 4.f, 0.f, 1.f);
    const float power = lerp(at * square, at * mean * at * mean, same);
    return power > 1.f ? 1.f / std::sqrt(power) : 1.f;
}

float Silt::incOf(const SampleData& smp, const VoicePitch& pitch) const {
    const float inc = (float)smp.sampleRate / sampleRate() * semitonesToRatio(pitch.note - 60.f) * tuneRatio_;
    return clamp(inc, kMinInc, kMaxInc);
}

// Sets a grain up for the next `frames` frames, to the end of the control period.
void Silt::segment(const Voice& vc, Grain& g, int frames) {
    const float inc = g.dir * clamp(g.own ? g.ratio : vc.inc * g.ratio, kMinInc, kMaxInc);
    const float n = (float)frames;
    if (g.fadeStep != 0.f) {
        g.fade += g.fadeStep;
        if (g.fade >= 1.f) {
            g.fade = 1.f;
            g.fadeStep = 0.f;
        }
    }
    const double end = g.pos + (double)(inc * n), low = 1.0, high = (double)(g.frames - 3);
    // Will it still be inside the sample when it is over? If a bend has quickened it so that it will
    // not, it goes out over the last 20 ms before the sample's end.
    const float left = (float)((inc > 0.f ? high - end : end - low) / std::fabs((double)inc));
    if (left < kRunOut && left < (float)(g.len - g.age - frames)) {
        const float edge = left > 0.f ? left * (1.f / kRunOut) : 0.f;
        if (edge < g.edge) g.edge = edge;
    }
    float to = window((float)(g.age + frames) * g.invLen) * (g.fade > 0.f ? g.fade : 0.f) * g.edge;
    if (g.age + frames >= g.len || g.fade <= 0.f) {
        to = 0.f;
        g.last = true;
    }
    // Inside the sample all through this period? And the next, at this speed? If not, it goes now.
    // (A grain that begins part of the way through the period is held inside too: play() works out
    // the frames before its first, which are thrown away.)
    g.tame = end < low || end > high || g.pos < low || g.pos > high || g.from > 0;
    const double further = end + (double)(inc * (float)kControlPeriod);
    if (further < low || further > high) {
        to = 0.f;
        g.last = true;
    }
    g.inc = inc;
    g.w = g.w1;
    g.w1 = to;
    g.dw = (to - g.w) / n;
}

// A grain from frame `from` of the control period on, as if it had begun `age` frames ago.
void Silt::spawn(Voice& vc, int from, int age) {
    const uint32_t k = vc.count++;
    const SampleData* smp = vc.smp;
    if (!smp || smp->frameCount() < kMinSample) return;
    Grain* slot = nullptr;
    int busy = 0;
    for (Grain& g : vc.grains) {
        if (g.on) ++busy;
        else if (!slot) slot = &g;
    }
    if (!slot) return;   // a grain too many: the cloud is thick enough
    if (busy + 1 > most_) most_ = busy + 1;

    Grain g;
    const float stir = mod();   // the PLAY stick stirs: wider, and a little less sure of its pitch
    float st = (waver_ + 0.15f * stir) * choose(vc.seed, k, kPitch);
    if (interval_ > 0 && 0.5f * (choose(vc.seed, k, kMoved) + 1.f) < value(kShare))
        st += choose(vc.seed, k, kWhich) < 0.f ? kIntervalSteps[interval_].a : kIntervalSteps[interval_].b;
    g.ratio = st != 0.f ? semitonesToRatio(st) : 1.f;
    const float inc = clamp(vc.inc * g.ratio, kMinInc, kMaxInc);

    // How long, and where: all of it inside the sample. (Two control periods to spare, so that a
    // grain at its own pitch never meets segment()'s end-of-sample fade.)
    float len = lenFrames_;
    const float most = (float)(8.0 * period_);
    if (len > most) len = most;
    if (len < (float)kShortest) len = (float)kShortest;
    const double room = (double)(smp->frameCount() - 5) - (double)(inc * (float)(2 * kControlPeriod));
    double span = (double)(len * inc);
    if (span > room) {
        span = room > 1.0 ? room : 1.0;
        len = (float)(span / (double)inc);
    }
    g.len = (int)len;
    if (g.len < 1) g.len = 1;
    if (age >= g.len) return;
    g.invLen = 1.f / (float)g.len;
    const double top = room > span ? room - span : 0.0;
    double at = (double)clamp(value(kPosition), 0.f, 1.f) * top + vc.head;
    if (vc.head != 0.0 && top > 0.0) {   // scanning goes round
        const double turns = at / top;
        const int64_t whole = (int64_t)turns;
        at -= top * (double)(turns < (double)whole ? whole - 1 : whole);
    }
    const float reach = (scatterSec_ + 0.3f * stir) * (float)smp->sampleRate;
    if (reach > 0.f) at += (double)(reach * choose(vc.seed, k, kWhere));
    at = fold(at, top) + 1.0;
    const bool back = 0.5f * (choose(vc.seed, k, kWay) + 1.f) < value(kReverse);
    g.dir = back ? -1.f : 1.f;
    g.pos = (back ? at + span + (double)(inc * (float)kControlPeriod) : at) + (double)(g.dir * inc) * (double)age;

    // Which side.
    const int channel = smp->channels == 2 ? (int)(k & 1u) : 0;
    float pan = choose(vc.seed, k, kPan);
    if (smp->channels == 2) pan = (channel ? 0.7f : -0.7f) + 0.3f * pan;
    const float angle = (clamp(value(kSpread), 0.f, 1.f) * pan + 1.f) * 0.125f;   // in turns, 0..0.25
    const float gain = 1.41421356f * level(vc);
    g.gl = gain * fastSin01(0.25f - angle);
    g.gr = gain * fastSin01(angle);

    g.data = smp->frames.data() + channel;
    g.stride = smp->channels == 2 ? 2 : 1;
    g.frames = smp->frameCount();
    g.from = from;
    g.age = age;
    g.on = true;
    if (age > 0) {
        g.fade = 0.f;
        g.fadeStep = kComeIn;
    }
    segment(vc, g, kControlPeriod - from);
    *slot = g;
}

// Output frames from grain k's start to the next one's.
double Silt::wait(const Voice& vc, uint32_t k) const {
    const double uneven = (double)(0.9f * value(kTiming) * choose(vc.seed, k, kWhen));
    const double t = period_ * (1.0 + uneven);
    return t > 1.0 ? t : 1.0;
}

// The note's first frame: its seed, and the cloud as it would be if it had been there a while.
void Silt::begin(Voice& vc, int from) {
    const HostClock& c = hostClock();
    uint32_t when;
    if (c.playing) {
        // The nearest eighth of a beat: a block that starts a hair before the note's own place
        // or after it, as the tape's speed wavers, gives the same one.
        const double x = c.beat * 8.0 + 0.5;
        int64_t slot = (int64_t)x;
        if ((double)slot > x) --slot;
        when = (uint32_t)(uint64_t)slot;
    } else {
        when = 0x51170000u + notes_;
    }
    ++notes_;
    vc.seed = when * 0x3b1f9c27u + (uint32_t)(vc.note + 1) * 0x7a3d5e1bu;
    vc.count = 0;
    vc.head = 0.0;
    vc.fresh = false;
    if (clock_ == 0) {
        const int already = (int)((double)lenFrames_ / period_ + 0.999) - 1;
        for (int i = already < 8 ? already : 8; i >= 1; --i) spawn(vc, from, (int)((double)i * period_));
    }
    vc.next = 0.0;
}

void Silt::voiceStart(int v, const VoicePitch& pitch, bool fromSilence) {
    Voice& vc = voices_[v];
    readSelectors();
    if (fromSilence) {
        for (Grain& g : vc.grains) g.on = false;
    } else {
        // The voice's old grains go on at the pitch they had, and are soon gone.
        for (Grain& g : vc.grains) {
            if (!g.on) continue;
            if (!g.own) {
                g.ratio = std::fabs(g.inc);
                g.own = true;
            }
            g.fadeStep = kHurry;
        }
    }
    vc.smp = slotSample(slot_);
    vc.note = (int)(pitch.note + 0.5f);
    vc.inc = vc.smp ? incOf(*vc.smp, pitch) : 1.f;
    vc.fresh = true;
}

void Silt::voiceControl(int v, const VoicePitch& pitch) {
    Voice& vc = voices_[v];
    if (vc.smp) {
        vc.inc = incOf(*vc.smp, pitch);
        if (!vc.fresh) {
            vc.head += (double)scan_ * (double)kControlPeriod * (double)vc.smp->sampleRate / (double)sampleRate();
            // Kept within the sample's length, so it never grows without end.
            const double all = (double)vc.smp->frameCount();
            if (vc.head > all) vc.head -= all;
            else if (vc.head < -all) vc.head += all;
        }
    }
    for (Grain& g : vc.grains) {
        if (!g.on) continue;
        if (g.last) {
            g.on = false;
            continue;
        }
        const int done = kControlPeriod - g.from;
        g.pos += (double)(g.inc * (float)done);
        g.age += done;
        g.from = 0;
        segment(vc, g, kControlPeriod);
    }
}

// Frames [from, from + n) of the control period, added to left and right. The whole period is
// worked out whichever of it is wanted, in short loops of a fixed length over plain arrays: that is
// what the compiler can do four frames at a time, and it makes the numbers the same however the
// period was cut up. (Most of the time all of it is wanted: the host asks for whole periods.)
void Silt::play(const Grain& g, int from, int n, float* left, float* right) {
    constexpr int N = kControlPeriod;
    float t[N], a[N], b[N], c[N], d[N], y[N];
    int32_t at[N];
    // Frame k is at pos + inc * (k - g.from); counted from a whole place at or below all of them.
    const float inc = g.inc;
    const double first = g.pos - (double)(inc * (float)g.from), last = first + (double)(inc * (float)N);
    const double low = inc < 0.f ? last : first;
    int base = (int)low;
    if ((double)base > low) --base;
    const float x0 = (float)(first - (double)base);
    for (int k = 0; k < N; ++k) {
        const float x = x0 + inc * (float)k;
        at[k] = (int32_t)x;
        t[k] = x - (float)at[k];
    }
    if (g.tame) {
        const int most = g.frames - 3;
        for (int k = 0; k < N; ++k) {
            const float* q = g.data + clamp(base + at[k], 1, most) * g.stride;
            a[k] = q[-g.stride];
            b[k] = q[0];
            c[k] = q[g.stride];
            d[k] = q[2 * g.stride];
        }
    } else if (g.stride == 1) {
        const float* p = g.data + base;
        for (int k = 0; k < N; ++k) {
            const float* q = p + at[k];
            a[k] = q[-1];
            b[k] = q[0];
            c[k] = q[1];
            d[k] = q[2];
        }
    } else {
        const float* p = g.data + 2 * (ptrdiff_t)base;
        for (int k = 0; k < N; ++k) {
            const float* q = p + 2 * at[k];
            a[k] = q[-2];
            b[k] = q[0];
            c[k] = q[2];
            d[k] = q[4];
        }
    }
    const float w0 = g.w - g.dw * (float)g.from, dw = g.dw;
    for (int k = 0; k < N; ++k) {
        // Four-point Hermite interpolation (dsp/delay.h, hermite4), times the window.
        const float c1 = 0.5f * (c[k] - a[k]);
        const float c2 = a[k] - 2.5f * b[k] + 2.f * c[k] - 0.5f * d[k];
        const float c3 = 0.5f * (d[k] - a[k]) + 1.5f * (b[k] - c[k]);
        y[k] = (((c3 * t[k] + c2) * t[k] + c1) * t[k] + b[k]) * (w0 + dw * (float)k);
    }
    const float gl = g.gl, gr = g.gr;
    if (n == N) {
        for (int k = 0; k < N; ++k) left[k] += y[k] * gl;
        for (int k = 0; k < N; ++k) right[k] += y[k] * gr;
        return;
    }
    for (int k = 0; k < n; ++k) {
        left[k] += y[from + k] * gl;
        right[k] += y[from + k] * gr;
    }
}

void Silt::voiceRenderStereo(int v, float* left, float* right, int n) {
    Voice& vc = voices_[v];
    const int start = kControlPeriod - framesToTick();   // where in the control period this piece is
    for (int i = 0; i < n; ++i) left[i] = right[i] = 0.f;
    if (vc.fresh) begin(vc, start);
    // The grains that begin in this piece.
    while (vc.next < (double)n) {
        const uint32_t k = vc.count;
        spawn(vc, start + (int)vc.next, 0);
        vc.next += wait(vc, k);
    }
    vc.next -= (double)n;
    for (const Grain& g : vc.grains) {
        if (!g.on || g.from >= start + n) continue;
        const int from = g.from > start ? g.from : start;
        play(g, from, start + n - from, left + (from - start), right + (from - start));
    }
}

void Silt::voiceRender(int, float* out, int n) {   // never called: stereoVoices_ is on
    for (int i = 0; i < n; ++i) out[i] = 0.f;
}

void Silt::finishMix(float* left, float* right, int n) {
    if (tone_.a >= 1.f) return;
    inst::LowPass2 l = filt_[0], r = filt_[1];
    const inst::OnePoleCoef tone = tone_;
    for (int i = 0; i < n; ++i) {
        left[i] = l.run(tone, left[i]);
        right[i] = r.run(tone, right[i]);
    }
    filt_[0] = l;
    filt_[1] = r;
}

int Silt::grainsSounding() const {
    int n = 0;
    for (int v = 0; v < kSynthVoices; ++v)
        if (voiceActive(v))
            for (const Grain& g : voices_[v].grains)
                if (g.on) ++n;
    return n;
}

void Silt::publish(LiveState& out) const {
    PolySynth::publish(out);
    for (int i = 0; i < kLiveGrainCount; ++i) out.v[kLiveGrains + i] = -1.f;
    const int slot = stepOf(value(kSample), kSlots);
    out.v[kLiveSlot] = (float)slot / (float)(kSlots - 1);
    const SampleData* smp = slotSample(slot);
    const float position = clamp(value(kPosition), 0.f, 1.f);
    out.v[kLiveHead] = position;
    if (!smp || smp->frameCount() < kMinSample) {
        out.v[kLiveLoaded] = 0.f;
        for (float& s : out.scope) s = 0.f;
        return;
    }
    out.v[kLiveLoaded] = 1.f;
    for (int k = 0; k < 128; ++k) out.scope[k] = clamp(smp->outline[k], 0.f, 1.f);
    const int lead = leadVoice();
    if (lead < 0) return;
    const Voice& newest = voices_[lead];
    if (newest.smp && newest.head != 0.0) {
        float at = position + (float)(newest.head / (double)newest.smp->frameCount());
        at -= std::floor(at);
        out.v[kLiveHead] = clamp(at, 0.f, 1.f);
    }
    int shown = 0;
    for (int i = 0; i < kSynthVoices && shown < kLiveGrainCount; ++i) {
        const int v = (lead + i) % kSynthVoices;
        if (!voiceActive(v)) continue;
        for (const Grain& g : voices_[v].grains) {
            if (!g.on || shown >= kLiveGrainCount) continue;
            const float where = clamp((float)(g.pos / (double)g.frames), 0.f, 0.999f);
            out.v[kLiveGrains + shown++] = std::floor(1000.f * where) + 0.98f * clamp(g.w * voiceLevel(v), 0.f, 1.f) +
                                           (g.dir < 0.f ? 2000.f : 0.f);
        }
    }
}

}  // namespace nr
