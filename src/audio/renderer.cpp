// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/renderer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "audio/interp.h"
#include "model/pattern.h"

namespace nr {

namespace {

const double kNever = 1e300;
const float kPeakDecay = 0.9955f;      // per block: a meter falls 20 dB in about 0.7 s
const int kRegionTailBlocks = 16;      // keep the playback filter running this long after the last audio
const int kMaxRatchet = 32;
const int64_t kMaxPassesBack = 8;
const int kGlideOverlapFrames = 2 * kBlock;
const uint32_t kTapeSeed = 1;          // wobble and hiss restart from here on every locate
const float kHalfPi = 1.57079632679f;
const float kSqrt2 = 1.41421356237f;
const float kTwoPi = 6.28318530718f;
const double kScrubGlide = 0.12;       // per block: the scrub rate closes this share of the gap (about 11 ms)
const float kShareNs = 4000.f;         // a track that takes less than this a block is not worth handing to another thread

// ---- modules ----

template <typename Module>
void loadParams(Module& m, const ModuleState& state) {
    const ModuleInfo& info = m.info();
    for (int i = 0; i < kParamsPerModule; ++i)
        if (paramAt(info, i)) m.setParam(i, state.params[(size_t)i]);
}

Instrument* newInstrument(const ModuleRegistry& registry, const ModuleState& state) {
    if (state.id.empty()) return nullptr;
    Instrument* m = registry.makeInstrument(state.id.c_str());
    if (!m) return nullptr;
    m->prepare((double)kSampleRate);
    loadParams(*m, state);
    return m;
}

Effect* newEffect(const ModuleRegistry& registry, const ModuleState& state) {
    if (state.id.empty()) return nullptr;
    Effect* m = registry.makeEffect(state.id.c_str());
    if (!m) return nullptr;
    m->prepare((double)kSampleRate);
    loadParams(*m, state);
    return m;
}

Modulator* newModulator(const ModuleRegistry& registry, const ModuleState& state) {
    if (state.id.empty()) return nullptr;
    Modulator* m = registry.makeModulator(state.id.c_str());
    if (!m) return nullptr;
    m->prepare((double)kSampleRate);
    loadParams(*m, state);
    return m;
}

uint32_t validMask(const ModuleInfo& info) {
    uint32_t mask = 0;
    for (int i = 0; i < kParamsPerModule; ++i)
        if (paramAt(info, i)) mask |= 1u << i;
    return mask;
}

template <typename Module>
void publishOne(const Module* m, LiveState& out) {
    if (m) {
        m->publish(out);
    } else {
        out.level = 0.f;
        out.voices = 0;
    }
}

// ---- clips ----

// Swing as a warp of every eighth note: its first sixteenth stretches and its second starts
// late and is squeezed. A note on the off-beat sixteenth moves by swing * 120 ticks; a note
// on the eighth does not move.
double swingTick(double tick, float swing) {
    if (swing <= 0.f) return tick;
    const double eighth = kPPQ / 2, half = kPPQ / 4;
    const double d = (double)swing * (kPPQ / 8);
    const double base = std::floor(tick / eighth) * eighth;
    const double x = tick - base;
    if (x < half) return base + x * (half + d) / half;
    return base + half + d + (x - half) * (half - d) / half;
}

// 0..99, the same every time for one note on one pass of its clip on one pass of the tape loop.
uint32_t chanceRoll(uint32_t clipId, uint32_t note, uint32_t clipPass, uint32_t loopPass) {
    uint32_t h = clipId * 0x9e3779b1u + 0x1234567u;
    h = (h ^ (h >> 15)) * 0x2c1b3c6du + note;
    h = (h ^ (h >> 13)) * 0x297a2d39u + clipPass;
    h = (h ^ (h >> 16)) * 0x85ebca6bu + loopPass;
    h = (h ^ (h >> 14)) * 0xc2b2ae35u;
    h ^= h >> 16;
    return h % 100u;
}

const Clip* clipAt(const TrackLane& lane, double tick) {
    const std::vector<std::shared_ptr<const Clip>>& clips = lane.clips;
    int lo = 0, hi = (int)clips.size();
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if ((double)clips[(size_t)mid]->start <= tick) lo = mid + 1;
        else hi = mid;
    }
    if (lo == 0) return nullptr;
    const Clip& c = *clips[(size_t)lo - 1];
    return tick < (double)(c.start + c.length) ? &c : nullptr;
}

// A lane's value at a tick inside its clip: linear between points, flat outside them.
float evalLane(const AutoLane& lane, double tick) {
    const std::vector<AutoPoint>& pts = lane.points;
    const int n = (int)pts.size();
    if (tick <= (double)pts[0].tick) return pts[0].value;
    if (tick >= (double)pts[(size_t)n - 1].tick) return pts[(size_t)n - 1].value;
    int lo = 0, hi = n - 1;   // pts[lo].tick <= tick < pts[hi].tick
    while (hi - lo > 1) {
        const int mid = (lo + hi) / 2;
        if ((double)pts[(size_t)mid].tick <= tick) lo = mid;
        else hi = mid;
    }
    const AutoPoint& a = pts[(size_t)lo];
    const AutoPoint& b = pts[(size_t)hi];
    const double span = (double)(b.tick - a.tick);
    if (span <= 0.0) return b.value;
    return a.value + (b.value - a.value) * (float)((tick - (double)a.tick) / span);
}

// ---- regions ----

// Index of the first region that ends after tape frame x; regs.size() when there is none.
int firstRegionEndingAfter(const std::vector<RegionPlay>& regs, int64_t x) {
    int lo = 0, hi = (int)regs.size();
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (regs[(size_t)mid].end <= x) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

// Whether a region covers tape frame x.
bool regionAt(const std::vector<RegionPlay>& regs, int64_t x) {
    if (regs.empty()) return false;
    const int i = firstRegionEndingAfter(regs, x);
    return i < (int)regs.size() && regs[(size_t)i].start <= x;
}

// The take frame a region plays at tape frame x.
inline int64_t takeIndex(const RegionPlay& g, int64_t x) {
    const int64_t k = x - g.start;
    return g.region.reversed ? g.region.offset + g.region.length - 1 - k : g.region.offset + k;
}

// The track's region audio at one whole tape frame, with gain and edge fades. `cur` is a
// position in the list that follows the reads so neighbouring frames are found at once.
inline void tapAt(const std::vector<RegionPlay>& regs, int& cur, int64_t x, float& l, float& r) {
    const int count = (int)regs.size();
    while (cur > 0 && regs[(size_t)cur - 1].end > x) --cur;
    while (cur < count && regs[(size_t)cur].end <= x) ++cur;
    if (cur >= count) {
        cur = count - 1;
        l = r = 0.f;
        return;
    }
    const RegionPlay& g = regs[(size_t)cur];
    if (x < g.start) {
        l = r = 0.f;
        return;
    }
    const int64_t k = x - g.start;
    const int64_t ti = g.region.reversed ? g.region.offset + g.region.length - 1 - k : g.region.offset + k;
    if (ti < 0 || ti >= g.takeFrames) {
        l = r = 0.f;
        return;
    }
    float gain = g.scale;
    if (k < g.fadeIn) gain *= ((float)k + 0.5f) / (float)g.fadeIn;
    const int64_t fromEnd = g.region.length - 1 - k;
    if (fromEnd < g.fadeOut) gain *= ((float)fromEnd + 0.5f) / (float)g.fadeOut;
    l = (float)g.pcm[2 * ti] * gain;
    r = (float)g.pcm[2 * ti + 1] * gain;
}

// ---- transport ----

// How many of a block's samples, at p0 + i * step with step > 0, lie below `limit`.
int samplesBelow(double p0, double step, double limit) {
    int n = (int)clamp(std::ceil((limit - p0) / step), 0.0, (double)kBlock);
    while (n > 0 && p0 + (n - 1) * step >= limit) --n;
    while (n < kBlock && p0 + n * step < limit) ++n;
    return n;
}

// The same for step < 0: how many lie at or above `limit`.
int samplesAtOrAbove(double p0, double step, double limit) {
    int n = (int)clamp(std::floor((p0 - limit) / -step) + 1.0, 0.0, (double)kBlock);
    while (n > 0 && p0 + (n - 1) * step < limit) --n;
    while (n < kBlock && p0 + n * step >= limit) ++n;
    return n;
}

inline void zero(float* a, float* b) {
    std::memset(a, 0, sizeof(float) * kBlock);
    std::memset(b, 0, sizeof(float) * kBlock);
}

}  // namespace

// ---- gains ----

float scrubLevel(double rate) {
    const double a = std::fabs(rate);
    if (a <= (double)kScrubSlowRate) return (float)(a / (double)kScrubSlowRate);
    if (a <= (double)kScrubTrueRate) return 1.f;
    const double g = (double)kScrubTrueRate / a;
    return (float)(g * g);
}

float stripLevelToGain(float level) {
    const float l = clamp(level, 0.f, 1.f) / 0.75f;
    return l * l;
}

float masterLevelToGain(float level) {
    const float l = clamp(level, 0.f, 1.f) / 0.8f;
    return l * l;
}

float sendLevelToGain(float send) {
    const float s = clamp(send, 0.f, 1.f);
    return s * s;
}

void panToGains(float pan, float& left, float& right) {
    if (pan == 0.5f) {
        left = right = 1.f;
        return;
    }
    const float angle = clamp(pan, 0.f, 1.f) * kHalfPi;
    left = kSqrt2 * std::cos(angle);
    right = kSqrt2 * std::sin(angle);
}

// ---- module sets and packets ----

ModuleSet::ModuleSet() {
    for (int t = 0; t < kTracks; ++t) {
        instrument[t] = nullptr;
        fx[t][0] = fx[t][1] = nullptr;
        mod[t] = nullptr;
        modB[t] = nullptr;
    }
    sendFx[0] = sendFx[1] = nullptr;
    masterFx = nullptr;
}

void ModuleSet::destroy() {
    for (int t = 0; t < kTracks; ++t) {
        delete instrument[t];
        delete fx[t][0];
        delete fx[t][1];
        delete mod[t];
        delete modB[t];
        instrument[t] = nullptr;
        fx[t][0] = fx[t][1] = nullptr;
        mod[t] = nullptr;
        modB[t] = nullptr;
    }
    delete sendFx[0];
    delete sendFx[1];
    delete masterFx;
    sendFx[0] = sendFx[1] = nullptr;
    masterFx = nullptr;
}

SnapshotPacket::SnapshotPacket() {
    for (int t = 0; t < kTracks; ++t) {
        swapInstrument[t] = false;
        swapFx[t][0] = swapFx[t][1] = false;
        swapMod[t] = false;
        swapModB[t] = false;
    }
    swapSendFx[0] = swapSendFx[1] = false;
    swapMasterFx = false;
}

Instrument* makePreparedInstrument(const ModuleRegistry& registry, const ModuleState& state) {
    return newInstrument(registry, state);
}

Effect* makePreparedEffect(const ModuleRegistry& registry, const ModuleState& state) {
    return newEffect(registry, state);
}

Modulator* makePreparedModulator(const ModuleRegistry& registry, const ModuleState& state) {
    return newModulator(registry, state);
}

SnapshotPacket* makePacket(const SnapshotPtr& snapshot, const ModuleRegistry& registry, SlotIds& ids) {
    SnapshotPacket* p = new SnapshotPacket;
    p->snapshot = snapshot;
    const Snapshot& s = *snapshot;
    for (int t = 0; t < kTracks; ++t) {
        const TrackSnap& ts = s.tracks[(size_t)t];
        if (ts.instrument.id != ids.instrument[t]) {
            p->swapInstrument[t] = true;
            p->modules.instrument[t] = newInstrument(registry, ts.instrument);
            ids.instrument[t] = ts.instrument.id;
        }
        for (int k = 0; k < 2; ++k) {
            if (ts.fx[(size_t)k].id == ids.fx[t][k]) continue;
            p->swapFx[t][k] = true;
            p->modules.fx[t][k] = newEffect(registry, ts.fx[(size_t)k]);
            ids.fx[t][k] = ts.fx[(size_t)k].id;
        }
        if (ts.mod.id != ids.mod[t]) {
            p->swapMod[t] = true;
            p->modules.mod[t] = newModulator(registry, ts.mod);
            ids.mod[t] = ts.mod.id;
        }
        if (ts.modB.id != ids.modB[t]) {
            p->swapModB[t] = true;
            p->modules.modB[t] = newModulator(registry, ts.modB);
            ids.modB[t] = ts.modB.id;
        }
    }
    for (int k = 0; k < 2; ++k) {
        if (s.master.sendFx[(size_t)k].id == ids.sendFx[k]) continue;
        p->swapSendFx[k] = true;
        p->modules.sendFx[k] = newEffect(registry, s.master.sendFx[(size_t)k]);
        ids.sendFx[k] = s.master.sendFx[(size_t)k].id;
    }
    if (s.master.fx.id != ids.masterFx) {
        p->swapMasterFx = true;
        p->modules.masterFx = newEffect(registry, s.master.fx);
        ids.masterFx = s.master.fx.id;
    }
    return p;
}

void destroyPacket(SnapshotPacket* packet) {
    if (!packet) return;
    packet->modules.destroy();
    delete packet;
}

// ---- ramps ----

void Renderer::Ramp::jump(float v) {
    cur = target = v;
    step = 0.f;
    left = 0;
}

void Renderer::Ramp::aim(float v) {
    if (v == target) return;
    target = v;
    left = kRampBlocks;
    step = (target - cur) / (float)kRampBlocks;
}

float Renderer::Ramp::advance(float& from) {
    from = cur;
    if (left > 0) {
        --left;
        cur = left == 0 ? target : cur + step;
    }
    return cur;
}

// ---- construction and commands ----

Renderer::Renderer() : snap_(makeEmptySnapshot()), winFrom_(-kNever), winTo_(kNever) {
    // Metronome: a short decaying sine, higher for the first beat of a bar.
    for (int a = 0; a < 2; ++a) {
        const float hz = a ? 1760.f : 880.f;
        for (int i = 0; i < kClickLen; ++i) {
            const float t = (float)i / (float)kSampleRate;
            click_[a][i] = 0.5f * std::sin(kTwoPi * hz * t) * std::exp(-t / 0.005f);
        }
    }
    for (int t = 0; t < kTracks; ++t) {
        zero(work_[t].l, work_[t].r);
        zero(work_[t].rl, work_[t].rr);
        order_[t] = t;
    }
    for (int i = 0; i < kBlock; ++i)
        fadeIn_[i] = 0.5f - 0.5f * std::cos(3.14159265358979f * ((float)i + 0.5f) / (float)kBlock);
    zero(ml_, mr_);
    zero(sl_[0], sr_[0]);
    zero(sl_[1], sr_[1]);
    configureMachine();
    aimStrips(true);
    masterGain_.jump(masterLevelToGain(masterLevel_));
}

void Renderer::configureMachine() {
    const MachineSpec& spec = snap_->machine;
    // The first machine is set as it is. A later change glides the transport and the filters
    // and crossfades the live stage, so a playing tape bends into the new sound without a click.
    const bool glide = !first_;
    wobble_.configure(spec, glide);
    hiss_.configure(spec);
    colour_.configure(spec, glide);
    wobble_.reset(kTapeSeed);
    hiss_.reset(kTapeSeed);
    for (TrackState& st : tracks_) {
        if (glide) {
            st.playback.retune(spec);
        } else {
            st.playback.configure(spec);
            st.regionTail = 0;
        }
    }
}

void Renderer::pushEvent(EngineEventType type, int track, int note, float velocity, double frame) {
    if (eventCount_ >= kMaxEvents) return;
    EngineEvent& e = events_[eventCount_++];
    e.type = type;
    e.track = (int8_t)track;
    e.note = (uint8_t)note;
    e.slot = 0;
    e.velocity = velocity;
    e.frame = (int64_t)std::floor(frame);
    e.tick = (int64_t)std::llround((double)e.frame / snap_->framesPerTick);
}

Renderer::SlotState* Renderer::slotState(int track, int slot) {
    if (slot < 0 || slot > 2) return nullptr;
    if (track == kMasterTrack) return &masterSlots_[slot];
    if (track < 0 || track >= kTracks) return nullptr;
    return &tracks_[track].slots[slot];
}

bool Renderer::slotHasModule(int track, int slot) const {
    if (track == kMasterTrack) return slot == kSlotMasterFx ? mods_.masterFx != nullptr : mods_.sendFx[slot - 1] != nullptr;
    return slot == kSlotInstrument ? mods_.instrument[track] != nullptr : mods_.fx[track][slot - 1] != nullptr;
}

void Renderer::sendParam(int track, int slot, int index, float value) {
    if (track != kMasterTrack) modTracks_[track].overwritten(slot, index);
    if (track == kMasterTrack) {
        Effect* e = slot == kSlotMasterFx ? mods_.masterFx : mods_.sendFx[slot - 1];
        if (e) e->setParam(index, value);
    } else if (slot == kSlotInstrument) {
        if (mods_.instrument[track]) mods_.instrument[track]->setParam(index, value);
    } else {
        if (mods_.fx[track][slot - 1]) mods_.fx[track][slot - 1]->setParam(index, value);
    }
}

void Renderer::applySnapshot(SnapshotPacket& packet) {
    if (!packet.snapshot) return;
    // A change of the machine's character amount alone reconfigures it too (the stages glide).
    const bool machineChanged = first_ || std::strcmp(packet.snapshot->machine.id, snap_->machine.id) != 0 ||
                                packet.snapshot->machine.character != snap_->machine.character;
    snap_.swap(packet.snapshot);   // the packet now carries the old snapshot away
    const Snapshot& s = *snap_;

    // A slot either receives a new instance, already loaded with the snapshot's values, or
    // keeps its instance and is told about the values that changed.
    struct Sync {
        static void fresh(SlotState& sl, const ModuleState& ms, const ModuleInfo* info) {
            sl.valid = info ? validMask(*info) : 0;
            sl.autoNow = sl.autoPrev = sl.curved = 0;
            for (int i = 0; i < kParamsPerModule; ++i) sl.base[i] = sl.sent[i] = ms.params[(size_t)i];
        }
    };
    auto same = [this](int track, int slot, const ModuleState& ms) {
        SlotState& sl = *slotState(track, slot);
        for (int i = 0; i < kParamsPerModule; ++i) {
            const float v = ms.params[(size_t)i];
            if (v == sl.base[i]) continue;
            sl.base[i] = v;
            const uint32_t bit = 1u << i;
            if ((sl.valid & bit) && !(sl.autoPrev & bit) && v != sl.sent[i]) {
                sendParam(track, slot, i, v);
                sl.sent[i] = v;
            }
        }
    };

    for (int t = 0; t < kTracks; ++t) {
        const TrackSnap& ts = s.tracks[(size_t)t];
        TrackState& st = tracks_[t];
        if (packet.swapInstrument[t]) {
            std::swap(mods_.instrument[t], packet.modules.instrument[t]);
            Instrument* m = mods_.instrument[t];
            Sync::fresh(st.slots[kSlotInstrument], ts.instrument, m ? &m->info() : nullptr);
            st.soundingCount = 0;      // those notes left with the old instance
            st.held[kSlotInstrument] = 0;
            st.transpose = 0.f;
            st.mendInst.begin();
        } else {
            same(t, kSlotInstrument, ts.instrument);
        }
        // What the instrument keeps besides its parameters (a kit's pads, a pinned sample): the
        // new snapshot's, which stays alive until the next one arrives here.
        if (mods_.instrument[t]) mods_.instrument[t]->setData(ts.instrumentData.get());
        for (int k = 0; k < 2; ++k) {
            if (packet.swapFx[t][k]) {
                std::swap(mods_.fx[t][k], packet.modules.fx[t][k]);
                st.mendFx.begin();
                st.held[k + 1] = 0;
                Effect* m = mods_.fx[t][k];
                Sync::fresh(st.slots[k + 1], ts.fx[(size_t)k], m ? &m->info() : nullptr);
            } else {
                same(t, k + 1, ts.fx[(size_t)k]);
            }
        }
        if (packet.swapMod[t]) std::swap(mods_.mod[t], packet.modules.mod[t]);
        if (packet.swapModB[t]) std::swap(mods_.modB[t], packet.modules.modB[t]);
        if (mods_.mod[t]) mods_.mod[t]->setData(ts.modData.get());
        if (mods_.modB[t]) mods_.modB[t]->setData(ts.modDataB.get());
        if (packet.swapMod[t]) st.held[kSlotMod] = 0;
        if (packet.swapModB[t]) st.held[kSlotModB] = 0;
        modSync(t, ts, packet.swapMod[t], packet.swapModB[t]);
        st.strip = ts.strip;
    }
    for (int k = 0; k < 2; ++k) {
        if (packet.swapSendFx[k]) {
            std::swap(mods_.sendFx[k], packet.modules.sendFx[k]);
            Effect* m = mods_.sendFx[k];
            Sync::fresh(masterSlots_[k + 1], s.master.sendFx[(size_t)k], m ? &m->info() : nullptr);
            buses_[k].reset();   // the old tail left with the old instance
        } else {
            same(kMasterTrack, k + 1, s.master.sendFx[(size_t)k]);
        }
    }
    if (packet.swapMasterFx) {
        std::swap(mods_.masterFx, packet.modules.masterFx);
        Effect* m = mods_.masterFx;
        Sync::fresh(masterSlots_[kSlotMasterFx], s.master.fx, m ? &m->info() : nullptr);
    } else {
        same(kMasterTrack, kSlotMasterFx, s.master.fx);
    }

    masterLevel_ = s.master.level;
    if (first_) masterGain_.jump(masterLevelToGain(masterLevel_));
    else masterGain_.aim(masterLevelToGain(masterLevel_));
    for (int k = 0; k < 2; ++k) buses_[k].setReturn(sendReturnToGain(s.master.sendReturn[k]), first_);
    chain_.configure(s.master, first_);
    aimStrips(first_);
    if (machineChanged) configureMachine();
    first_ = false;
}

void Renderer::aimStrips(bool jump) {
    bool anySolo = false;
    for (const TrackState& st : tracks_) anySolo = anySolo || st.strip.solo;
    for (TrackState& st : tracks_) {
        const Strip& s = st.strip;
        const bool audible = !s.mute && (!anySolo || s.solo);
        const float g = audible ? stripLevelToGain(s.level) : 0.f;
        float pl, pr;
        panToGains(s.pan, pl, pr);
        const float targets[4] = {g * pl, g * pr, sendLevelToGain(s.send[0]), sendLevelToGain(s.send[1])};
        Ramp* ramps[4] = {&st.gainL, &st.gainR, &st.send[0], &st.send[1]};
        for (int i = 0; i < 4; ++i) {
            if (jump) ramps[i]->jump(targets[i]);
            else ramps[i]->aim(targets[i]);
        }
    }
}

void Renderer::setParam(int track, int slot, int index, float value) {
    if ((slot == kSlotMod || slot == kSlotModB) && track != kMasterTrack) {
        modSetParam(track, slot == kSlotModB ? kModB : kModA, index, value);
        return;
    }
    SlotState* sl = slotState(track, slot);
    if (!sl || index < 0 || index >= kParamsPerModule) return;
    const float v = value >= 0.f ? (value <= 1.f ? value : 1.f) : 0.f;
    sl->base[index] = v;
    const uint32_t bit = 1u << index;
    if ((sl->valid & bit) && !(sl->autoPrev & bit) && v != sl->sent[index]) {
        sendParam(track, slot, index, v);
        sl->sent[index] = v;
    }
}

void Renderer::holdParam(int track, int slot, int index, float value) {
    if (track < 0 || track >= kTracks || slot < 0 || slot >= kSoundSlots || index < 0 || index >= kParamsPerModule) return;
    const float v = value >= 0.f ? (value <= 1.f ? value : 1.f) : 0.f;
    TrackState& st = tracks_[track];
    st.held[slot] |= 1u << index;
    st.heldAt[slot][index] = v;
    const int n = eventCount_;
    pushEvent(EngineEventType::ParamHeld, track, index, v, pos_);
    if (eventCount_ > n) events_[n].slot = (uint8_t)slot;   // full: the event is lost, the hand is not
}

void Renderer::letParam(int track, int slot, int index) {
    if (track < 0 || track >= kTracks || slot < 0 || slot >= kSoundSlots || index < 0 || index >= kParamsPerModule) return;
    TrackState& st = tracks_[track];
    if (!(st.held[slot] & (1u << index))) return;
    st.held[slot] &= ~(1u << index);
    const int n = eventCount_;
    pushEvent(EngineEventType::ParamLet, track, index, st.heldAt[slot][index], pos_);
    if (eventCount_ > n) events_[n].slot = (uint8_t)slot;   // full: the event is lost, the hand is not
}

void Renderer::setStrip(int track, const Strip& strip) {
    if (track < 0 || track >= kTracks) return;
    Strip s = strip;
    s.level = clamp(s.level >= 0.f ? s.level : 0.f, 0.f, 1.f);
    s.pan = clamp(s.pan >= 0.f ? s.pan : 0.f, 0.f, 1.f);
    s.send[0] = clamp(s.send[0] >= 0.f ? s.send[0] : 0.f, 0.f, 1.f);
    s.send[1] = clamp(s.send[1] >= 0.f ? s.send[1] : 0.f, 0.f, 1.f);
    tracks_[track].strip = s;
    aimStrips(false);
}

void Renderer::setMasterLevel(float level) {
    masterLevel_ = clamp(level >= 0.f ? level : 0.f, 0.f, 1.f);
    masterGain_.aim(masterLevelToGain(masterLevel_));
}

void Renderer::noteOn(int track, int note, float velocity) {
    if (track < 0 || track >= kTracks || note < 0 || note > 127) return;
    const float v = clamp(velocity >= 0.f ? velocity : 0.f, 0.f, 1.f);
    if (mods_.instrument[track]) mods_.instrument[track]->noteOn(note, v);
    modTracks_[track].keyStarted();
    pushEvent(EngineEventType::NoteOn, track, note, v, pos_);
}

void Renderer::noteOff(int track, int note) {
    if (track < 0 || track >= kTracks || note < 0 || note > 127) return;
    if (mods_.instrument[track]) mods_.instrument[track]->noteOff(note);
    pushEvent(EngineEventType::NoteOff, track, note, 0.f, pos_);
}

void Renderer::setBend(int track, float semitones) {
    if (track < 0 || track >= kTracks) return;
    if (mods_.instrument[track]) mods_.instrument[track]->setPitchBend(semitones);
}

void Renderer::setMod(int track, float amount) {
    if (track < 0 || track >= kTracks) return;
    if (mods_.instrument[track]) mods_.instrument[track]->setMod(clamp(amount >= 0.f ? amount : 0.f, 0.f, 1.f));
}

void Renderer::play() {
    if (playing_) return;
    playing_ = true;
    counting_ = false;
    scrubTarget_ = 0.f;
    scrubNow_ = 0.0;
    pushEvent(EngineEventType::Started, -1, 0, 0.f, pos_);
}

void Renderer::stop() {
    counting_ = false;
    if (!playing_) return;
    playing_ = false;
    for (int t = 0; t < kTracks; ++t) releaseClipNotes(t);
    pushEvent(EngineEventType::Stopped, -1, 0, 0.f, pos_);
}

void Renderer::scrub(float rate) {
    if (!(rate == rate)) rate = 0.f;
    scrubTarget_ = playing_ ? 0.f : clamp(rate, -kMaxScrubRate, kMaxScrubRate);
}

void Renderer::countIn(float clickLevel, int bars) {
    if (playing_) return;
    const Snapshot& s = *snap_;
    counting_ = true;
    countPos_ = 0;
    countBar_ = s.sigNum > 0 ? s.sigNum : 4;
    countBeats_ = countBar_ * clamp(bars, 1, 2);
    countBeat_ = (double)((int64_t)kPPQ * 4 / s.sigDen) * s.framesPerTick;
    countLevel_ = clamp(clickLevel >= 0.f ? clickLevel : 0.f, 0.f, 1.f);
    scrubTarget_ = 0.f;
    scrubNow_ = 0.0;
}

void Renderer::locate(int64_t tapeFrame) {
    // A tape that is moving jumps: the next block crossfades each track's tape audio from the
    // old place to the new one (renderTrack), and the machine is left running. Of several
    // jumps before one block, the place the tape really was is the one to fade from.
    const bool moving = (playing_ || scrubNow_ != 0.0) && printTrack_ < 0;
    if (moving && !jumped_) {
        jumped_ = true;
        jumpFrom_ = pos_;
    }
    pos_ = (double)clamp<int64_t>(tapeFrame, 0, kTapeFrames);
    if (scrubTarget_ == 0.f) scrubNow_ = 0.0;   // a tape that was coasting to a stop stays where it is put
    for (int t = 0; t < kTracks; ++t) releaseClipNotes(t);
    loopPass_ = 0;
    if (moving) return;
    // Standing still: a fresh start, the same every time.
    clickPos_ = -1;
    wobble_.reset(kTapeSeed);
    hiss_.reset(kTapeSeed);
    colour_.reset(kTapeSeed);
}

void Renderer::setTapeRate(float rate) {
    if (!(rate == rate)) return;
    rate_ = clamp(rate, kMinTapeRate, kMaxTapeRate);
}

void Renderer::setMetronome(float level) { metronome_ = clamp(level >= 0.f ? level : 0.f, 0.f, 1.f); }

void Renderer::panic() {
    for (int t = 0; t < kTracks; ++t) {
        tracks_[t].soundingCount = 0;
        for (uint32_t& held : tracks_[t].held) held = 0;
        if (Instrument* m = mods_.instrument[t]) {
            m->allNotesOff();
            m->reset();
        }
        for (int k = 0; k < 2; ++k)
            if (mods_.fx[t][k]) mods_.fx[t][k]->reset();
        if (mods_.mod[t]) mods_.mod[t]->reset();
        if (mods_.modB[t]) mods_.modB[t]->reset();
        tracks_[t].playback.reset();
        tracks_[t].regionTail = 0;
    }
    for (int k = 0; k < 2; ++k) {
        if (mods_.sendFx[k]) mods_.sendFx[k]->reset();
        buses_[k].reset();
    }
    if (mods_.masterFx) mods_.masterFx->reset();
    chain_.reset();
    colour_.clear();
    limiter_.reset();
    clickPos_ = -1;
}

void Renderer::setPrintMode(int track, int64_t frameFrom, int64_t frameTo) {
    printTrack_ = clamp(track, 0, kTracks - 1);
    winFrom_ = (double)frameFrom;
    winTo_ = (double)frameTo;
}

// ---- clip notes ----

void Renderer::clipNoteOn(int track, int pitch, float velocity, double offFrame) {
    TrackState& st = tracks_[track];
    Instrument* inst = mods_.instrument[track];
    // The same pitch is still sounding: end it first, so its late note-off cannot cut this one.
    for (int i = 0; i < st.soundingCount; ++i) {
        if (st.sounding[i].pitch != pitch) continue;
        if (inst) inst->noteOff(pitch);
        st.sounding[i] = st.sounding[--st.soundingCount];
        break;
    }
    if (st.soundingCount == kMaxClipNotes) {
        int oldest = 0;
        for (int i = 1; i < st.soundingCount; ++i)
            if (st.sounding[i].off < st.sounding[oldest].off) oldest = i;
        if (inst) inst->noteOff(st.sounding[oldest].pitch);
        st.sounding[oldest] = st.sounding[--st.soundingCount];
    }
    st.sounding[st.soundingCount].off = offFrame;
    st.sounding[st.soundingCount].pitch = (uint8_t)pitch;
    ++st.soundingCount;
    ++st.notesStarted;
    modTracks_[track].keyStarted();
    if (inst) inst->noteOn(pitch, velocity);
}

void Renderer::releaseClipNotes(int track) {
    TrackState& st = tracks_[track];
    Instrument* inst = mods_.instrument[track];
    if (inst)
        for (int i = 0; i < st.soundingCount; ++i) inst->noteOff(st.sounding[i].pitch);
    st.soundingCount = 0;
}

void Renderer::dueClipNoteOffs(int track, double before) {
    TrackState& st = tracks_[track];
    Instrument* inst = mods_.instrument[track];
    for (int i = 0; i < st.soundingCount;) {
        if (st.sounding[i].off < before) {
            if (inst) inst->noteOff(st.sounding[i].pitch);
            st.sounding[i] = st.sounding[--st.soundingCount];
        } else {
            ++i;
        }
    }
}

// The tape is running backwards and is now at `above`: lets go of every note whose start has
// been passed.
void Renderer::dueClipNoteOffsReverse(int track, double above) {
    TrackState& st = tracks_[track];
    Instrument* inst = mods_.instrument[track];
    for (int i = 0; i < st.soundingCount;) {
        if (st.sounding[i].off > above) {
            if (inst) inst->noteOff(st.sounding[i].pitch);
            st.sounding[i] = st.sounding[--st.soundingCount];
        } else {
            ++i;
        }
    }
}

// Starts every clip note whose start lands in [from, to) on the tape (frames).
// With `reverse` (the tape running backwards over that stretch) it instead starts every note
// whose end lands in (from, to], to be let go when the tape reaches its start: the notes of a
// clip play in reverse order, each for its written length.
void Renderer::fireClipNotes(int track, double from, double to, bool reverse, bool chordLane) {
    const Snapshot& s = *snap_;
    const TrackSnap& ts = s.tracks[(size_t)track];
    const std::vector<std::shared_ptr<const Clip>>& clips = chordLane ? ts.laneClip : ts.lane->clips;
    const std::vector<ClipAux>& auxes = chordLane ? ts.laneAux : ts.clips;
    const int nclips = (int)clips.size();
    if (nclips == 0 || !(to > from)) return;

    const double fpt = s.framesPerTick;
    // Clips that follow the chord lane (model/chord_follow.h): the chord at a note's written start
    // says what it plays. Pads never move.
    const Instrument* inst = mods_.instrument[track];
    const bool pitched = !s.chords.empty() && !(inst && inst->info().kind == ModuleKind::Drum);
    // One tick of slack either side: note frames are rounded, the window is not.
    const double tickFrom = from / fpt - 1.0, tickTo = to / fpt + 1.0;

    int lo = 0, hi = nclips;   // the first clip that ends after the window's start
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        const Clip& c = *clips[(size_t)mid];
        if ((double)(c.start + c.length) <= tickFrom) lo = mid + 1;
        else hi = mid;
    }

