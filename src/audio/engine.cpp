// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/engine.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "audio/performer.h"
#include "audio/spsc.h"

#if defined(__linux__)
#include <sched.h>
#include <time.h>
#endif

namespace nr {

namespace {

struct Msg {
    enum Type : uint8_t {
        Snapshot, Param, SetStrip, MasterLevel, NoteOn, NoteOff, Bend, Mod,
        Play, Stop, Locate, Rate, Metronome, Panic, Scrub, CountIn,
        PerformSet, PerformNotes, Tap, HoldParam, LetParam, PhraseRecord
    };
    Type type = Play;
    int8_t track = 0;
    int8_t slot = 0;
    int16_t index = 0;
    float value = 0.f;
    int64_t frame = 0;
    SnapshotPacket* packet = nullptr;
    Strip strip;
    // PerformSet and PerformNotes (audio/performer.h).
    PerformSettings perform;
    uint8_t notes[LivePerformer::kMaxHeld] = {};
    bool strike = false;
};

const int kPublishEveryBlocks = 8;                 // module scenes refresh at most this often
const uint32_t kTapQueueBlocks = 4096;             // 5.5 s of blocks for a recording straight to tape
const int64_t kWorstWindowFrames = kSampleRate;    // the worst-case load looks back one to two seconds

// For the log line about a late callback: where the calling thread is, and its own processor
// time so far. Two cheap system calls each; nothing that can block.
inline int cpuNow() {
#if defined(__linux__)
    return sched_getcpu();
#else
    return -1;
#endif
}

inline double ownCpuSeconds() {
#if defined(__linux__)
    timespec ts;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0) return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
#endif
    return 0.0;
}

bool packetSwaps(const SnapshotPacket& p) {
    bool any = p.swapMasterFx || p.swapSendFx[0] || p.swapSendFx[1];
    for (int t = 0; t < kTracks; ++t)
        any = any || p.swapInstrument[t] || p.swapFx[t][0] || p.swapFx[t][1] || p.swapMod[t] || p.swapModB[t];
    return any;
}

}  // namespace

const char* engineWorkText(uint32_t work, char* buf, int bufSize) {
    static const char* const kNames[8] = {"snapshot", "swap", "param", "notes", "transport", "locate", "scrub", "panic"};
    if (!buf || bufSize <= 0) return "";
    buf[0] = '\0';
    int at = 0;
    for (int i = 0; i < 8; ++i) {
        if (!(work & (1u << i))) continue;
        const int n = std::snprintf(buf + at, (size_t)(bufSize - at), "%s%s", at > 0 ? ", " : "", kNames[i]);
        if (n < 0 || n >= bufSize - at) break;
        at += n;
    }
    if (at == 0) std::snprintf(buf, (size_t)bufSize, "nothing but rendering");
    return buf;
}

struct AudioEngine::Impl {
    explicit Impl(const ModuleRegistry& r) : registry(r), commands(2048), garbage(256), events(1024), phrases(4), incidents(16) {}

    const ModuleRegistry& registry;
    Renderer renderer;
    RenderPool pool;                         // the extra render threads, if any were asked for
    std::atomic<bool> profiling{false};
    LivePerformer performer;                 // audio thread: strums and arpeggios
    SpscQueue<Msg> commands;                 // control -> audio
    SpscQueue<SnapshotPacket*> garbage;      // audio -> control
    SpscQueue<EngineEvent> events;           // audio -> control
    SpscQueue<PlayedPhrase> phrases;         // audio -> control: what was played for the phrase looper
    SpscQueue<RenderIncident> incidents;     // audio -> control: callbacks that ran late
    // Recording straight to tape: made by the first setTap() on the control thread, used by
    // the audio thread from the Tap message on.
    std::unique_ptr<SpscQueue<TapBlock>> tapQueue;
    SpscQueue<TapBlock>* tap = nullptr;      // audio thread: the queue while a tap is set
    bool tapTimingOnly = false;
    uint32_t tapSeq = 0, tapId = 0;
    uint32_t tapsSet = 0;                    // control thread: setTap() calls so far
    int64_t framesOut = 0;                   // audio thread: output frames handed out by finished calls
    bool haveLastStart = false;              // audio thread: when the callback before this one began
    std::chrono::steady_clock::time_point lastStart;

