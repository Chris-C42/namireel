// SPDX-License-Identifier: GPL-3.0-or-later
// The open project: its data, its undo history, and its takes. See DESIGN.md section 6.
//
// Use from the UI thread only. The audio thread never sees a Document; the app sends it
// snapshots built from project() whenever arrangementRevision() or soundRevision() changes.
//
// History holds two kinds of step:
//   - an arrangement step (commit): undo and redo switch between two stored arrangements;
//   - a sound step (setSound): undo and redo swap one track's sound, and leave the
//     arrangement alone.
// Everything else here changes in place and adds no history.
#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "core/slots.h"
#include "model/edit.h"
#include "model/project.h"
#include "model/takes.h"

namespace nr {

// Module slots of a Sound (SoundSlot) are declared in core/slots.h.

// The module in a slot of a sound. Slots outside 0..4 give the instrument.
ModuleState& moduleSlot(Sound& sound, int slot);
const ModuleState& moduleSlot(const Sound& sound, int slot);

// Every place a module keeps a sample's name (a sampler's `sample`, a kit's pads, a chop's
// source) that says `from` says `to` instead. True when something changed (wave 7).
bool renameSampleIn(ModuleState& ms, const std::string& from, const std::string& to);

class Document : public IdSource {
public:
    static constexpr int kMaxHistory = 200;

    Document();   // starts with a new empty project
    ~Document() override;
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;

    const Project& project() const { return project_; }
    // Shorthand for *project().arrangement.
    const Arrangement& arrangement() const { return *project_.arrangement; }
    TakeStore& takes() { return takes_; }
    const TakeStore& takes() const { return takes_; }

    // ---- history ----

    // Makes `next` the arrangement and adds a history step; any redo steps are dropped. At
    // most kMaxHistory steps are kept, the oldest going first. Returns false, and changes
    // nothing, when `next` is null or identical() to the current arrangement.
    bool commit(const char* label, ArrangementPtr next);
    // Changes what the latest step did: the arrangement becomes `next`, and undo still goes
    // back to what it was before that step. A gesture that passes through many states (a note
    // being dragged) commits its first change and amends with the rest, so it is one undo step.
    // If `next` equals what the step started from, the step is dropped: the gesture came back
    // to where it began. Returns false, changing nothing, unless the latest step is an
    // arrangement step whose result is the current arrangement, with nothing to redo.
    bool amend(ArrangementPtr next);
    // An arrangement step that also sets the mute of some tracks (a bounce mutes what it mixed
    // down). `tracks` has a bit for each track to set and `muted` the state each one gets.
    // Undo puts those mutes back as they were just before the step, and redo sets them again;
    // nothing else about a strip is touched. Returns false, changing nothing, when commit()
    // would.
    bool commitWithMutes(const char* label, ArrangementPtr next, uint32_t tracks, uint32_t muted);

    bool undo();
    bool redo();
    bool canUndo() const { return cursor_ > 0; }
    bool canRedo() const { return cursor_ < steps_.size(); }
    const char* undoLabel() const;   // "" when there is nothing to undo
    const char* redoLabel() const;
    int undoDepth() const { return int(cursor_); }
    int redoDepth() const { return int(steps_.size() - cursor_); }
    void clearHistory();

    // Replaces a track's sound as an undoable step (loading a patch). Undo brings back the
    // sound as it was just before; redo brings back the sound as it was when undo was pressed,
    // so knob changes made in between are not lost either way. Also sets the revert point.
    void setSound(int track, const Sound& sound, const char* label);
    // The same for a run of changes that is one undo step however long it gets: stepping through
    // a track's quick slots, rolling a page's values again and again (wave 11). `run` names the
    // run (newRun()). While the latest step is this run's own, with nothing to redo, it grows
    // instead of a new step being added: undo still goes back to the sound before the run began.
    // A run that comes back to that sound leaves no step behind.
    void setSoundInRun(int track, const Sound& sound, const char* label, uint32_t run);
    uint32_t newRun() { return ++lastRun_; }
    // Goes up whenever a track's whole sound is replaced (either of the above, undo and redo of
    // such a step, another project), and not when a knob is turned: what was remembered about
    // the sound from before no longer fits it.
    uint32_t soundSwaps(int track) const;
    // Replaces the module in one of the master's slots, as an undoable step (choosing a send's
    // effect in MIX). Slots: 0 the master effect, 1 send A, 2 send B (as AudioEngine::setParam
    // numbers them with kMasterTrack). Undo brings back the module as it was just before, redo
    // the one there was when undo was pressed; the rest of the master is left alone either way.
    void setMasterModule(int slot, const ModuleState& state, const char* label);

