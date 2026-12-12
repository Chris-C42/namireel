// SPDX-License-Identifier: GPL-3.0-or-later
// The guide's pages the app points at (wave 9). The address itself is set once, in the top
// CMakeLists.txt beside the update address (NR_GUIDE_URL; core/version.h); the page names are the
// ones guide/build.py writes.
#pragma once

#include <string>

#include "ui/rooms/studio.h"

namespace nr {
namespace links {

// The guide's address with a page after it: guide("quickstart.html"). guide("") is the home page.
// "" when the build has no guide address.
std::string guide(const char* page);

// The pages the cards point at.
extern const char* const kHomePage;         // ""
extern const char* const kQuickStartPage;   // "quickstart.html"

// The map page for a room and slider position: "maps/tape.html"; the slider at PLAY outside
// NOTES is the PLAY map, "maps/play.html".
const char* mapPage(RoomId room, bool play);

// The address as people read it: without "https://" and the last slash ("chris-c42.github.io/namireel").
std::string readable(const std::string& url);

}  // namespace links
}  // namespace nr
