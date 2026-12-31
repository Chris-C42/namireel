// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/document.h"

#include <algorithm>
#include <cassert>
#include <set>
#include <utility>

#include "model/compare.h"

namespace nr {

namespace {

bool validTrack(int t) { return t >= 0 && t < kTracks; }

bool hasNullTrack(const Arrangement& a) {
    for (const auto& t : a.tracks) {
        if (!t) return true;
    }
    return false;
}

// An arrangement with every track present. Returns the same pointer when nothing is missing.
ArrangementPtr mended(ArrangementPtr a) {
    if (!a) return emptyArrangement();
    if (!hasNullTrack(*a)) return a;
    const ArrangementPtr empty = emptyArrangement();
    auto copy = std::make_shared<Arrangement>(*a);
    for (int t = 0; t < kTracks; ++t) {
        if (!copy->tracks[t]) copy->tracks[t] = empty->tracks[t];
    }
    return copy;
}

uint32_t highestId(const Arrangement& a) {
    uint32_t top = 0;
    for (const auto& lane : a.tracks) {
        if (!lane) continue;
        for (const auto& c : lane->clips) {
            if (c) top = std::max(top, c->id);
        }
        for (const Region& r : lane->regions) top = std::max(top, r.id);
    }
    return top;
}

// The master's module slots: 0 the master effect, 1 and 2 the sends.
ModuleState& masterSlot(Master& m, int slot) { return slot == 0 ? m.fx : m.sendFx[size_t(slot == 2 ? 1 : 0)]; }

// Adds the takes of an arrangement, skipping lanes already seen: arrangements in the history
// share most of their lanes.
void collectTakes(const Arrangement* a, std::set<const TrackLane*>& seen, std::set<TakeId>& takes) {
    if (!a) return;
    for (const auto& lane : a->tracks) {
        if (!lane || !seen.insert(lane.get()).second) continue;
        for (const Region& r : lane->regions) {
            if (r.take != 0) takes.insert(r.take);
        }
    }
}

}  // namespace

ModuleState& moduleSlot(Sound& sound, int slot) {
    switch (slot) {
    case kSlotFx1: return sound.fx[0];
    case kSlotFx2: return sound.fx[1];
    case kSlotMod: return sound.mod;
    case kSlotModB: return sound.modB;
    default: return sound.instrument;
    }
}

const ModuleState& moduleSlot(const Sound& sound, int slot) {
    return moduleSlot(const_cast<Sound&>(sound), slot);
}

Document::Document() {
    project_.arrangement = emptyArrangement();
    revert_ = project_.sounds;
}

Document::~Document() {}

// ---- history ----

void Document::pushStep(Step&& step) {
    steps_.erase(steps_.begin() + long(cursor_), steps_.end());
    steps_.push_back(std::move(step));
    while (steps_.size() > size_t(kMaxHistory)) steps_.pop_front();
    cursor_ = steps_.size();
}

bool Document::commit(const char* label, ArrangementPtr next) {
    if (!next) return false;
    next = mended(std::move(next));
    if (next == project_.arrangement || identical(*project_.arrangement, *next)) return false;
    // Everything built with the functions of edit.h passes; this catches an arrangement put
    // together by hand that breaks a rule, in debug builds, before it reaches the audio thread.
    assert(validate(*next));

    Step step;
    step.label = label ? label : "";
    step.before = project_.arrangement;
    step.after = next;
    pushStep(std::move(step));

    project_.arrangement = std::move(next);
    // Ids set by hand, without newId(), must not be handed out again later.
    project_.nextId = std::max(project_.nextId, highestId(*project_.arrangement) + 1);
    touchArrangement();
    return true;
}

bool Document::amend(ArrangementPtr next) {
    if (!next || !canUndo() || canRedo()) return false;
    Step& step = steps_[cursor_ - 1];
    if (step.sound || step.after != project_.arrangement) return false;
    next = mended(std::move(next));
    assert(validate(*next));
    if (equal(*step.before, *next)) {
        // Back where the step began: there is nothing left to undo.
        project_.arrangement = step.before;
        steps_.pop_back();
        cursor_ = steps_.size();
    } else {
        step.after = next;
        project_.arrangement = std::move(next);
        project_.nextId = std::max(project_.nextId, highestId(*project_.arrangement) + 1);
    }
    touchArrangement();
    return true;
}

bool Document::commitWithMutes(const char* label, ArrangementPtr next, uint32_t tracks, uint32_t muted) {
    tracks &= (1u << kTracks) - 1u;
    uint32_t before = 0;
    for (int t = 0; t < kTracks; ++t) {
        if (project_.strips[size_t(t)].mute) before |= 1u << t;
    }
    if (!commit(label, std::move(next))) return false;
    Step& step = steps_[cursor_ - 1];
    step.muteTracks = tracks;
    step.muteBefore = before & tracks;
    step.muteAfter = muted & tracks;
    applyMutes(step.muteTracks, step.muteAfter);
    return true;
}

void Document::applyMutes(uint32_t tracks, uint32_t muted) {
    bool changed = false;
    for (int t = 0; t < kTracks; ++t) {
        if (!(tracks & (1u << t))) continue;
        const bool mute = (muted & (1u << t)) != 0;
        if (project_.strips[size_t(t)].mute == mute) continue;
        project_.strips[size_t(t)].mute = mute;
        changed = true;
    }
    if (changed) touchSound();
}

bool Document::undo() {
    if (!canUndo()) return false;
    Step& step = steps_[--cursor_];
    if (step.master) {
        ModuleState& live = masterSlot(project_.master, step.master->slot);
        step.master->after = live;         // what redo will bring back
        live = step.master->before;
        touchSound();
    } else if (step.sound) {
        Sound& live = project_.sounds[size_t(step.sound->track)];
        step.sound->after = live;          // what redo will bring back
        live = step.sound->before;
        revert_[size_t(step.sound->track)] = live;
        swapped(step.sound->track);
        touchSound();
    } else {
        project_.arrangement = step.before;
        touchArrangement();
        if (step.muteTracks) applyMutes(step.muteTracks, step.muteBefore);
    }
    return true;
}

bool Document::redo() {
    if (!canRedo()) return false;
    Step& step = steps_[cursor_++];
    if (step.master) {
        ModuleState& live = masterSlot(project_.master, step.master->slot);
        step.master->before = live;        // what undo will bring back
        live = step.master->after;
        touchSound();
    } else if (step.sound) {
        Sound& live = project_.sounds[size_t(step.sound->track)];
        step.sound->before = live;         // what undo will bring back
        live = step.sound->after;
        revert_[size_t(step.sound->track)] = live;
        swapped(step.sound->track);
        touchSound();
    } else {
        project_.arrangement = step.after;
        touchArrangement();
        if (step.muteTracks) applyMutes(step.muteTracks, step.muteAfter);
    }
    return true;
}

const char* Document::undoLabel() const {
    return canUndo() ? steps_[cursor_ - 1].label.c_str() : "";
}

const char* Document::redoLabel() const {
    return canRedo() ? steps_[cursor_].label.c_str() : "";
}

void Document::clearHistory() {
    steps_.clear();
    cursor_ = 0;
}

void Document::setSound(int track, const Sound& sound, const char* label) { setSoundInRun(track, sound, label, 0); }

void Document::setSoundInRun(int track, const Sound& sound, const char* label, uint32_t run) {
    if (!validTrack(track)) return;
    Sound& live = project_.sounds[size_t(track)];
    revert_[size_t(track)] = sound;
    if (equal(live, sound)) return;
    swapped(track);

    Step* last = run != 0 && canUndo() && !canRedo() ? &steps_[cursor_ - 1] : nullptr;
    if (last && last->sound && last->sound->run == run && last->sound->track == track) {
        if (equal(last->sound->before, sound)) {
            // Back where the run began: there is nothing left to undo.
            steps_.pop_back();
            cursor_ = steps_.size();
        } else {
            last->label = label ? label : "";
            last->sound->after = sound;
        }
    } else {
        Step step;
        step.label = label ? label : "";
        step.sound.reset(new SoundChange);
        step.sound->track = track;
        step.sound->before = live;
        step.sound->after = sound;
        step.sound->run = run;
        pushStep(std::move(step));
    }

    live = sound;
    touchSound();
}

uint32_t Document::soundSwaps(int track) const { return validTrack(track) ? swaps_[size_t(track)] : 0; }

void Document::setMasterModule(int slot, const ModuleState& state, const char* label) {
    if (slot < 0 || slot > 2) return;
    ModuleState& live = masterSlot(project_.master, slot);
    if (equal(live, state)) return;

    Step step;
    step.label = label ? label : "";
    step.master.reset(new MasterChange);
    step.master->slot = slot;
    step.master->before = live;
    step.master->after = state;
    pushStep(std::move(step));

    live = state;
    touchSound();
}

// ---- changes without history ----

void Document::setParam(int track, int slot, int index, float value) {
    if (!validTrack(track) || slot < 0 || slot >= kSoundSlots) return;
    if (index < 0 || index >= kParamsPerModule || !(value == value)) return;
    value = clamp(value, 0.f, 1.f);
    float& p = moduleSlot(project_.sounds[size_t(track)], slot).params[size_t(index)];
    if (p == value) return;
    p = value;
    touchSound();
}

void Document::setDepth(int track, int slot, int index, float depth, int source) {
    // A moves the instrument and the effects; B moves those and A's own parameters too.
    const int lastSlot = source == kModB ? kSlotMod : kSlotFx2;
    if (!validTrack(track) || slot < 0 || slot > lastSlot || (source != kModA && source != kModB)) return;
    if (index < 0 || index >= kParamsPerModule || !(depth == depth)) return;
    depth = clamp(depth, -1.f, 1.f);
    ModuleState& m = moduleSlot(project_.sounds[size_t(track)], slot);
    float& d = (source == kModB ? m.depthB : m.depth)[size_t(index)];
    if (d == depth) return;
    d = depth;
    touchSound();
}

void Document::setModule(int track, int slot, const ModuleState& state) {
    if (!validTrack(track) || slot < 0 || slot >= kSoundSlots) return;
    ModuleState& m = moduleSlot(project_.sounds[size_t(track)], slot);
    if (equal(m, state)) return;
    m = state;
    touchSound();
}

void Document::setSoundName(int track, const std::string& name) {
    if (!validTrack(track) || project_.sounds[size_t(track)].name == name) return;
    project_.sounds[size_t(track)].name = name;
    touchSound();
}

void Document::setSoundOctave(int track, int octave) {
    if (!validTrack(track)) return;
    const int8_t v = int8_t(clamp(octave, -10, 10));
    if (project_.sounds[size_t(track)].octave == v) return;
    project_.sounds[size_t(track)].octave = v;
    touchSound();
}

void Document::setSoundSurface(int track, PlaySurface surface) {
    if (!validTrack(track) || project_.sounds[size_t(track)].surface == surface) return;
    project_.sounds[size_t(track)].surface = surface;
    touchSound();
}

void Document::setSoundPerform(int track, const PerformSettings& perform) {
    if (!validTrack(track)) return;
    const PerformSettings p = sanitized(perform);
    if (samePerform(project_.sounds[size_t(track)].perform, p)) return;
    project_.sounds[size_t(track)].perform = p;
    touchSound();
}

void Document::setPhrases(int track, const PhraseTakes& phrases) {
    if (!validTrack(track) || samePhrases(project_.phrases[size_t(track)], phrases)) return;
    project_.phrases[size_t(track)] = phrases;
    touchSound();
}

void Document::setQuickSlot(int track, int slot, const Sound* sound) {
    if (!validTrack(track) || slot < 0 || slot >= kQuickSlots) return;
    SoundPtr& held = project_.quick[size_t(track)][size_t(slot)];
    if (!sound) {
        if (!held) return;
        held.reset();
        touchSound();
        return;
    }
    auto copy = std::make_shared<Sound>(*sound);
    copy->surface = PlaySurface::Keys;
    copy->perform = PerformSettings();
    if (held && equal(*held, *copy)) return;
    held = std::move(copy);
    touchSound();
}

void Document::setStrip(int track, const Strip& strip) {
    if (!validTrack(track) || equal(project_.strips[size_t(track)], strip)) return;
    project_.strips[size_t(track)] = strip;
    touchSound();
}

void Document::setMaster(const Master& master) {
    if (equal(project_.master, master)) return;
    project_.master = master;
    touchSound();
}

void Document::setFocusTrack(int track) {
    track = clamp(track, 0, kTracks - 1);
    if (project_.focusTrack == track) return;
    project_.focusTrack = track;
    touchSound();
}

void Document::setTapeRate(float rate) {
    if (!(rate == rate)) return;
    rate = clamp(rate, kMinTapeRate, kMaxTapeRate);
    if (project_.tapeRate == rate) return;
    project_.tapeRate = rate;
    touchSound();
}

void Document::setMetronome(float level) {
    if (!(level == level)) return;
    level = clamp(level, 0.f, 1.f);
    if (project_.metronome == level) return;
    project_.metronome = level;
    touchSound();
}

void Document::setName(const std::string& name) { project_.name = name; }

void Document::markRevertPoint(int track) {
    if (validTrack(track)) revert_[size_t(track)] = project_.sounds[size_t(track)];
}

bool Document::canRevertSound(int track) const {
    return validTrack(track) && !equal(revert_[size_t(track)], project_.sounds[size_t(track)]);
}

bool Document::revertSound(int track) {
    if (!canRevertSound(track)) return false;
    project_.sounds[size_t(track)] = revert_[size_t(track)];
    touchSound();
    return true;
}

// ---- sample names (wave 7) ----

bool renameSampleIn(ModuleState& ms, const std::string& from, const std::string& to) {
    if (from.empty() || from == to) return false;
    bool changed = false;
    if (ms.sample == from) {
        ms.sample = to;
        changed = true;
    }
    if (ms.kit) {
        KitState k = *ms.kit;
        bool kitChanged = false;
        for (KitPad& p : k.pads) {
            if (p.sample != from) continue;
            p.sample = to;
            kitChanged = true;
        }
        // A chop's source is a sample's name; a kit folder's (chop 0) is the folder's.
        if (k.chop > 0 && k.source == from) {
            k.source = to;
            kitChanged = true;
        }
        if (kitChanged) {
            ms.kit = std::make_shared<const KitState>(k);
            changed = true;
        }
    }
    return changed;
}

namespace {
bool renameSampleInSound(Sound& s, const std::string& from, const std::string& to) {
    // Only the instrument plays samples; the other slots are effects and sources.
    return renameSampleIn(s.instrument, from, to);
}
}  // namespace

int Document::renameSample(const std::string& from, const std::string& to) {
    int changed = 0;
    for (Sound& s : project_.sounds)
        if (renameSampleInSound(s, from, to)) ++changed;
    for (Step& step : steps_) {
        if (!step.sound) continue;
        renameSampleInSound(step.sound->before, from, to);
        renameSampleInSound(step.sound->after, from, to);
    }
    for (Sound& s : revert_) renameSampleInSound(s, from, to);
    bool slots = false;
    for (QuickSlotRow& row : project_.quick) {
        for (SoundPtr& held : row) {
            if (!held) continue;
            Sound s = *held;
            if (!renameSampleInSound(s, from, to)) continue;
            held = std::make_shared<const Sound>(std::move(s));
            slots = true;
        }
    }
    if (changed > 0 || slots) touchSound();
    return changed;
}

// ---- ids and takes ----

uint32_t Document::newId() {
    if (project_.nextId == 0) project_.nextId = 1;
    return project_.nextId++;
}

std::vector<TakeId> Document::referencedTakes() const {
    std::set<const TrackLane*> seen;
    std::set<TakeId> takes;
    collectTakes(project_.arrangement.get(), seen, takes);
    for (const Step& step : steps_) {
        collectTakes(step.before.get(), seen, takes);
        collectTakes(step.after.get(), seen, takes);
    }
    return std::vector<TakeId>(takes.begin(), takes.end());
}

// ---- whole projects ----

void Document::newProject() {
    takes_.clear();
    replaceProject(Project());
}

void Document::replaceProject(Project project) {
    project.arrangement = mended(std::move(project.arrangement));
    project.focusTrack = clamp(project.focusTrack, 0, kTracks - 1);
    if (!(project.tapeRate == project.tapeRate)) project.tapeRate = 1.f;
    project.tapeRate = clamp(project.tapeRate, kMinTapeRate, kMaxTapeRate);
    if (!(project.metronome == project.metronome)) project.metronome = 0.f;
    project.metronome = clamp(project.metronome, 0.f, 1.f);
    project.nextId = std::max<uint32_t>(std::max<uint32_t>(project.nextId, 1),
                                        highestId(*project.arrangement) + 1);

    project_ = std::move(project);
    clearHistory();
    revert_ = project_.sounds;
    for (int t = 0; t < kTracks; ++t) swapped(t);
    touchArrangement();
    touchSound();
}

}  // namespace nr
