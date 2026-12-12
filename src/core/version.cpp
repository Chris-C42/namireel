// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/version.h"

#ifndef NR_VERSION
#error "NR_VERSION is set by src/core/CMakeLists.txt from the project version"
#endif
#ifndef NR_UPDATE_URL
#define NR_UPDATE_URL ""
#endif
#ifndef NR_GUIDE_URL
#define NR_GUIDE_URL ""
#endif

namespace nr {

const char* appVersion() { return NR_VERSION; }
const char* builtUpdateUrl() { return NR_UPDATE_URL; }
const char* builtGuideUrl() { return NR_GUIDE_URL; }

}  // namespace nr