    for (int ci = lo; ci < nclips; ++ci) {
        const Clip& c = *clips[(size_t)ci];
        if ((double)c.start >= tickTo) break;
        const ClipAux& aux = auxes[(size_t)ci];
        const int nnotes = (int)c.notes.size();
        const int64_t content = aux.content;
        if (nnotes == 0 || content <= 0 || c.length <= 0) continue;
        // A pattern's notes play by its steps (model/pattern.h): their chance is diced by where
        // they fall on the tape, and a ratchet spreads across the step, not the note.
        const int32_t patStep = isPattern(c) ? patternStep(c) : 0;

        const double l0 = tickFrom - (double)c.start, l1 = tickTo - (double)c.start;
        int64_t passFirst = (int64_t)std::floor((l0 - (double)aux.before) / (double)content);
        int64_t passLast = (int64_t)std::floor(l1 / (double)content);
        if (passLast > (c.length - 1) / content) passLast = (c.length - 1) / content;
        // Backwards, a note is found by its end, and it may have started a pass or more earlier.
        if (reverse) passFirst = passLast - kMaxPassesBack;
        // Ratchets of a long note can reach back over many passes of a short loop; look at the nearest few.
        if (passFirst < passLast - kMaxPassesBack) passFirst = passLast - kMaxPassesBack;
        if (passFirst < 0) passFirst = 0;
        const double clipEnd = (double)std::llround((double)(c.start + c.length) * fpt);

        for (int64_t pass = passFirst; pass <= passLast; ++pass) {
            const int64_t base = c.start + pass * content;     // tape tick where this pass begins
            const int64_t passLen = std::min<int64_t>(content, c.start + c.length - base);
            const double w0 = tickFrom - (double)base - (double)aux.before;
            const double w1 = tickTo - (double)base + (double)aux.after;

            int a = 0, b = nnotes;   // the first note written at or after w0
            while (a < b) {
                const int mid = (a + b) / 2;
                if ((double)c.notes[(size_t)mid].start < w0) a = mid + 1;
                else b = mid;
            }
            // Backwards, notes are found by where they end, which their order does not give:
            // look at every note that starts no more than the clip's longest note before
            // the window.
            if (reverse) {
                const double r0 = w0 - (double)aux.longest;
                a = 0;
                b = nnotes;
                while (a < b) {
                    const int mid = (a + b) / 2;
                    if ((double)c.notes[(size_t)mid].start < r0) a = mid + 1;
                    else b = mid;
                }
            }
            for (int ni = a; ni < nnotes; ++ni) {
                const Note& n = c.notes[(size_t)ni];
                if ((double)n.start > w1 || n.start >= passLen) break;
                if (n.start < 0 || n.chance == 0) continue;

                double local = swingTick((double)(base + n.start), s.swing) - (double)base + (double)n.micro;
                local = clamp(local, 0.0, (double)(passLen - 1));
                const double fireTick = (double)base + local;
                const int reps = clamp((int)n.ratchet, 1, (int)kMaxRatchet);
                const double len = (double)(n.length > 1 ? n.length : 1);
                auto pitchOf = [&]() {
                    const int written = n.pitch > 127 ? 127 : (int)n.pitch;
                    if (!pitched || aux.follow == FollowMode::Off || n.fixed) return written;
                    const int at = followedChord(s.arrangement->chords, base + n.start);
                    return at < 0 ? written : followNote(written, aux.written, s.chords[(size_t)at], aux.follow);
                };
                const double sub = len / (double)reps;
                // Where repeat j starts and ends, in ticks from the note's start.
                auto repeatOn = [&](int j) {
                    if (patStep <= 0) return (double)j * sub;
                    int64_t on = 0, off = 0;
                    ratchetSpan(patStep, n.length, reps, j, &on, &off);
                    return (double)on;
                };
                auto repeatOff = [&](int j) {
                    if (patStep <= 0) return j + 1 < reps ? (double)(j + 1) * sub : len;
                    int64_t on = 0, off = 0;
                    ratchetSpan(patStep, n.length, reps, j, &on, &off);
                    return (double)off;
                };
                // A pattern's notes rest together by the place their step falls on the tape;
                // any other clip's are diced by note, pass, and pass of the tape loop.
                auto rests = [&]() {
                    if (n.chance >= 100) return false;
                    if (patStep > 0) return !patternNotePlays(n, track, base + n.start);
                    return chanceRoll(c.id, (uint32_t)ni, (uint32_t)pass, loopPass_) >= (uint32_t)n.chance;
                };

                bool rolled = false;
                for (int j = 0; j < reps; ++j) {
                    const double f = (double)std::llround((fireTick + repeatOn(j)) * fpt);
                    // Where the tape holds audio on this track, the chord lane's part is in it already
                    // (printed, bounced, or recorded): the audio plays alone.
                    if (chordLane && regionAt(ts.regions, (int64_t)f)) continue;
                    if (reverse) {
                        // The same note as forwards, entered from its far end.
                        const double endTick = fireTick + repeatOff(j);
                        double end = (double)std::llround(endTick * fpt);
                        if (end > clipEnd) end = clipEnd;
                        if (f >= clipEnd || end <= f) continue;
                        if (end <= from || end > to) continue;
                        if (rests()) break;
                        const int rpitch = pitchOf();
                        const int rvel = clamp((int)n.velocity, 1, 127);
                        clipNoteOn(track, rpitch, (float)rvel / 127.f, f);
                        continue;
                    }
                    if (f < from || f >= to || f >= clipEnd) continue;
                    if (f < winFrom_ || f >= winTo_) continue;
                    if (!rolled) {
                        rolled = true;
                        if (rests()) break;
                    }
                    const double offTick = fireTick + repeatOff(j);
                    double off = (double)std::llround(offTick * fpt);
                    // A gliding note is held into the next one, so a legato synth slides.
                    if (n.glide && j + 1 == reps) off += (double)kGlideOverlapFrames;
                    if (off > clipEnd) off = clipEnd;
                    const int pitch = pitchOf();
                    const int vel = clamp((int)n.velocity, 1, 127);
                    clipNoteOn(track, pitch, (float)vel / 127.f, off);
                }
            }
        }
    }
}

