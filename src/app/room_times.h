// SPDX-License-Identifier: GPL-3.0-or-later
// Where the UI thread's time goes, room by room: the time spent in App::update and App::draw
// for each room that was on screen, for the log. One line per room shown:
//
//   namireel: rooms: last minute: tape 3540 frames, draw 2.31/9.80 ms, update 0.12/1.40 ms
//       (avg/worst), page 0 most; by page 0:3540 2.31
//
// "by page" lists every page that was shown with its frame count and its average draw time,
// since each page of the SOUND room draws a different scene.
#pragma once

#include "ui/rooms/studio.h"

namespace nr {

class RoomTimes {
public:
    static constexpr int kPages = 16;

    void addUpdate(RoomId room, double seconds);
    void addDraw(RoomId room, int page, double seconds);
    // Prints the lines to stdout; nothing for a room that was not shown.
    void print(const char* what) const;
    void clear() { *this = RoomTimes(); }

    long frames(RoomId room) const { return rooms_[int(room) & 3].frames; }
    double drawAverageMs(RoomId room) const;

private:
    struct Room {
        long frames = 0, updates = 0;
        double drawSum = 0.0, drawWorst = 0.0;
        double updateSum = 0.0, updateWorst = 0.0;
        long pageFrames[kPages] = {};
        double pageDraw[kPages] = {};
    };
    Room rooms_[4];
};

}  // namespace nr
