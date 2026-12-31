// SPDX-License-Identifier: GPL-3.0-or-later
// A sequencer toy as JSON, the optional field "toy" of a clip in project.json (model/toy.h):
//   "toy": {"kind": "ring", "seed": 7, "vary": false, "base": 60, "values": {"steps1": 16, ...}}
// A tape that holds one is format 5 (model/project_io.h).
#pragma once

#include "model/toy.h"
#include "nlohmann/json.hpp"

namespace nr {

nlohmann::ordered_json toyToJson(const Toy& toy);
// Tolerant like the project loader: a missing number takes its default and one out of range is
// limited. False when there is no toy this build knows in it.
bool toyFromJson(const nlohmann::json& j, Toy* out);

}  // namespace nr