// Sets automated parameters for this block and puts back those whose automation has ended.
void Renderer::automate(int track, bool running, double tick) {
    TrackState& st = tracks_[track];
    if (running) {
        const TrackSnap& ts = snap_->tracks[(size_t)track];
        const Clip* c = ts.lane->clips.empty() ? nullptr : clipAt(*ts.lane, tick);
        // A pattern's lanes are its step locks, which lockSteps() has already set, and moves are
        // moveParams()'s: what is left are the lanes of before wave 11.
        if (c && !c->lanes.empty() && !isPattern(*c)) {
            double local = tick - (double)c->start;
            if (c->loopLength > 0 && c->loopLength < c->length) local = std::fmod(local, (double)c->loopLength);
            for (const AutoLane& lane : c->lanes) {
                if (lane.curve || lane.slot > 2 || lane.param >= kParamsPerModule || lane.points.empty()) continue;
                SlotState& sl = st.slots[lane.slot];
                const uint32_t bit = 1u << lane.param;
                if (st.held[lane.slot] & bit) continue;
                const float raw = evalLane(lane, local);
                if (raw < 0.f) continue;   // kNoLock: the sound's own value here
                const float v = raw <= 1.f ? raw : 1.f;
                sl.autoNow |= bit;
                if ((sl.valid & bit) && v != sl.sent[lane.param]) {
                    sendParam(track, lane.slot, lane.param, v);
                    sl.sent[lane.param] = v;
                }
            }
        }
    }
    for (int slot = 0; slot < 3; ++slot) {
        SlotState& sl = st.slots[slot];
        const uint32_t ended = sl.autoPrev & ~sl.autoNow;
        if (ended) {
            for (int i = 0; i < kParamsPerModule; ++i) {
                const uint32_t bit = 1u << i;
                if (!(ended & bit) || !(sl.valid & bit) || sl.base[i] == sl.sent[i]) continue;
                sendParam(track, slot, i, sl.base[i]);
                sl.sent[i] = sl.base[i];
            }
        }
        sl.autoPrev = sl.autoNow;
        sl.autoNow = 0;
    }
}

