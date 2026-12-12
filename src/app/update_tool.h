// SPDX-License-Identifier: GPL-3.0-or-later
// namireel --update-tool: the updater without a screen, against an app folder, for the
// end-to-end tests (tests/update/e2e.sh) and for trying it on the device under /tmp. It does
// exactly what the updates card does, with the same code; the launcher is not involved.
#pragma once

#include <string>
#include <vector>

#include "app/app.h"

namespace nr {

// `args` is the command line after "--update-tool". Returns the exit status.
int runUpdateTool(const AppConfig& config, const std::vector<std::string>& args);

}  // namespace nr
