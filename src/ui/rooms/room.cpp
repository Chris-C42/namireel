// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/room.h"

#include "ui/kit/draw.h"

namespace nr {

void Room::clampPage(const Studio& s) {
    PageModel* m = model();
    const int n = m ? m->pageCount(s) : 1;
    page = clamp(page, 0, n > 0 ? n - 1 : 0);
}

void drawRoomCaption(Canvas& c, const char* room, const std::string& title, const std::string& pageName, int page,
                     int pages) {
    const Theme& t = theme();
    const float x0 = layout::kScene.x + layout::kMargin, y = layout::kScene.y + 30.f;
    float x = x0;
    kit::caps(c, x, y, room, 12.f, kit::dim());
    x += kit::capsWidth(c, room, 12.f) + 14.f;
    if (!title.empty()) {
        kit::caps(c, x, y, title, 12.f, t.neutral);
        x += kit::capsWidth(c, title, 12.f) + 14.f;
    }
    if (!pageName.empty()) {
        kit::caps(c, x, y, pageName, 12.f, kit::dim());
        x += kit::capsWidth(c, pageName, 12.f) + 12.f;
    }
    if (pages > 1) {
        for (int i = 0; i < pages; ++i) {
            const float cx = x + 4.f + float(i) * 12.f;
            if (i == page) c.fillCircle(cx, y - 4.5f, 3.5f, t.neutral);
            else c.strokeCircle(cx, y - 4.5f, 3.f, kit::dim(), 1.f);
        }
    }
}

}  // namespace nr
