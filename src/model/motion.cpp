// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/motion.h"

#include <cmath>

#include "model/motion_json.h"

namespace nr {

bool equal(const MotionState& a, const MotionState& b) {
    return a.x == b.x && a.y == b.y && a.live == b.live && a.handX == b.handX && a.handY == b.handY;
}

bool sameMotion(const MotionPtr& a, const MotionPtr& b) {
    if (a == b) return true;
    return a && b && equal(*a, *b);
}

nlohmann::ordered_json motionToJson(const MotionState& m) {
    using ojson = nlohmann::ordered_json;
    ojson j = ojson::object(), x = ojson::array(), y = ojson::array();
    for (int i = 0; i < m.points(); ++i) {
        x.push_back(int(m.x[(size_t)i]));
        y.push_back(int(m.y[(size_t)i]));
    }
    j["x"] = std::move(x);
    j["y"] = std::move(y);
    return j;
}

bool motionFromJson(const nlohmann::json& j, MotionState* out) {
    if (!j.is_object()) return false;
    MotionState m;
    size_t most = 0;
    const char* const keys[2] = {"x", "y"};
    std::vector<int16_t>* const axes[2] = {&m.x, &m.y};
    for (int a = 0; a < 2; ++a) {
        const auto it = j.find(keys[a]);
        if (it == j.end() || !it->is_array()) continue;
        for (const nlohmann::json& v : *it) {
            if (axes[a]->size() >= (size_t)kMotionMaxPoints) break;
            double d = v.is_number() ? v.get<double>() : 0.0;
            if (!std::isfinite(d)) d = 0.0;
            d = d < -kMotionFull ? -kMotionFull : (d > kMotionFull ? kMotionFull : d);
            axes[a]->push_back((int16_t)std::lround(d));
        }
        if (axes[a]->size() > most) most = axes[a]->size();
    }
    if (most < (size_t)kMotionMinPoints) return false;
    m.x.resize(most, 0);
    m.y.resize(most, 0);
    *out = std::move(m);
    return true;
}

}  // namespace nr