    // Control thread only.
    SlotIds ids;
    std::atomic<uint32_t> dropped{0};

    // Audio thread only.
    float blockL[kBlock], blockR[kBlock];
    int carryPos = 0, carryCount = 0;        // frames of the last block not yet handed out
    int blocksSincePublish = kPublishEveryBlocks;
    float inputPeak[2] = {0.f, 0.f};
    float loadAvg = 0.f, worstNow = 0.f, worstBefore = 0.f;
    int64_t windowFrames = 0;
    // The longest callback of this window and the one before, and what each had to do.
    uint32_t work = 0;                       // EngineWork bits of the callback under way
    float msNow = 0.f, msBefore = 0.f;
    uint32_t workNow = 0, workBefore = 0;
    // Counts for the log and the overload warning (LiveView).
    uint32_t callbacks = 0, over80 = 0, late = 0;
    double soundingSeconds = 0.0, soundingRenderSeconds = 0.0;

    // Shared: written by the audio thread between two bumps of `seq`, copied by readers.
    std::atomic<uint32_t> seq{0};
    LiveView live;
    std::atomic<int64_t> tapeFrame{0};
    std::atomic<bool> playing{false};

    bool send(const Msg& m) {
        if (commands.push(m)) return true;
        dropped.fetch_add(1, std::memory_order_relaxed);
        return false;
    }

    void drainCommands() {
        while (const Msg* m = commands.front()) {
            switch (m->type) {
            case Msg::Snapshot:
                // The old snapshot must have somewhere to go; if not, try again next block.
                if (garbage.full()) return;
                work |= kWorkSnapshot | (packetSwaps(*m->packet) ? (uint32_t)kWorkSwap : 0u);
                renderer.applySnapshot(*m->packet);
                garbage.push(m->packet);
                break;
            case Msg::Param: work |= kWorkParam; renderer.setParam(m->track, m->slot, m->index, m->value); break;
            case Msg::HoldParam: work |= kWorkParam; renderer.holdParam(m->track, m->slot, m->index, m->value); break;
            case Msg::LetParam: work |= kWorkParam; renderer.letParam(m->track, m->slot, m->index); break;
            case Msg::SetStrip: work |= kWorkParam; renderer.setStrip(m->track, m->strip); break;
            case Msg::MasterLevel: work |= kWorkParam; renderer.setMasterLevel(m->value); break;
            case Msg::NoteOn: work |= kWorkNotes; renderer.noteOn(m->track, m->index, m->value); break;
            case Msg::NoteOff: work |= kWorkNotes; renderer.noteOff(m->track, m->index); break;
            case Msg::Bend: work |= kWorkNotes; renderer.setBend(m->track, m->value); break;
            case Msg::Mod: work |= kWorkNotes; renderer.setMod(m->track, m->value); break;
            case Msg::Play: work |= kWorkTransport; renderer.play(); break;
            case Msg::Stop: work |= kWorkTransport; renderer.stop(); break;
            case Msg::Locate: work |= kWorkLocate; renderer.locate(m->frame); break;
            case Msg::Rate: work |= kWorkTransport; renderer.setTapeRate(m->value); break;
            case Msg::Metronome: work |= kWorkTransport; renderer.setMetronome(m->value); break;
            case Msg::Panic:
                work |= kWorkPanic;
                renderer.panic();
                performer.reset();
                break;
            case Msg::Scrub: work |= kWorkScrub; renderer.scrub(m->value); break;
            case Msg::CountIn: work |= kWorkTransport; renderer.countIn(m->value, m->index); break;
            case Msg::PerformSet: work |= kWorkNotes; performer.configure(renderer, m->track, m->perform); break;
            case Msg::PerformNotes:
                work |= kWorkNotes;
                performer.hold(renderer, m->track, m->notes, m->index, m->value, m->strike);
                break;
            case Msg::PhraseRecord: work |= kWorkNotes; performer.recordPhrase(m->track, m->index, renderer); break;
            case Msg::Tap:
                tap = m->index == AudioEngine::kTapOff ? nullptr : tapQueue.get();
                tapTimingOnly = m->index == AudioEngine::kTapTiming;
                tapSeq = 0;
                tapId = (uint32_t)m->frame;
                renderer.setTap(m->index >= 0 ? m->index : -1);
                break;
            }
            commands.pop();
        }
    }