// Finds the beat, if any, that falls in this block's stretch of tape.
void Renderer::scheduleClicks(const Segment* seg, int nseg, double step, int& clickAt, bool& accent) {
    const Snapshot& s = *snap_;
    const double fpt = s.framesPerTick;
    const int64_t beatTicks = (int64_t)kPPQ * 4 / s.sigDen;
    for (int k = 0; k < nseg; ++k) {
        const double a = seg[k].start, b = a + (double)seg[k].count * step;
        int64_t beat = (int64_t)std::floor(a / fpt / (double)beatTicks);
        if (beat < 0) beat = 0;
        for (int tries = 0; tries < 4; ++tries, ++beat) {
            const double f = (double)std::llround((double)(beat * beatTicks) * fpt);
            if (f < a) continue;
            if (f >= b) break;
            int at = seg[k].first + (int)std::ceil((f - a) / step);
            if (at >= kBlock) at = kBlock - 1;
            clickAt = at;
            accent = beat % s.sigNum == 0;
        }
    }
}

// ---- regions ----

// Reads n samples of a track's regions at tape positions q0 + i * step. Returns false, with
// the output zeroed, when no region is near.
bool Renderer::readRegions(const TrackSnap& ts, double q0, double step, int n, float* l, float* r) const {
    const std::vector<RegionPlay>& regs = ts.regions;
    const int count = (int)regs.size();
    const double qLast = q0 + (double)(n - 1) * step;
    // Every tape frame the interpolator can touch: one before the lowest position, two after the highest.
    const int64_t lo = (int64_t)std::floor(step >= 0.0 ? q0 : qLast) - 1;
    const int64_t hi = (int64_t)std::floor(step >= 0.0 ? qLast : q0) + 2;

    const int ri = firstRegionEndingAfter(regs, lo);
    if (ri >= count || regs[(size_t)ri].start > hi) {
        std::memset(l, 0, sizeof(float) * (size_t)n);
        std::memset(r, 0, sizeof(float) * (size_t)n);
        return false;
    }
    const RegionPlay& g = regs[(size_t)ri];

    // At exactly normal speed, forwards or backwards, on whole frames: copy, do not interpolate.
    if ((step == 1.0 || step == -1.0) && q0 == std::floor(q0)) {
        const int64_t first = (int64_t)q0;
        const int dir = step > 0.0 ? 1 : -1;
        const int64_t a = dir > 0 ? first : first - (n - 1);
        const int64_t b = dir > 0 ? first + (n - 1) : first;
        if (a >= g.plainFrom && b < g.plainTo) {
            const int16_t* p = g.pcm + 2 * takeIndex(g, first);
            const int stride = 2 * (g.region.reversed ? -dir : dir);
            const float scale = g.scale;
            for (int i = 0; i < n; ++i) {
                l[i] = (float)p[0] * scale;
                r[i] = (float)p[1] * scale;
                p += stride;
            }
            return true;
        }
        int cur = ri;
        for (int i = 0; i < n; ++i) tapAt(regs, cur, first + (int64_t)dir * i, l[i], r[i]);
        return true;
    }

    // Wholly inside one region, clear of its fades: read the take directly.
    if (lo >= g.plainFrom && hi < g.plainTo) {
        const float scale = g.scale;
        if (!g.region.reversed) {
            const int64_t shift = g.region.offset - g.start;
            for (int i = 0; i < n; ++i) {
                const double q = q0 + (double)i * step;
                const double whole = std::floor(q);
                const float t = (float)(q - whole);
                const int16_t* p = g.pcm + 2 * ((int64_t)whole + shift - 1);
                l[i] = hermite4((float)p[0], (float)p[2], (float)p[4], (float)p[6], t) * scale;
                r[i] = hermite4((float)p[1], (float)p[3], (float)p[5], (float)p[7], t) * scale;
            }
        } else {
            const int64_t flip = g.region.offset + g.region.length - 1 + g.start;
            for (int i = 0; i < n; ++i) {
                const double q = q0 + (double)i * step;
                const double whole = std::floor(q);
                const float t = (float)(q - whole);
                // The take runs backwards along the tape: the frame after this one is the take's previous frame.
                const int16_t* p = g.pcm + 2 * (flip - (int64_t)whole - 2);
                l[i] = hermite4((float)p[6], (float)p[4], (float)p[2], (float)p[0], t) * scale;
                r[i] = hermite4((float)p[7], (float)p[5], (float)p[3], (float)p[1], t) * scale;
            }
        }
        return true;
    }

    // Near an edge, a fade, or a gap between regions: take each point the careful way.
    int cur = ri;
    for (int i = 0; i < n; ++i) {
        const double q = q0 + (double)i * step;
        const double whole = std::floor(q);
        const float t = (float)(q - whole);
        const int64_t x = (int64_t)whole;
        float a[4], b[4];
        for (int k = 0; k < 4; ++k) tapAt(regs, cur, x - 1 + k, a[k], b[k]);
        l[i] = hermite4(a[0], a[1], a[2], a[3], t);
        r[i] = hermite4(b[0], b[1], b[2], b[3], t);
    }
    return true;
}

