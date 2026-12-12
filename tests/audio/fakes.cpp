// SPDX-License-Identifier: GPL-3.0-or-later
#include "fakes.h"

#include <algorithm>
#include <cstring>

namespace nrtest {

namespace {

const PageInfo kSinePages[] = {
    {"engine",
     {param("level", "level", 0.5f), param("tone", "tone", 0.f), kNoParam, kNoParam},
     {kNoParam, kNoParam, kNoParam, kNoParam}},
};
const ModuleInfo kSineInfo = {"test.sine", "Test Sine", ModuleKind::Synth, 1, kSinePages, "A sine. For tests."};
const ModuleInfo kSine2Info = {"test.sine2", "Test Sine 2", ModuleKind::Synth, 1, kSinePages, "The same sine again."};

const PageInfo kGainPages[] = {
    {"gain",
     {param("gain", "gain", 0.5f), kNoParam, kNoParam, kNoParam},
     {kNoParam, kNoParam, kNoParam, kNoParam}},
};
const ModuleInfo kGainInfo = {"test.gain", "Test Gain", ModuleKind::Effect, 1, kGainPages, "Louder or quieter."};

template <typename T>
void forget(std::vector<T*>& list, T* item) {
    list.erase(std::remove(list.begin(), list.end(), item), list.end());
}

}  // namespace

// ---- FakeSine ----

std::atomic<int> FakeSine::alive{0};

std::vector<FakeSine*>& FakeSine::instances() {
    static std::vector<FakeSine*> list;
    return list;
}

const ModuleInfo* FakeSine::moduleInfo() { return &kSineInfo; }

FakeSine::FakeSine() {
    instances().push_back(this);
    ++alive;
}

FakeSine::~FakeSine() {
    forget(instances(), this);
    --alive;
}

void FakeSine::reset() {
    for (Voice& v : voices_) v.note = -1;
    log.add(Logged::Reset, 0, 0.f, blocks);
}

void FakeSine::setParam(int index, float value) {
    if (index == 0) level = value;
    log.add(Logged::Param, index, value, blocks);
}

void FakeSine::noteOn(int note, float velocity) {
    log.add(Logged::On, note, velocity, blocks);
    Voice* use = nullptr;
    for (Voice& v : voices_)
        if (v.note == note) use = &v;
    if (!use)
        for (Voice& v : voices_)
            if (v.note < 0 && !use) use = &v;
    if (!use) use = &voices_[0];
    use->note = note;
    use->velocity = velocity;
    use->phase = 0.25;   // start at the top of the wave, so the first sample is already sound
}

void FakeSine::noteOff(int note) {
    log.add(Logged::Off, note, 0.f, blocks);
    for (Voice& v : voices_)
        if (v.note == note) v.note = -1;
}

void FakeSine::allNotesOff() {
    log.add(Logged::AllOff, 0, 0.f, blocks);
    for (Voice& v : voices_) v.note = -1;
}

void FakeSine::setPitchBend(float semitones) {
    bend = semitones;
    log.add(Logged::Bend, 0, semitones, blocks);
}

void FakeSine::setMod(float amount) { log.add(Logged::Mod, 0, amount, blocks); }

void FakeSine::setTranspose(float semitones) {
    transpose = semitones;
    log.add(Logged::Transpose, 0, semitones, blocks);
}

void FakeSine::render(float* left, float* right, int frames, const HostClock& clock) {
    lastClock = clock;
    for (int i = 0; i < frames; ++i) left[i] = 0.f;
    for (Voice& v : voices_) {
        if (v.note < 0) continue;
        const double hz = 440.0 * std::exp2(((double)v.note - 69.0 + (double)bend + (double)transpose) / 12.0);
        const double inc = hz / rate_;
        const float amp = level * v.velocity * 0.5f;
        double ph = v.phase;
        for (int i = 0; i < frames; ++i) {
            // A parabola per half cycle: close enough to a sine, and its zero crossings are exact.
            const double x = ph < 0.5 ? ph : ph - 1.0;
            left[i] += (float)(8.0 * x * (1.0 - 2.0 * std::fabs(x))) * amp;
            ph += inc;
            if (ph >= 1.0) ph -= 1.0;
        }
        v.phase = ph;
    }
    float pk = 0.f;
    for (int i = 0; i < frames; ++i) {
        right[i] = left[i];
        pk = std::max(pk, std::fabs(left[i]));
    }
    peak_ = pk;
    ++blocks;
}

void FakeSine::publish(LiveState& out) const {
    out.level = peak_;
    uint8_t n = 0;
    for (const Voice& v : voices_)
        if (v.note >= 0) ++n;
    out.voices = n;
    out.v[0] = transpose;
}

// ---- FakeGain ----

std::atomic<int> FakeGain::alive{0};

std::vector<FakeGain*>& FakeGain::instances() {
    static std::vector<FakeGain*> list;
    return list;
}

const ModuleInfo* FakeGain::moduleInfo() { return &kGainInfo; }

FakeGain::FakeGain() {
    instances().push_back(this);
    ++alive;
}

FakeGain::~FakeGain() {
    forget(instances(), this);
    --alive;
}

void FakeGain::setParam(int index, float value) {
    if (index == 0) gain = 2.f * value;
    log.add(Logged::Param, index, value, blocks);
}

void FakeGain::process(float* left, float* right, int frames, const HostClock&) {
    for (int i = 0; i < frames; ++i) {
        left[i] *= gain;
        right[i] *= gain;
    }
    ++blocks;
}

const ModuleRegistry& fakeRegistry() {
    static ModuleRegistry* registry = nullptr;
    if (!registry) {
        registry = new ModuleRegistry;
        registry->addInstrument(&kSineInfo, FakeSine::make);
        registry->addInstrument(&kSine2Info, FakeSine::make);
        registry->addEffect(&kGainInfo, FakeGain::make);
    }
    return *registry;
}

// ---- projects ----

Project emptyProject() {
    Project p;
    auto arr = std::make_shared<Arrangement>();
    for (auto& t : arr->tracks) t = std::make_shared<TrackLane>();
    p.arrangement = arr;
    return p;
}

Arrangement& arrangementOf(Project& p) { return const_cast<Arrangement&>(*p.arrangement); }

TrackLane& laneOf(Project& p, int track) {
    return const_cast<TrackLane&>(*arrangementOf(p).tracks[(size_t)track]);
}

void giveSine(Project& p, int track, const char* id) {
    ModuleState& m = p.sounds[(size_t)track].instrument;
    m.id = id;
    defaultParams(*FakeSine::moduleInfo(), m.params.data());
}

void giveGain(ModuleState& slot, float value) {
    slot.id = "test.gain";
    defaultParams(*FakeGain::moduleInfo(), slot.params.data());
    slot.params[0] = value;
}

Note note(int32_t start, int32_t length, int pitch, int velocity) {
    Note n;
    n.start = start;
    n.length = length;
    n.pitch = (uint8_t)pitch;
    n.velocity = (uint8_t)velocity;
    return n;
}

Clip& addClip(Project& p, int track, int64_t start, int64_t length) {
    auto clip = std::make_shared<Clip>();
    clip->id = p.nextId++;
    clip->start = start;
    clip->length = length;
    Clip* raw = clip.get();
    laneOf(p, track).clips.push_back(clip);
    return *raw;
}

void addRegion(Project& p, int track, TakeId take, int64_t start, int64_t length, int64_t offset,
               float gain, bool reversed) {
    Region r;
    r.id = p.nextId++;
    r.take = take;
    r.start = start;
    r.length = length;
    r.offset = offset;
    r.gain = gain;
    r.reversed = reversed;
    laneOf(p, track).regions.push_back(r);
}

TakeId sineTake(TakeStore& takes, double hz, int64_t frames, float amplitude) {
    std::vector<int16_t> pcm((size_t)frames * 2);
    for (int64_t i = 0; i < frames; ++i) {
        const double v = (double)amplitude * 32767.0 * std::sin(6.283185307179586 * hz * (double)i / kSampleRate);
        pcm[(size_t)i * 2] = pcm[(size_t)i * 2 + 1] = (int16_t)std::lround(v);
    }
    return takes.add(std::move(pcm));
}

TakeId noiseTake(TakeStore& takes, int64_t frames, int amplitude) {
    std::vector<int16_t> pcm((size_t)frames * 2);
    uint32_t s = 12345u;
    for (size_t i = 0; i < pcm.size(); ++i) {
        s = s * 1103515245u + 12345u;
        pcm[i] = (int16_t)((int)((s >> 8) % (uint32_t)(2 * amplitude + 1)) - amplitude);
    }
    return takes.add(std::move(pcm));
}

TakeId steadyTake(TakeStore& takes, int16_t value, int64_t frames) {
    std::vector<int16_t> pcm((size_t)frames * 2, value);
    return takes.add(std::move(pcm));
}

// ---- running and measuring ----

std::vector<float> runEngine(AudioEngine& engine, int64_t frames, int callback) {
    std::vector<float> out((size_t)frames * 2, 0.f);
    int64_t done = 0;
    while (done < frames) {
        const int n = (int)std::min<int64_t>(callback, frames - done);
        AudioThreadScope audio;
        engine.render(out.data() + done * 2, n, nullptr);
        done += n;
    }
    return out;
}

double measureHz(const std::vector<float>& interleaved, int channel, int64_t from, int64_t to) {
    double firstAt = -1.0, lastAt = -1.0;
    int crossings = 0;
    for (int64_t i = from + 1; i < to; ++i) {
        const float a = interleaved[(size_t)(i - 1) * 2 + (size_t)channel];
        const float b = interleaved[(size_t)i * 2 + (size_t)channel];
        if (a < 0.f && b >= 0.f) {
            const double at = (double)(i - 1) + (double)(-a) / (double)(b - a);
            if (firstAt < 0.0) firstAt = at;
            lastAt = at;
            ++crossings;
        }
    }
    if (crossings < 2) return 0.0;
    return (double)(crossings - 1) * kSampleRate / (lastAt - firstAt);
}

float peakOf(const std::vector<float>& interleaved, int64_t from, int64_t to) {
    float pk = 0.f;
    for (int64_t i = from * 2; i < to * 2; ++i) pk = std::max(pk, std::fabs(interleaved[(size_t)i]));
    return pk;
}

int64_t firstSound(const std::vector<float>& interleaved, int64_t from) {
    const int64_t frames = (int64_t)interleaved.size() / 2;
    for (int64_t i = from; i < frames; ++i)
        if (interleaved[(size_t)i * 2] != 0.f || interleaved[(size_t)i * 2 + 1] != 0.f) return i;
    return -1;
}

}  // namespace nrtest