    void flushEvents() {
        const int n = renderer.eventCount();
        for (int i = 0; i < n; ++i) {
            EngineEvent e = renderer.event(i);
            int64_t tick = 0;
            if (performer.gridTick(i, &tick)) {
                e.onGrid = true;
                e.tick = tick;
            }
            events.push(e);   // dropped when nobody is listening
        }
        renderer.clearEvents();
    }
};

AudioEngine::AudioEngine(const ModuleRegistry& registry) : impl_(new Impl(registry)) {}

AudioEngine::~AudioEngine() {
    Impl& d = *impl_;
    Msg m;
    while (d.commands.pop(m))
        if (m.type == Msg::Snapshot) destroyPacket(m.packet);
    collectGarbage();
    d.renderer.modules().destroy();
}

// ---- audio thread ----

void AudioEngine::render(float* out, int frames, const float* in) {
    if (frames <= 0) return;
    Impl& d = *impl_;
    const std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();
    const int cpuBefore = cpuNow();
    const double ownBefore = ownCpuSeconds();
    d.work = 0;

    if (in) {
        float pl = 0.f, pr = 0.f;
        for (int i = 0; i < frames; ++i) {
            const float al = std::fabs(in[2 * i]), ar = std::fabs(in[2 * i + 1]);
            if (al > pl) pl = al;
            if (ar > pr) pr = ar;
        }
        const float decay = std::pow(0.9955f, (float)frames / (float)kBlock);
        d.inputPeak[0] = pl > d.inputPeak[0] * decay ? pl : d.inputPeak[0] * decay;
        d.inputPeak[1] = pr > d.inputPeak[1] * decay ? pr : d.inputPeak[1] * decay;
    }

    // The extra threads, if any, are woken once for the whole callback and sleep again after it.
    const bool pooled = d.pool.threads() > 1;
    bool poolUp = false;
    d.renderer.setTrackRunner(pooled ? &d.pool : nullptr);
    d.renderer.setProfiling(d.profiling.load(std::memory_order_relaxed));

    float outPeak = 0.f;
    int done = 0;
    while (done < frames) {
        if (d.carryCount == 0) {
            // The pool is told of every callback that renders, workers or none: it also keeps
            // the audio thread's stretches of work short (audio/render_pool.h).
            if (!poolUp) {
                d.pool.beginCallback();
                poolUp = true;
            }
            d.pool.beforeBlock();
            d.drainCommands();
            d.performer.before(d.renderer);
            d.renderer.renderBlock(d.blockL, d.blockR);
            if (d.tap && d.renderer.tapeBlock().recording) {
                // For the recording: this block's place on the tape and in the output, and
                // what the tapped track made. Lost if the reader has fallen 5 s behind.
                TapBlock tb;
                tb.tap = d.tapId;
                tb.seq = d.tapSeq++;
                tb.outFrame = d.framesOut + done;
                tb.tape = d.renderer.tapeBlock();
                const float* tl = d.tapTimingOnly ? nullptr : d.renderer.tapLeft();
                const float* tr = d.tapTimingOnly ? nullptr : d.renderer.tapRight();
                tb.hasAudio = tl && tr;
                if (tb.hasAudio) {
                    for (int i = 0; i < kBlock; ++i) {
                        tb.l[i] = tl[i];
                        tb.r[i] = tr[i];
                    }
                }
                d.tap->push(tb);
            }
            d.performer.after(d.renderer);
            PlayedPhrase played;
            if (d.performer.takePhrase(&played)) d.phrases.push(played);
            d.flushEvents();
            d.carryPos = 0;
            d.carryCount = kBlock;
            ++d.blocksSincePublish;
        }
        const int n = frames - done < d.carryCount ? frames - done : d.carryCount;
        float* o = out + 2 * done;
        for (int i = 0; i < n; ++i) {
            const float l = d.blockL[d.carryPos + i], r = d.blockR[d.carryPos + i];
            o[2 * i] = l;
            o[2 * i + 1] = r;
            const float al = std::fabs(l), ar = std::fabs(r);
            if (al > outPeak) outPeak = al;
            if (ar > outPeak) outPeak = ar;
        }
        d.carryPos += n;
        d.carryCount -= n;
        done += n;
    }
    d.framesOut += frames;
    const int threadsNow = poolUp && pooled ? d.pool.threadsNow() : 1;
    if (poolUp) d.pool.endCallback();

    // Load: the time this call took against the time its frames last.
    const std::chrono::duration<double> took = std::chrono::steady_clock::now() - began;
    const float load = (float)(took.count() * (double)kSampleRate / (double)frames);
    ++d.callbacks;
    if (load > 0.8f) ++d.over80;
    if (load > 1.f) {
        ++d.late;
        // What can be said about it, for the log. Dropped when nobody has read the last few.
        RenderIncident inc;
        inc.callback = d.callbacks;
        inc.ms = (float)(took.count() * 1000.0);
        inc.periodMs = (float)((double)frames * 1000.0 / (double)kSampleRate);
        inc.ownCpuMs = (float)((ownCpuSeconds() - ownBefore) * 1000.0);
        inc.sinceLastMs = d.haveLastStart ? (float)(std::chrono::duration<double>(began - d.lastStart).count() * 1000.0) : 0.f;
        inc.work = d.work;
        inc.cpuBefore = (int8_t)cpuBefore;
        inc.cpuAfter = (int8_t)cpuNow();
        if (poolUp) {
            PoolCallback cb;
            d.pool.readCallback(cb);
            inc.waitMs = (float)cb.waitNs * 1e-6f;
            inc.waitedFor = (int8_t)cb.waitedFor;
            inc.threads = (int8_t)cb.threads;
            for (int i = 0; i < RenderIncident::kMaxThreads - 1; ++i) inc.workerCpu[i] = (int8_t)cb.cpu[i + 1];
        }
        d.incidents.push(inc);
    }
    d.lastStart = began;
    d.haveLastStart = true;
    // Sounding: the tape is moving, or something can be heard (above -100 dB).
    if (d.renderer.playing() || d.renderer.scrubbing() || d.renderer.counting() || outPeak > 1e-5f) {
        d.soundingSeconds += (double)frames / (double)kSampleRate;
        d.soundingRenderSeconds += took.count();
    }
    d.loadAvg += 0.1f * (load - d.loadAvg);
    if (load > d.worstNow) d.worstNow = load;
    const float ms = (float)(took.count() * 1000.0);
    if (ms > d.msNow) {
        d.msNow = ms;
        d.workNow = d.work;
    }
    d.windowFrames += frames;
    if (d.windowFrames >= kWorstWindowFrames) {
        d.windowFrames = 0;
        d.worstBefore = d.worstNow;
        d.worstNow = 0.f;
        d.msBefore = d.msNow;
        d.workBefore = d.workNow;
        d.msNow = 0.f;
        d.workNow = 0;
    }

    const bool modules = d.blocksSincePublish >= kPublishEveryBlocks;
    if (modules) d.blocksSincePublish = 0;
    d.seq.fetch_add(1);   // odd: a write is under way
    d.renderer.fillLive(d.live, modules);
    d.live.inputPeak[0] = d.inputPeak[0];
    d.live.inputPeak[1] = d.inputPeak[1];
    d.live.load = d.loadAvg;
    d.live.loadWorst = d.worstNow > d.worstBefore ? d.worstNow : d.worstBefore;
    d.live.worstMs = d.msNow > d.msBefore ? d.msNow : d.msBefore;
    d.live.worstWork = d.msNow > d.msBefore ? d.workNow : d.workBefore;
    d.live.callbacks = d.callbacks;
    d.live.callbacksOver80 = d.over80;
    d.live.callbacksLate = d.late;
    d.live.soundingSeconds = d.soundingSeconds;
    d.live.soundingRenderSeconds = d.soundingRenderSeconds;
    d.live.threads = (uint8_t)(pooled ? d.pool.threads() : 1);
    d.live.threadsNow = (uint8_t)threadsNow;
    d.seq.fetch_add(1);
    d.tapeFrame.store(d.live.tapeFrame, std::memory_order_relaxed);
    d.playing.store(d.live.playing, std::memory_order_relaxed);
}