// ---- one block ----

uint32_t Renderer::clipNotesStarted() const {
    uint32_t n = 0;
    for (const TrackState& st : tracks_) n += st.notesStarted;
    return n;
}

// One track's events at the block's edge: pattern locks and moves, clip notes, older automation,
// modulation, and transposition, in that order, before any of its audio. Like renderTrack()
// it writes only this track's state.
void Renderer::trackEvents(int t) {
    const BlockInfo& b = blk_;
    TrackState& st = tracks_[t];
    const int dir = b.forward ? 1 : (b.backward ? -1 : 0);
    // Notes started in the other direction are let go when the tape turns round.
    if (dir != st.clipDir) {
        if (st.soundingCount > 0) releaseClipNotes(t);
        st.clipDir = dir;
    }
    // The chord lane's part, for a track that plays it: on an instrument that plays notes, not pads.
    const bool lanePart = !snap_->tracks[(size_t)t].laneClip.empty() && mods_.instrument[t] &&
                          mods_.instrument[t]->info().kind == ModuleKind::Synth;
    lockSteps(t, b.running, b.lockTick);
    moveParams(t, b.running, b.lockTick);
    if (b.forward) {
        if (b.wrapped) releaseClipNotes(t);
        else dueClipNoteOffs(t, b.noteTo);
        fireClipNotes(t, b.noteFrom, b.noteTo);
        if (lanePart) fireClipNotes(t, b.noteFrom, b.noteTo, false, true);
    } else if (b.backward) {
        // Backwards, a clip plays its notes in reverse order: each starts where it ends
        // and is let go where it starts.
        if (b.wrapped) releaseClipNotes(t);
        else dueClipNoteOffsReverse(t, b.noteFrom);
        fireClipNotes(t, b.noteFrom, b.noteTo, true);
        if (lanePart) fireClipNotes(t, b.noteFrom, b.noteTo, true, true);
    } else if (st.soundingCount > 0) {
        releaseClipNotes(t);   // stopped, or at an end of the tape
    }
    automate(t, b.running, b.p0 / snap_->framesPerTick);
    if (mods_.mod[t] || mods_.modB[t]) modulate(t, b.p0, b.running);
    Instrument* inst = mods_.instrument[t];
    if (inst && st.transpose != b.transpose) {
        inst->setTranspose(b.transpose);
        st.transpose = b.transpose;
    }
}