    // ---- changes without history ----

    // One parameter of one module slot (SoundSlot) of a track's sound. The value is limited
    // to 0..1. Out-of-range tracks, slots, and indexes are ignored.
    void setParam(int track, int slot, int index, float value);
    // How far one of the track's modulation sources (ModSource) moves one parameter of the
    // instrument or an effect (slot kSlotInstrument, kSlotFx1, or kSlotFx2), limited to -1..1.
    // Source B may also move source A's parameters (slot kSlotMod); nothing moves B. Like a
    // knob, it adds no history step.
    void setDepth(int track, int slot, int index, float depth, int source = kModA);
    void setModule(int track, int slot, const ModuleState& state);
    // The parts of a sound that are not modules.
    void setSoundName(int track, const std::string& name);
    void setSoundOctave(int track, int octave);
    void setSoundSurface(int track, PlaySurface surface);
    void setSoundPerform(int track, const PerformSettings& perform);   // brought into range first
    // A track's phrase takes (model/phrase.h), kept with the tape and never an undo step.
    void setPhrases(int track, const PhraseTakes& phrases);
    // Fills a track's quick slot, or empties it (null). The project keeps its own copy, with the
    // surface and the perform settings at their defaults.
    void setQuickSlot(int track, int slot, const Sound* sound);
    void setStrip(int track, const Strip& strip);
    void setMaster(const Master& master);
    void setFocusTrack(int track);          // limited to 0..kTracks-1
    void setTapeRate(float rate);           // limited to kMinTapeRate..kMaxTapeRate
    void setMetronome(float level);         // limited to 0..1
    void setName(const std::string& name);

    // "Revert" for a track's sound: remember it now, and later put that back. The revert
    // point is also set by setSound, undo and redo of a sound step, and loading.
    void markRevertPoint(int track);
    bool revertSound(int track);            // false when the sound already equals the revert point
    bool canRevertSound(int track) const;

    // ---- change counters ----

    // Changes whenever project().arrangement does.
    uint64_t arrangementRevision() const { return arrangementRevision_; }
    // Changes whenever anything else the audio thread plays from does: sounds, strips, the
    // master, the focus track, tape rate, or the metronome level. Not the project name.
    uint64_t soundRevision() const { return soundRevision_; }

    // ---- sample names (wave 7) ----

    // A library sample was renamed: every sound that names `from` names `to` instead, in the
    // project, in its quick slots, in every sound step of the history (before and after), and in the
    // revert points, so
    // undo and redo bring back sounds under the new name. Not a history step; a change to
    // the sounds (soundRevision) when the project's own sounds changed. Returns how many of the
    // project's tracks changed.
    int renameSample(const std::string& from, const std::string& to);

    // ---- ids and takes ----

    // A fresh id for a clip or region (IdSource). Never 0.
    uint32_t newId() override;

    // Every take referred to by the current arrangement or by any arrangement still in the
    // history (undo and redo). Ascending, each once.
    std::vector<TakeId> referencedTakes() const;

    // ---- whole projects ----

    // Starts a new empty project: clears the history and the takes.
    void newProject();
    // Installs a project (after loading) and clears the history. A null arrangement or null
    // tracks are replaced by empty ones, and nextId is raised above every id in use. The take
    // store is left alone; the loader fills it.
    void replaceProject(Project project);

private:
    struct SoundChange {
        int track = 0;
        Sound before;
        Sound after;
        uint32_t run = 0;    // setSoundInRun: the run this step belongs to; 0 none
    };
    struct MasterChange {
        int slot = 0;
        ModuleState before;
        ModuleState after;
    };
    struct Step {
        std::string label;
        ArrangementPtr before, after;            // arrangement steps
        std::unique_ptr<SoundChange> sound;      // sound steps
        std::unique_ptr<MasterChange> master;    // master module steps
        uint32_t muteTracks = 0, muteBefore = 0, muteAfter = 0;   // commitWithMutes: a bit per track
    };

    void pushStep(Step&& step);
    void swapped(int track) { ++swaps_[size_t(track)]; }
    void applyMutes(uint32_t tracks, uint32_t muted);
    void touchSound() { ++soundRevision_; }
    void touchArrangement() { ++arrangementRevision_; }

    Project project_;
    TakeStore takes_;
    std::deque<Step> steps_;     // steps_[0 .. cursor_) are done, the rest are undone
    size_t cursor_ = 0;
    uint64_t arrangementRevision_ = 1;
    uint64_t soundRevision_ = 1;
    std::array<Sound, kTracks> revert_;
    std::array<uint32_t, kTracks> swaps_{};
    uint32_t lastRun_ = 0;
};

}  // namespace nr
