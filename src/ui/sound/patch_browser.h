// SPDX-License-Identifier: GPL-3.0-or-later
// The PATCH page: the patch list, its filter, and what A, X, B, and Select + X do there; also
// the quick step (Select + D-pad left / right on any SOUND page), which shares the list and
// filter.
//
// - The list shows the library (ui/sound/patch.h) through one of the filters: all, this
//   instrument, mine, or one of the four styles. One row is highlighted.
// - Loading puts the highlighted patch on the focused track as one undo step labelled with
//   the patch's name; the track's sound takes the patch's name, which is how the room knows
//   which patch a track has.
// - Saving writes the track's sound as a new patch in <data>/patches under a made-up name.
// - Deleting works on the player's own patches only, and takes B held for half a second with
//   a ring filling (ui/kit/hold.h); a tap only says so.
// - Renaming works on the player's own patches only, on the on-screen keyboard
//   (ui/kit/keyboard.h). A name the library will not have is refused with a word in the
//   status strip, and the keyboard stays up for another try, as for tapes. Tracks whose sound
//   has the old name take the new one, so the list still marks them.
#pragma once

#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "ui/kit/chrome.h"
#include "ui/kit/hold.h"
#include "ui/kit/keyboard.h"
#include "ui/rooms/studio.h"
#include "ui/sound/patch.h"

namespace nr {

class PatchBrowser {
public:
    // Reads the shipped and the player's folders the first time it is called.
    void ensure(Studio& s);
    void rescan(Studio& s);
    const PatchLibrary& library() const { return lib_; }

    // Works out what the filter shows for the focused track. Cheap; call once a frame and
    // before anything that reads the list.
    void refresh(const Studio& s);
    const std::vector<int>& shown() const { return shown_; }
    int filter() const { return filter_; }
    // The highlight's place in shown(), or -1 when the list is empty.
    int position() const;
    const PatchEntry* highlighted() const;
    // The patch on the focused track (its sound's name, the same instrument), as a place in
    // shown(), or -1.
    int trackPatch(const Studio& s) const;

    // The highlight, limited to the list's ends. True when it moved.
    bool move(Studio& s, int steps);
    bool moveTo(Studio& s, int position);
    // The filter, wrapping round. The highlight goes to the track's own patch when the new filter
    // shows it, else stays on its patch when that is shown, else keeps its place in the list.
    bool setFilter(Studio& s, int filter);
    // Puts the highlight on the track's patch, if the list shows it. The room calls it on coming
    // to the PATCH page (from another page or another room) and when the focused track changes.
    void follow(const Studio& s);

    bool loadHighlighted(Studio& s);
    // Select + D-pad left / right: the patch before or after the track's own in the list
    // (wrapping), or the highlighted one when the track's is not in it.
    bool step(Studio& s, int dir);
    bool save(Studio& s);

    // ---- deleting: B held ----

    // B went down: starts the ring on the highlighted patch, if it is the player's own.
    void pressDelete(Studio& s);
    // B came up: a tap (the ring was not full) says what a hold would do.
    void releaseDelete(Studio& s);
    void cancelDelete() { hold_.cancel(); }
    // The ring is filling.
    bool deleting() const { return hold_.holding() != 0; }
    // Deletes the highlighted patch at once; what a full ring does.
    bool erase(Studio& s);

    // ---- renaming: Select + X, then the keyboard ----

    // Opens the keyboard on the highlighted patch's name. False, with a word why, for a
    // shipped patch or an empty list.
    bool startRename(Studio& s);
    bool typing() const { return keys_.isOpen(); }
    // Every button edge while typing() goes here.
    void keyButton(Studio& s, Btn b, bool down);
    // The keyboard's text as the patch's new name. True when it was taken (or there was
    // nothing to do); false, with a word why, when it was refused.
    bool rename(Studio& s, const std::string& name);

    // Once a frame: the delete ring, the keyboard's repeats.
    void update(Studio& s);
    // The room, the mode, or the track changed: no ring, no keyboard.
    void letGo();

    // The text for the filter cell: the instrument filter shows the instrument's name.
    std::string filterLabel(const Studio& s, int filter) const;

    // The list, and beside it the highlighted patch in full, unless `details` is false: the room
    // draws the quick slots there instead (infoArea).
    void draw(Canvas& c, const Studio& s, bool details = true) const;
    static Rect infoArea();
    // The keyboard, over everything else in the scene.
    void drawKeyboard(Canvas& c) const;
    void hints(const Studio& s, std::vector<kit::Hint>& out) const;

private:
    bool load(Studio& s, int entry);
    void place(int entry);   // highlight a library entry, remembering where it sits

    PatchLibrary lib_;
    bool scanned_ = false;
    int filter_ = kFilterAll;
    int entry_ = -1;         // the highlighted library entry
    int lastPos_ = 0;        // where it sat in shown_, for when it disappears
    std::vector<int> shown_;
    kit::Hold hold_;         // B held: delete
    std::string holdPath_;   // the file of the patch the ring is for
    kit::Keyboard keys_;
    std::string renaming_;   // the file of the patch the keyboard is naming
};

}  // namespace nr
