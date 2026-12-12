// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/room_times.h"

#include <cstdio>
#include <string>

namespace nr {

void RoomTimes::addUpdate(RoomId room, double seconds) {
    Room& r = rooms_[int(room) & 3];
    ++r.updates;
    r.updateSum += seconds;
    if (seconds > r.updateWorst) r.updateWorst = seconds;
}

void RoomTimes::addDraw(RoomId room, int page, double seconds) {
    Room& r = rooms_[int(room) & 3];
    ++r.frames;
    r.drawSum += seconds;
    if (seconds > r.drawWorst) r.drawWorst = seconds;
    const int p = page < 0 ? 0 : (page >= kPages ? kPages - 1 : page);
    ++r.pageFrames[p];
    r.pageDraw[p] += seconds;
}

double RoomTimes::drawAverageMs(RoomId room) const {
    const Room& r = rooms_[int(room) & 3];
    return r.frames > 0 ? r.drawSum * 1000.0 / double(r.frames) : 0.0;
}

void RoomTimes::print(const char* what) const {
    for (int i = 0; i < 4; ++i) {
        const Room& r = rooms_[i];
        if (r.frames == 0) continue;
        int most = 0;
        std::string pages;
        for (int p = 0; p < kPages; ++p) {
            if (r.pageFrames[p] == 0) continue;
            if (r.pageFrames[p] > r.pageFrames[most]) most = p;
            char buf[64];
            std::snprintf(buf, sizeof buf, " %d:%ld %.2f", p, r.pageFrames[p],
                          r.pageDraw[p] * 1000.0 / double(r.pageFrames[p]));
            pages += buf;
        }
        const double updates = r.updates > 0 ? double(r.updates) : 1.0;
        std::printf("namireel: rooms: %s: %s %ld frames, draw %.2f/%.2f ms, update %.2f/%.2f ms (avg/worst), "
                    "page %d most; by page%s\n",
                    what, roomName(RoomId(i)), r.frames, r.drawSum * 1000.0 / double(r.frames), r.drawWorst * 1000.0,
                    r.updateSum * 1000.0 / updates, r.updateWorst * 1000.0, most, pages.c_str());
    }
    std::fflush(stdout);
}

}  // namespace nr
