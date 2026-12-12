// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/kit_json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace nr {

namespace {

// The shortest decimal that reads back as the same float (as project.json writes them).
double tidy(float f) {
    if (!std::isfinite(f)) return 0.0;
    char buf[40];
    for (int digits = 1; digits <= 9; ++digits) {
        std::snprintf(buf, sizeof buf, "%.*g", digits, double(f));
        const double d = std::strtod(buf, nullptr);
        if (float(d) == f) return d;
    }
    return double(f);
}

}  // namespace

nlohmann::ordered_json kitToJson(const KitState& kit) {
    using ojson = nlohmann::ordered_json;
    ojson j = ojson::object();
    if (!kit.source.empty()) j["source"] = kit.source;
    if (kit.chop != 0) j["chop"] = int(kit.chop);
    ojson pads = ojson::array();
    for (const KitPad& p : kit.pads) {
        ojson pad = ojson::object();
        pad["sample"] = p.sample;
        ojson v = ojson::array();
        for (float x : p.v) v.push_back(tidy(x));
        pad["v"] = std::move(v);
        pads.push_back(std::move(pad));
    }
    j["pads"] = std::move(pads);
    return j;
}

bool kitFromJson(const nlohmann::json& j, KitState* out) {
    if (!j.is_object()) return false;
    KitState k = emptyKit();
    auto it = j.find("source");
    if (it != j.end() && it->is_string()) k.source = it->get<std::string>();
    it = j.find("chop");
    if (it != j.end() && it->is_number()) {
        const double c = it->get<double>();
        k.chop = std::isfinite(c) && c >= 1.0 && c <= 64.0 ? uint8_t(c) : 0;
    }
    it = j.find("pads");
    if (it != j.end() && it->is_array()) {
        const nlohmann::json& pads = *it;
        for (size_t i = 0; i < pads.size() && i < size_t(kKitPads); ++i) {
            const nlohmann::json& p = pads[i];
            if (!p.is_object()) continue;
            KitPad& pad = k.pads[i];
            auto s = p.find("sample");
            if (s != p.end() && s->is_string()) pad.sample = s->get<std::string>();
            auto v = p.find("v");
            if (v == p.end() || !v->is_array()) continue;
            for (size_t n = 0; n < v->size() && n < size_t(kKitValues); ++n) {
                const nlohmann::json& x = (*v)[n];
                if (!x.is_number()) continue;
                const double d = x.get<double>();
                if (!std::isfinite(d)) continue;
                pad.v[n] = float(d < 0.0 ? 0.0 : (d > 1.0 ? 1.0 : d));
            }
        }
    }
    *out = std::move(k);
    return true;
}

}  // namespace nr
