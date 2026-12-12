// SPDX-License-Identifier: GPL-3.0-or-later
// A kit's pads as JSON, the same in a tape (project.json) and in a patch:
//
//   "kit": {"source": "dusty", "chop": 0,
//           "pads": [{"sample": "dusty/01-kick", "v": [0, 1, 0.5, 0.8, 0.5, 0, 1, 0, 0]}, ...]}
//
// "source" and "chop" are left out when empty or 0. Each pad's "v" holds its values in
// KitValue order (model/kit.h); missing values take the defaults, values out of range are
// brought inside 0..1, and missing pads are silent.
#pragma once

#include "nlohmann/json.hpp"

#include "model/kit.h"

namespace nr {

nlohmann::ordered_json kitToJson(const KitState& kit);
// False only when `j` is not an object; anything else in it is read as well as it can be.
bool kitFromJson(const nlohmann::json& j, KitState* out);

}  // namespace nr