// ---- control thread ----

void AudioEngine::setSnapshot(SnapshotPtr snapshot) {
    if (!snapshot) return;
    Impl& d = *impl_;
    collectGarbage();
    const SlotIds before = d.ids;
    Msg m;
    m.type = Msg::Snapshot;
    m.packet = makePacket(snapshot, d.registry, d.ids);
    if (!d.send(m)) {
        destroyPacket(m.packet);
        d.ids = before;
    }
}

void AudioEngine::setParam(int track, int slot, int index, float value) {
    Msg m;
    m.type = Msg::Param;
    m.track = (int8_t)track;
    m.slot = (int8_t)slot;
    m.index = (int16_t)index;
    m.value = value;
    impl_->send(m);
}

void AudioEngine::holdParam(int track, int slot, int index, float value) {
    Msg m;
    m.type = Msg::HoldParam;
    m.track = (int8_t)track;
    m.slot = (int8_t)slot;
    m.index = (int16_t)index;
    m.value = value;
    impl_->send(m);
}

void AudioEngine::letParam(int track, int slot, int index) {
    Msg m;
    m.type = Msg::LetParam;
    m.track = (int8_t)track;
    m.slot = (int8_t)slot;
    m.index = (int16_t)index;
    impl_->send(m);
}

void AudioEngine::setStrip(int track, const Strip& strip) {
    Msg m;
    m.type = Msg::SetStrip;
    m.track = (int8_t)track;
    m.strip = strip;
    impl_->send(m);
}

