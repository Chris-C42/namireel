// SPDX-License-Identifier: GPL-3.0-or-later
// A room's parameter pages: up to four cells per row (blue, green, white, orange), two rows
// (the main row and the R2 row). SOUND, TAPE, MIX, and NOTES each describe their pages through
// this interface, and the ParamController moves them with the sticks and fine adjust.
#pragma once

#include <string>

#include "ui/rooms/studio.h"

namespace nr {

struct CellInfo {
    const char* name = nullptr;   // lower case; nullptr = the cell is unused
    int steps = 0;                // 0 = continuous; >= 2 = that many positions
    bool bipolar = false;         // the underline is drawn from the centre
    bool inactive = false;        // does nothing as things stand (drawn without its colour); still settable
};

class PageModel {
public:
    virtual ~PageModel() {}

    virtual int pageCount(const Studio& s) const = 0;
    virtual std::string pageName(const Studio& s, int page) const = 0;
    virtual CellInfo cell(const Studio& s, int page, int row, int hue) const = 0;

    // Where the value sits in its range, 0..1, for the underline.
    virtual float norm(const Studio& s, int page, int row, int hue) const = 0;
    // The value as text, e.g. "440 hz", "saw", "5.3".
    virtual std::string text(const Studio& s, int page, int row, int hue) const = 0;

    // A continuous cell moves by `delta` in units of its whole range (1 = bottom to top).
    // Returns true when something changed.
    virtual bool nudge(Studio& s, int page, int row, int hue, float delta) = 0;
    // Whole steps: a position on a stepped cell; on a continuous cell, `steps` fine steps
    // (normally 0.005 of the range each). Fine adjust uses this on every cell.
    virtual bool step(Studio& s, int page, int row, int hue, int steps) = 0;
    // Back to the default. Returns true when something changed.
    virtual bool reset(Studio& s, int page, int row, int hue) = 0;
    // The stick that was moving this cell has gone back to the centre (or the row or page
    // changed under it). Cells that commit an undo step when the gesture ends do it here.
    virtual void released(Studio& s, int page, int row, int hue) {}
};

}  // namespace nr
