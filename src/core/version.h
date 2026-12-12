// SPDX-License-Identifier: GPL-3.0-or-later
// The app's version, the build's update address, and the guide's address. All three are set in
// the top CMakeLists.txt (the project() line, NR_UPDATE_URL, and NR_GUIDE_URL) and compiled into
// version.cpp alone, so changing them rebuilds one file.
#pragma once

namespace nr {

// "0.8.0": the project version, as the program reports it and an update compares it.
const char* appVersion();

// The address the Brick Pro looks for update lane files under, as the build was given it
// (NR_UPDATE_URL); "" when the build has none. A command line may give another.
const char* builtUpdateUrl();

// The players' guide (NR_GUIDE_URL), ending in a slash: "https://.../namireel/". The help
// cards put its pages in QR codes (ui/help/links.h). "" when the build has none.
const char* builtGuideUrl();

}  // namespace nr