void AudioEngine::setMasterLevel(float level) {
    Msg m;
    m.type = Msg::MasterLevel;
    m.value = level;
    impl_->send(m);
}

void AudioEngine::noteOn(int track, int note, float velocity) {
    Msg m;
    m.type = Msg::NoteOn;
    m.track = (int8_t)track;
    m.index = (int16_t)note;
    m.value = velocity;
    impl_->send(m);
}

void AudioEngine::noteOff(int track, int note) {
    Msg m;
    m.type = Msg::NoteOff;
    m.track = (int8_t)track;
    m.index = (int16_t)note;
    impl_->send(m);
}

void AudioEngine::setBend(int track, float semitones) {
    Msg m;
    m.type = Msg::Bend;
    m.track = (int8_t)track;
    m.value = semitones;
    impl_->send(m);
}

void AudioEngine::setMod(int track, float amount) {
    Msg m;
    m.type = Msg::Mod;
    m.track = (int8_t)track;
    m.value = amount;
    impl_->send(m);
}

void AudioEngine::setPerform(int track, const PerformSettings& settings) {
    Msg m;
    m.type = Msg::PerformSet;
    m.track = (int8_t)track;
    m.perform = settings;
    impl_->send(m);
}

void AudioEngine::recordPhrase(int track, int id) {
    Msg m;
    m.type = Msg::PhraseRecord;
    m.index = (int16_t)id;
    m.track = (int8_t)(track >= 0 && track < kTracks ? track : -1);
    impl_->send(m);
}

bool AudioEngine::pollPhrase(PlayedPhrase& out) { return impl_->phrases.pop(out); }

void AudioEngine::performNotes(int track, const int* notes, int count, float velocity, bool strike) {
    Msg m;
    m.type = Msg::PerformNotes;
    m.track = (int8_t)track;
    int n = 0;
    for (int i = 0; notes && i < count && n < LivePerformer::kMaxHeld; ++i)
        if (notes[i] >= 0 && notes[i] <= 127) m.notes[n++] = (uint8_t)notes[i];
    m.index = (int16_t)n;
    m.value = velocity;
    m.strike = strike;
    impl_->send(m);
}