void Renderer::Mend::run(float* l, float* r, bool alone) {
    if (left > 0) {
        if (left == kMendBlocks) {
            step[0] = last[0] - (alone ? 0.f : l[0]);
            step[1] = last[1] - (alone ? 0.f : r[0]);
        }
        const int done = (kMendBlocks - left) * kBlock;
        for (int i = 0; i < kBlock; ++i) {
            const float u = 1.f - ((float)(done + i) / (float)(kMendBlocks * kBlock));
            const float w = u * u * (3.f - 2.f * u);
            l[i] += step[0] * w;
            r[i] += step[1] * w;
        }
        --left;
    }
    last[0] = l[kBlock - 1];
    last[1] = r[kBlock - 1];
}

// One track's part of the block: its events, then what its tape plays, its instrument, its
// effects, and its strip, into the track's own buffers. It reads the snapshot and blk_, and
// writes only this track's state, so any thread may run it while others run other tracks (see
// renderer.h).
void Renderer::renderTrack(int t) {
    const Snapshot& s = *snap_;
    const BlockInfo& b = blk_;
    const TrackSnap& ts = s.tracks[(size_t)t];
    TrackState& st = tracks_[t];
    TrackWork& w = work_[t];
    float* const tl = w.l;
    float* const tr = w.r;
    float* const rl = w.rl;
    float* const rr = w.rr;
    const float ramp = 1.f / (float)kBlock;
    const bool timed = profiling_;
    uint64_t mark = timed ? nowNs() : 0;

    trackEvents(t);
    if (timed) {
        const uint64_t now = nowNs();
        profile_.eventNs[t] += now - mark;
        mark = now;
    }
    Instrument* inst = (mods_.instrument[t] && ts.instrument.on) ? mods_.instrument[t] : nullptr;
    Effect* fx0 = (mods_.fx[t][0] && ts.fx[0].on) ? mods_.fx[t][0] : nullptr;
    Effect* fx1 = (mods_.fx[t][1] && ts.fx[1].on) ? mods_.fx[t][1] : nullptr;

    float gl0, gr0;
    const float gl1 = st.gainL.advance(gl0), gr1 = st.gainR.advance(gr0);
    w.sg1[0] = st.send[0].advance(w.sg0[0]);
    w.sg1[1] = st.send[1].advance(w.sg0[1]);
    w.mixed = false;

    // What the tape plays on this track.
    bool regionAudio = false;
    if (!ts.regions.empty()) {
        bool any = false;
        if (b.nseg > 0) {
            if (b.covered < kBlock) zero(rl, rr);
            for (int k = 0; k < b.nseg; ++k)
                any = readRegions(ts, b.seg[k].start, b.eff, b.seg[k].count, rl + b.seg[k].first, rr + b.seg[k].first) || any;
        }
        if (b.jumped) {
            // The tape jumped: fade from what would have played, carried straight on from
            // the old place at this block's rate, into what plays now.
            float ol[kBlock], orr[kBlock];
            const double step = b.eff != 0.0 ? b.eff : 1.0;
            if (readRegions(ts, b.jumpFrom, step, kBlock, ol, orr)) {
                if (!any) zero(rl, rr);
                for (int i = 0; i < kBlock; ++i) {
                    const float w = fadeIn_[i];
                    rl[i] = ol[i] + (rl[i] - ol[i]) * w;
                    rr[i] = orr[i] + (rr[i] - orr[i]) * w;
                }
                any = true;
            } else if (any) {
                for (int i = 0; i < kBlock; ++i) {
                    rl[i] *= fadeIn_[i];
                    rr[i] *= fadeIn_[i];
                }
            }
        }
        if (any && b.scrub) {
            // The scrub's level, before the playback stage so its filter rings out from
            // what was heard.
            const float dg = (b.scrubTo - b.scrubFrom) * ramp;
            for (int i = 0; i < kBlock; ++i) {
                const float g = b.scrubFrom + dg * (float)i;
                rl[i] *= g;
                rr[i] *= g;
            }
        }
        if (any) {
            st.regionTail = st.playback.active() ? kRegionTailBlocks : 0;
            regionAudio = true;
        } else if (st.regionTail > 0) {
            --st.regionTail;
            zero(rl, rr);
            regionAudio = true;   // let the playback filter ring out
        }
        if (regionAudio) {
            st.playback.process(rl, rr, kBlock);
            if (b.dropGain != 1.f) {
                const float dropGain = b.dropGain;
                for (int i = 0; i < kBlock; ++i) {
                    rl[i] *= dropGain;
                    rr[i] *= dropGain;
                }
            }
        }
        if (timed) {
            const uint64_t now = nowNs();
            profile_.tapeNs[t] += now - mark;
            mark = now;
        }
    }

    if (!inst && !regionAudio && !fx0 && !fx1 && st.mendInst.left == 0 && st.mendFx.left == 0) {
        st.mendInst.silent();
        st.mendFx.silent();
        st.peak[0] *= kPeakDecay;
        st.peak[1] *= kPeakDecay;
        return;
    }

    if (inst) {
        inst->render(tl, tr, kBlock, b.clock);
        if (timed) {
            const uint64_t now = nowNs();
            profile_.instNs[t] += now - mark;
            mark = now;
        }
        st.mendInst.run(tl, tr);
        if (t == tapTrack_) {
            // For a recording straight to tape: the instrument alone, as a print takes it.
            std::memcpy(tapL_, tl, sizeof(float) * kBlock);
            std::memcpy(tapR_, tr, sizeof(float) * kBlock);
            tapHas_ = true;
        }
        if (regionAudio) {
            for (int i = 0; i < kBlock; ++i) {
                tl[i] += rl[i];
                tr[i] += rr[i];
            }
        }
    } else if (regionAudio) {
        std::memcpy(tl, rl, sizeof(float) * kBlock);
        std::memcpy(tr, rr, sizeof(float) * kBlock);
    } else {
        zero(tl, tr);
    }
    if (!inst) {
        if (st.mendInst.left > 0) st.mendInst.run(tl, tr, true);   // to an empty slot: what sounded eases out
        st.mendInst.silent();
    }

    if (modTracks_[t].listen) modTracks_[t].hear(tl, tr, kBlock, false);
    if (fx0) {
        if (timed) mark = nowNs();
        fx0->process(tl, tr, kBlock, b.clock);
        if (timed) profile_.fxNs[t][0] += nowNs() - mark;
    }
    if (fx1) {
        if (timed) mark = nowNs();
        fx1->process(tl, tr, kBlock, b.clock);
        if (timed) profile_.fxNs[t][1] += nowNs() - mark;
    }
    st.mendFx.run(tl, tr);
    if (modTracks_[t].listen) modTracks_[t].hear(tl, tr, kBlock, true);

    // Level, pan, mute, and solo as one pair of gains, eased across the block. The sums into
    // the master and the sends come later, in track order, on the calling thread.
    const float dl = (gl1 - gl0) * ramp, dr = (gr1 - gr0) * ramp;
    float pl = 0.f, pr = 0.f;
    for (int i = 0; i < kBlock; ++i) {
        const float l = tl[i] * (gl0 + dl * (float)i);
        const float r = tr[i] * (gr0 + dr * (float)i);
        tl[i] = l;
        tr[i] = r;
        const float al = std::fabs(l), ar = std::fabs(r);
        if (al > pl) pl = al;
        if (ar > pr) pr = ar;
    }
    st.peak[0] = std::max(pl, st.peak[0] * kPeakDecay);
    st.peak[1] = std::max(pr, st.peak[1] * kPeakDecay);
    w.mixed = true;
}

