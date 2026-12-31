// SPDX-License-Identifier: GPL-3.0-or-later
// Patch quick slots (wave 11): eight sounds put by for each track, kept with the tape
// (Project::quick in model/project.h), one behind each of the eight buttons.
//
// While playing (the slider at PLAY, or L2 borrowing it), Select held makes the eight buttons the
// focused track's slots, in play order: Down 1, Left 2, Up 3, Right 4, B 5, Y 6, X 7, A 8. On the
// chord surface Select alone has the progression list, so there it is Select + R2; Select + R2
// works on the keys too. A press:
//   - on a filled slot puts its sound on the track at once, on the press;
//   - on an empty slot keeps the track's sound there (nothing can be lost by it).
// The PATCH page looks after them: its white cell picks a slot, Select + A keeps the track's sound
// in it (held half a second over a filled one), Select + B held empties it.
//
// Switching is an undo step, and a run of switches is one step: undo goes back to the sound
// before the first. A sound that was changed since it came out of its slot starts a new step, so
// a switch never loses a tweak. Filling and emptying a slot are not steps, like saving a patch.
//
// A slot holds what a patch does: the instrument, both effects, both sources, the octave, and the
// name. The surface (keys or chords) and the perform settings stay with the track, so an arpeggio
// runs on through a switch.
#pragma once

#include "gfx/canvas.h"
#include "ui/kit/hold.h"
#include "ui/rooms/studio.h"
#include "ui/theme.h"

namespace nr {

// The eight buttons are the focused track's slots now.
bool quickLayer(const Studio& s);
// `on` with the parts a slot holds taken from `slot`, or the other way round: what a track's
// sound becomes, and what tells whether a track still has a slot's sound.
Sound withSlot(const Sound& on, const Sound& slot);
bool sameAsSlot(const Sound& on, const Sound& slot);
// Its patch's name, or failing that its instrument's.
const char* quickName(const Studio& s, const Sound& slot);

// The PLAY layer.
class QuickSlots {
public:
    void press(Studio& s, int slot);
    void forget() {
        for (uint32_t& r : run_) r = 0;
    }
    // Over the foot of the scene while the layer is up.
    void draw(Canvas& c, const Studio& s) const;

private:
    uint32_t run_[kTracks] = {};   // the run of switches under way (Document::setSoundInRun)
};

// The PATCH page's side.
class SlotKeeper {
public:
    int slot() const { return slot_; }
    bool pick(Studio& s, int slot);      // the white cell; true when it moved
    void pressKeep(Studio& s);           // Select + A
    void releaseKeep(Studio& s);
    void pressEmpty(Studio& s);          // Select + B
    void releaseEmpty(Studio& s);
    void update(Studio& s);              // once a frame: the ring
    void letGo() { hold_.cancel(); }
    bool holding() const { return hold_.holding() != 0; }
    // The slots show in place of the patch's details: Select is held, or a slot was just picked,
    // filled, or emptied.
    bool showing(const Studio& s) const;
    void draw(Canvas& c, const Studio& s, const Rect& area) const;

private:
    void keep(Studio& s);
    int slot_ = 0;
    double shownUntil_ = -1.0;
    kit::Hold hold_;
};

}  // namespace nr