void AudioEngine::play() {
    Msg m;
    m.type = Msg::Play;
    impl_->send(m);
}

void AudioEngine::stop() {
    Msg m;
    m.type = Msg::Stop;
    impl_->send(m);
}

void AudioEngine::locate(int64_t tapeFrame) {
    Msg m;
    m.type = Msg::Locate;
    m.frame = tapeFrame;
    impl_->send(m);
}

void AudioEngine::setTapeRate(float rate) {
    Msg m;
    m.type = Msg::Rate;
    m.value = rate;
    impl_->send(m);
}

void AudioEngine::setMetronome(float level) {
    Msg m;
    m.type = Msg::Metronome;
    m.value = level;
    impl_->send(m);
}

void AudioEngine::panic() {
    Msg m;
    m.type = Msg::Panic;
    impl_->send(m);
}

void AudioEngine::scrub(float rate) {
    Msg m;
    m.type = Msg::Scrub;
    m.value = rate;
    impl_->send(m);
}

void AudioEngine::countIn(float clickLevel, int bars) {
    Msg m;
    m.type = Msg::CountIn;
    m.value = clickLevel;
    m.index = (int16_t)bars;
    impl_->send(m);
}

uint32_t AudioEngine::setTap(int track) {
    Impl& d = *impl_;
    if (track != kTapOff && !d.tapQueue) d.tapQueue.reset(new SpscQueue<TapBlock>(kTapQueueBlocks));
    Msg m;
    m.type = Msg::Tap;
    m.index = (int16_t)(track < kTapOff ? kTapOff : (track >= kTracks ? kTapOff : track));
    m.frame = (int64_t)++d.tapsSet;
    d.send(m);
    return d.tapsSet;
}

bool AudioEngine::pollTap(TapBlock& out) { return impl_->tapQueue && impl_->tapQueue->pop(out); }

double AudioEngine::tapQueueSeconds() { return (double)kTapQueueBlocks * kBlock / kSampleRate; }

void AudioEngine::collectGarbage() {
    SnapshotPacket* p = nullptr;
    while (impl_->garbage.pop(p)) destroyPacket(p);
}

bool AudioEngine::pollEvent(EngineEvent& out) { return impl_->events.pop(out); }
bool AudioEngine::pollIncident(RenderIncident& out) { return impl_->incidents.pop(out); }

void AudioEngine::readLive(LiveView& out) const {
    const Impl& d = *impl_;
    // Copy between two looks at the counter; if the audio thread wrote meanwhile, copy again.
    // After a few tries take what there is: a torn meter value is harmless.
    for (int tries = 0; tries < 8; ++tries) {
        const uint32_t before = d.seq.load();
        if (before & 1u) continue;
        out = d.live;
        if (d.seq.load() == before) return;
    }
    out = d.live;
}

int AudioEngine::setThreads(int threads, ThreadUse use) {
    impl_->pool.setUse(use);
    return impl_->pool.setThreads(threads);
}

int AudioEngine::threads() const { return impl_->pool.threads(); }
void AudioEngine::readPoolStats(PoolStats& out) const { impl_->pool.readStats(out); }
void AudioEngine::setPoolTuning(const PoolTuning& tuning) { impl_->pool.setTuning(tuning); }
PoolTuning AudioEngine::poolTuning() const { return impl_->pool.tuning(); }
void AudioEngine::setPoolTrace(bool on) { impl_->pool.setTrace(on); }
void AudioEngine::readPoolTrace(PoolTrace& out) const { impl_->pool.readTrace(out); }
void AudioEngine::setProfiling(bool on) { impl_->profiling.store(on); }
const RenderProfile& AudioEngine::profile() const { return impl_->renderer.profile(); }

int64_t AudioEngine::tapeFrame() const { return impl_->tapeFrame.load(std::memory_order_relaxed); }
bool AudioEngine::playing() const { return impl_->playing.load(std::memory_order_relaxed); }
uint32_t AudioEngine::droppedMessages() const { return impl_->dropped.load(std::memory_order_relaxed); }

}  // namespace nr
