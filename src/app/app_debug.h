// SPDX-License-Identifier: GPL-3.0-or-later
// Test access to a running App: its document, engine, desk, and recorder, through AppCore.
// Not for use by the app itself.
#pragma once

#include "app/app.h"
#include "app/app_core.h"

namespace nr {

// The core behind an App, or nullptr when the App is not alive.
AppCore* debugCore(const App& app);

}  // namespace nr