void Renderer::runTrack(int track) {
    const uint64_t began = nowNs();
    renderTrack(track);
    const uint64_t took = nowNs() - began;
    work_[track].ns = took < 0xffffffffu ? (uint32_t)took : 0xffffffffu;
}

void Renderer::renderBlock(float* left, float* right) {
    const Snapshot& s = *snap_;
    const double fpt = s.framesPerTick;
    const bool print = printTrack_ >= 0;
    const bool timed = profiling_;
    uint64_t mark = timed ? nowNs() : 0;

    // -- the count-in: a bar of clicks with the tape still, then the transport starts --
    int countClickAt = -1;
    bool countAccent = false, startAfterCount = false;
    const bool wasCounting = counting_ && !print;
    if (wasCounting) {
        for (int k = 0; k < countBeats_; ++k) {
            const int64_t f = (int64_t)std::llround((double)k * countBeat_);
            if (f < countPos_ || f >= countPos_ + kBlock) continue;
            countClickAt = (int)(f - countPos_);
            countAccent = k % countBar_ == 0;
        }
        countPos_ += kBlock;
        if ((double)countPos_ >= (double)countBeats_ * countBeat_) {
            counting_ = false;
            startAfterCount = true;   // from the next block on
        }
    }

    // -- scrubbing: the stopped tape pulled by hand, its rate gliding to what was asked --
    const bool wasPlaying = playing_;
    if (wasPlaying || wasCounting || print) {
        scrubNow_ = 0.0;
    } else if (scrubNow_ != (double)scrubTarget_) {
        scrubNow_ += ((double)scrubTarget_ - scrubNow_) * kScrubGlide;
        const double gap = std::fabs((double)scrubTarget_ - scrubNow_);
        if (gap < 0.002 || gap < 0.002 * std::fabs((double)scrubTarget_)) scrubNow_ = (double)scrubTarget_;
    }
    const bool scrub = !wasPlaying && scrubNow_ != 0.0;

    // -- transport: where this block's samples sit on the tape --
    const bool running = wasPlaying || scrub;
    double p0 = pos_, eff = 0.0;
    Segment seg[2];
    int nseg = 0;
    bool wrapped = false, hitEnd = false;
    double noteFrom = 0.0, noteTo = 0.0, wrapTo = 0.0;
    float dropGain = 1.f;

    if (running) {
        const float wob = (print || scrub) ? 0.f : wobble_.next();
        if (!print && !scrub) dropGain = wobble_.gain();
        eff = scrub ? scrubNow_ : (double)(print ? 1.f : rate_) * (1.0 + (double)wob);
        // At exactly normal speed play whole frames, so regions are copied, not interpolated.
        if ((eff == 1.0 || eff == -1.0) && pos_ != std::floor(pos_)) pos_ = std::floor(pos_ + 0.5);
        p0 = pos_;
        const double p1 = p0 + eff * (double)kBlock;
        const bool loop = s.loopValid && !print && !scrub;
        const double li = (double)s.loopInFrame, lo = (double)s.loopOutFrame, len = lo - li;
        const double tapeEnd = (double)kTapeFrames;

        if (eff > 0.0) {
            if (loop && p0 < lo && p1 >= lo) {
                const int nA = samplesBelow(p0, eff, lo);
                if (nA > 0) seg[nseg++] = {p0, 0, nA};
                if (nA < kBlock) seg[nseg++] = {p0 + (double)nA * eff - len, nA, kBlock - nA};
                pos_ = p1 - len;
                wrapped = true;
                wrapTo = li;
                noteFrom = li;
                noteTo = pos_;
            } else if (p1 >= tapeEnd) {
                const int nA = samplesBelow(p0, eff, tapeEnd);
                if (nA > 0) seg[nseg++] = {p0, 0, nA};
                pos_ = tapeEnd;
                hitEnd = true;
            } else {
                seg[nseg++] = {p0, 0, kBlock};
                pos_ = p1;
                noteFrom = p0;
                noteTo = p1;
            }
        } else if (eff < 0.0) {
            if (loop && p0 >= li && p0 <= lo && p1 < li) {
                const int nA = samplesAtOrAbove(p0, eff, li);
                if (nA > 0) seg[nseg++] = {p0, 0, nA};
                if (nA < kBlock) seg[nseg++] = {p0 + (double)nA * eff + len, nA, kBlock - nA};
                pos_ = p1 + len;
                wrapped = true;
                wrapTo = lo;
                noteFrom = pos_;
                noteTo = lo;
            } else if (p1 <= 0.0) {
                const int nA = samplesAtOrAbove(p0, eff, 0.0);
                if (nA > 0) seg[nseg++] = {p0, 0, nA};
                pos_ = 0.0;
                hitEnd = true;
            } else {
                seg[nseg++] = {p0, 0, kBlock};
                pos_ = p1;
                noteFrom = p1;
                noteTo = p0;
            }
        }
        // eff == 0: a tape that is not moving plays nothing.

        if (wrapped) {
            ++loopPass_;
            pushEvent(EngineEventType::LoopWrapped, -1, 0, 0.f, wrapTo);
        }
        if (hitEnd && scrub) {
            scrubNow_ = 0.0;   // a hand-pulled tape just stops at its end: no events
        } else if (hitEnd) {
            playing_ = false;
            pushEvent(EngineEventType::ReachedEnd, -1, 0, 0.f, pos_);
            pushEvent(EngineEventType::Stopped, -1, 0, 0.f, pos_);
        }
    }
    lastEff_ = eff;

    // For whoever records from this block (the tap): where it sat on the tape.
    tapHas_ = false;
    tapeBlk_.recording = wasPlaying && !print && eff > 0.0;
    tapeBlk_.wrapped = wrapped;
    tapeBlk_.jumped = jumped_;
    tapeBlk_.rate = eff;
    tapeBlk_.nseg = nseg;
    for (int k = 0; k < 2; ++k) {
        tapeBlk_.start[k] = k < nseg ? seg[k].start : 0.0;
        tapeBlk_.first[k] = k < nseg ? seg[k].first : 0;
        tapeBlk_.count[k] = k < nseg ? seg[k].count : 0;
    }

    // The tape's own level while it is scrubbed: it falls away as the tape slows to a stop,
    // as a real head's output does, and fades when the tape is wound fast.
    const float scrubFrom = scrubGain_;
    scrubGain_ = scrub ? scrubLevel(eff) : 0.f;

    // -- pitch: instruments follow the tape --
    float transpose = 0.f;
    if (running) {
        if (eff != transposeFor_) {
            transposeFor_ = eff;
            // Scrubbing keeps instruments within two octaves of their pitch.
            const double lo = scrub ? (double)kScrubSlowRate : 1.0 / 16.0, hi = scrub ? (double)kScrubTrueRate : 16.0;
            transposeNow_ = (float)(12.0 * std::log2(clamp(std::fabs(eff), lo, hi)));
        }
        transpose = transposeNow_;
    }

    // -- what each track's events at the block edge need to know (trackEvents) --
    const bool clipsPlay = running && !hitEnd && (!scrub || std::fabs(eff) <= (double)kScrubNotesRate);
    const bool forward = clipsPlay && eff > 0.0;
    blk_.running = running;
    blk_.forward = forward;
    blk_.backward = clipsPlay && eff < 0.0;
    blk_.wrapped = wrapped;
    blk_.p0 = p0;
    blk_.noteFrom = noteFrom;
    blk_.noteTo = noteTo;
    // Where this block ends, half a frame back: a pattern step that starts anywhere in the
    // block has its locks set before its notes (audio/pattern_locks.cpp).
    blk_.lockTick = (pos_ - (eff < 0.0 ? -0.5 : 0.5)) / fpt;
    blk_.transpose = transpose;

    const HostClock clock = {s.bpm, p0 / (fpt * (double)kPPQ), running, rate_};

    if (print) {
        trackEvents(printTrack_);
        Instrument* inst = mods_.instrument[printTrack_];
        if (inst && s.tracks[(size_t)printTrack_].instrument.on) inst->render(left, right, kBlock, clock);
        else zero(left, right);
        if (modTracks_[printTrack_].listen) modTracks_[printTrack_].hear(left, right, kBlock, false);
        return;
    }

    // -- tracks: each into its own buffers, on this thread or shared out (renderer.h) --
    blk_.jumped = jumped_ && !print;
    blk_.jumpFrom = jumpFrom_;
    jumped_ = false;
    blk_.eff = eff;
    blk_.nseg = nseg;
    blk_.covered = 0;
    for (int k = 0; k < nseg; ++k) {
        blk_.seg[k] = seg[k];
        blk_.covered += seg[k].count;
    }
    blk_.scrub = scrub;
    blk_.scrubFrom = scrubFrom;
    blk_.scrubTo = scrubGain_;
    blk_.dropGain = dropGain;
    blk_.clock = clock;
    if (timed) {
        const uint64_t now = nowNs();
        profile_.prepNs += now - mark;
        mark = now;
    }

    if (!runner_ && !timed) {
        // Nobody wants to know what each track costs: no looks at the clock.
        for (int t = 0; t < kTracks; ++t) renderTrack(t);
        tracksNs_ = 0;
    } else {
        // A runner is worth its hand-over only for tracks that take a while; the rest (silent
        // instruments, empty tracks) are done here.
        int shared[kTracks], nshared = 0;
        if (runner_) {
            // Dearest first, by what each cost lately. The order only changes when a track has
            // clearly overtaken its neighbour, so a track tends to stay with one thread.
            for (int i = 1; i < kTracks; ++i) {
                for (int j = i; j > 0 && work_[order_[j]].cost > 1.25f * work_[order_[j - 1]].cost; --j)
                    std::swap(order_[j], order_[j - 1]);
            }
            for (int i = 0; i < kTracks; ++i)
                if (work_[order_[i]].cost >= kShareNs) shared[nshared++] = order_[i];
        }
        if (nshared >= 2) {
            runner_->runTracks(*this, shared, nshared);
            for (int t = 0; t < kTracks; ++t)
                if (work_[t].cost < kShareNs) runTrack(t);
        } else {
            for (int t = 0; t < kTracks; ++t) runTrack(t);
        }
        uint32_t sum = 0;
        for (int t = 0; t < kTracks; ++t) {
            TrackWork& w = work_[t];
            sum += w.ns;
            // Up at once, down slowly: a track that has just come to life is shared out from
            // the next block on, and one that pauses between notes keeps its place.
            const float ns = (float)w.ns;
            w.cost = ns > w.cost ? ns : w.cost + 0.02f * (ns - w.cost);
        }
        tracksNs_ = sum;
    }
    if (timed) {
        const uint64_t now = nowNs();
        profile_.tracksWallNs += now - mark;
        mark = now;
        for (int t = 0; t < kTracks; ++t) {
            profile_.trackNs[t] += work_[t].ns;
            if (work_[t].ns > profile_.trackMaxNs[t]) profile_.trackMaxNs[t] = work_[t].ns;
        }
        ++profile_.blocks;
    }

    // -- the mix: the tracks into the master and the sends, always in track order --
    zero(ml_, mr_);
    zero(sl_[0], sr_[0]);
    zero(sl_[1], sr_[1]);
    const bool sendOn[2] = {mods_.sendFx[0] && s.master.sendFx[0].on, mods_.sendFx[1] && s.master.sendFx[1].on};
    bool fed[2] = {false, false};    // a track sent something to the bus this block
    const float ramp = 1.f / (float)kBlock;
    for (int t = 0; t < kTracks; ++t) {
        const TrackWork& w = work_[t];
        if (!w.mixed) continue;
        const float* tl = w.l;
        const float* tr = w.r;
        for (int i = 0; i < kBlock; ++i) {
            ml_[i] += tl[i];
            mr_[i] += tr[i];
        }
        for (int k = 0; k < 2; ++k) {
            if (!sendOn[k] || (w.sg0[k] <= 0.f && w.sg1[k] <= 0.f)) continue;
            fed[k] = true;
            const float sg0 = w.sg0[k];
            const float ds = (w.sg1[k] - sg0) * ramp;
            for (int i = 0; i < kBlock; ++i) {
                const float g = sg0 + ds * (float)i;
                sl_[k][i] += tl[i] * g;
                sr_[k][i] += tr[i] * g;
            }
        }
    }
    if (timed) {
        const uint64_t now = nowNs();
        profile_.mixNs += now - mark;
        mark = now;
    }

    // -- sends and master (audio/master_chain.h) --
    for (int k = 0; k < 2; ++k) {
        buses_[k].run(sendOn[k] ? mods_.sendFx[k] : nullptr, sl_[k], sr_[k], fed[k], clock, ml_, mr_);
        if (timed) {
            const uint64_t now = nowNs();
            profile_.busNs[k] += now - mark;
            mark = now;
        }
    }
    if (mods_.masterFx && s.master.fx.on) mods_.masterFx->process(ml_, mr_, kBlock, clock);
    if (timed) {
        const uint64_t now = nowNs();
        profile_.masterFxNs += now - mark;
        mark = now;
    }
    chain_.process(ml_, mr_);
    if (timed) {
        const uint64_t now = nowNs();
        profile_.chainNs += now - mark;
        mark = now;
    }

    const float hissTo = wasPlaying ? 1.f : 0.f;   // a tape pulled by hand is too slow or too brief to hiss
    colour_.process(ml_, mr_, kBlock, (float)eff, hissGain_, hissTo);
    hiss_.process(ml_, mr_, kBlock, hissGain_, hissTo);
    hissGain_ = hissTo;
    if (timed) {
        const uint64_t now = nowNs();
        profile_.machineNs += now - mark;
        mark = now;
    }

    if (metronome_ > 0.f || clickPos_ >= 0 || countClickAt >= 0) {
        int clickAt = -1;
        bool accent = false;
        float level = metronome_;
        if (forward && wasPlaying && metronome_ > 0.f) scheduleClicks(seg, nseg, eff, clickAt, accent);
        if (countClickAt >= 0) {
            clickAt = countClickAt;
            accent = countAccent;
            level = countLevel_;
        }
        if (clickAt >= 0) {
            clickPos_ = 0;
            clickAccent_ = accent;
            clickLevel_ = level;
        }
        if (clickPos_ >= 0) {
            const float* table = click_[clickAccent_ ? 1 : 0];
            for (int i = clickAt > 0 ? clickAt : 0; i < kBlock && clickPos_ < kClickLen; ++i) {
                const float v = table[clickPos_++] * clickLevel_;
                ml_[i] += v;
                mr_[i] += v;
            }
            if (clickPos_ >= kClickLen) clickPos_ = -1;
        }
    }

    limiter_.process(ml_, mr_, kBlock);

    float mg0;
    const float mg1 = masterGain_.advance(mg0);
    const float dm = (mg1 - mg0) * ramp;
    float pl = 0.f, pr = 0.f;
    for (int i = 0; i < kBlock; ++i) {
        const float g = mg0 + dm * (float)i;
        const float l = ml_[i] * g, r = mr_[i] * g;
        left[i] = l;
        right[i] = r;
        const float al = std::fabs(l), ar = std::fabs(r);
        if (al > pl) pl = al;
        if (ar > pr) pr = ar;
    }
    masterPeak_[0] = std::max(pl, masterPeak_[0] * kPeakDecay);
    masterPeak_[1] = std::max(pr, masterPeak_[1] * kPeakDecay);
    if (timed) profile_.tailNs += nowNs() - mark;

    if (startAfterCount) play();   // the downbeat: the next block is the tape's first
}

