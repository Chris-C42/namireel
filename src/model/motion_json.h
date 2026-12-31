// SPDX-License-Identifier: GPL-3.0-or-later
// A recorded gesture as JSON, the same in a tape (project.json) and in a patch: see model/motion.h.
#pragma once

#include "model/motion.h"
#include "nlohmann/json.hpp"

namespace nr {

nlohmann::ordered_json motionToJson(const MotionState& m);
// Tolerant like the project loader: values that are not numbers are 0, those out of range are
// limited, a missing axis is still, and points past the most are dropped. False when there is no
// gesture in it.
bool motionFromJson(const nlohmann::json& j, MotionState* out);

}  // namespace nr
