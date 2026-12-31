// SPDX-License-Identifier: GPL-3.0-or-later
// A clip's settings, on the parameter band while Select and R2 are held together: in NOTES those of
// the clip under the cursor, in TAPE those of every clip the selection covers, or of the one under
// the playhead (wave 12).
//   blue    follow: off, with the root, stay close (model/chord_follow.h)
//   green   the chord the notes were written on, through the key's chords and those kept or used
// One turn of a stick is one undo step, whatever the number of clips.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ui/rooms/edit_run.h"
#include "ui/rooms/page_model.h"

namespace nr {

// The track's instrument is a drum module: its notes are pads, and its clips never follow.
bool trackPlaysPads(const Studio& s, int track);

class ClipRow {
public:
    using Clips = std::vector<uint32_t>;   // the clips it sets, by id

    CellInfo cell(const Studio& s, const Clips& clips, int hue) const;
    float norm(const Studio& s, const Clips& clips, int hue) const;
    std::string text(const Studio& s, const Clips& clips, int hue) const;
    bool step(Studio& s, const Clips& clips, int hue, int steps);
    void released() { run_.end(); }

private:
    EditRun run_;
};

}  // namespace nr
