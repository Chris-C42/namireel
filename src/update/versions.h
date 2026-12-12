// SPDX-License-Identifier: GPL-3.0-or-later
// Version numbers as the updater compares them: one to four whole numbers separated by dots,
// "0.8" being the same as "0.8.0". Nothing else is a version: no letters, no signs, no
// leading or trailing dot. Each number is at most 99999.
#pragma once

#include <string>

namespace nr {
namespace upd {

struct Version {
    int parts[4] = {0, 0, 0, 0};
    int count = 0;   // how many were written
};

bool parseVersion(const std::string& text, Version& out);
bool isVersion(const std::string& text);

// Negative, zero, or positive as a is lower than, the same as, or higher than b.
int compareVersions(const Version& a, const Version& b);
// The same for text; two that are not versions compare equal, and `ok` (when given) says
// whether both were versions.
int compareVersions(const std::string& a, const std::string& b, bool* ok = nullptr);

}  // namespace upd
}  // namespace nr