void Renderer::fillLive(LiveView& out, bool modules) const {
    out.tapePos = pos_;
    out.tapeFrame = (int64_t)std::floor(pos_);
    out.playing = playing_;
    out.scrubbing = scrubbing();
    out.counting = counting_;
    out.countBeat = counting_ && countBeat_ > 0.0 ? 1 + (int)((double)countPos_ / countBeat_) : 0;
    out.rate = (float)lastEff_;
    out.loopPass = loopPass_;
    for (int t = 0; t < kTracks; ++t) {
        out.trackPeak[t][0] = tracks_[t].peak[0];
        out.trackPeak[t][1] = tracks_[t].peak[1];
        out.modValue[t] = modTracks_[t].value;
        out.modValueB[t] = modTracks_[t].valueB;
    }
    out.masterPeak[0] = masterPeak_[0];
    out.masterPeak[1] = masterPeak_[1];
    out.limiterGain = limiter_.gain();
    for (int k = 0; k < 2; ++k) {
        out.busPeak[k][0] = buses_[k].peak(0);
        out.busPeak[k][1] = buses_[k].peak(1);
    }
    out.compReductionDb = chain_.compReductionDb();
    if (!modules) return;
    for (int t = 0; t < kTracks; ++t) {
        publishOne(mods_.instrument[t], out.instrument[t]);
        publishOne(mods_.fx[t][0], out.fx[t][0]);
        publishOne(mods_.fx[t][1], out.fx[t][1]);
        publishOne(mods_.mod[t], out.mod[t]);
        publishOne(mods_.modB[t], out.modB[t]);
    }
    publishOne(mods_.sendFx[0], out.sendFx[0]);
    publishOne(mods_.sendFx[1], out.sendFx[1]);
    publishOne(mods_.masterFx, out.masterFx);
}

}  // namespace nr
