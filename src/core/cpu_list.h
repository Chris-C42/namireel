// SPDX-License-Identifier: GPL-3.0-or-later
// A set of processors as one bit each, and as text: "1-3", "0,2", "any". For the settings
// that keep the render threads to some processors (audio/render_pool.h).
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace nr {

// "1-3", "0,2-3", "any" (which is 0). False for anything else.
inline bool parseCpuList(const std::string& text, uint64_t& mask) {
    mask = 0;
    if (text == "any") return true;
    size_t at = 0;
    while (at < text.size()) {
        char* end = nullptr;
        const long a = std::strtol(text.c_str() + at, &end, 10);
        if (end == text.c_str() + at || a < 0 || a > 63) return false;
        long b = a;
        at = (size_t)(end - text.c_str());
        if (at < text.size() && text[at] == '-') {
            b = std::strtol(text.c_str() + at + 1, &end, 10);
            if (end == text.c_str() + at + 1 || b < a || b > 63) return false;
            at = (size_t)(end - text.c_str());
        }
        for (long c = a; c <= b; ++c) mask |= uint64_t(1) << c;
        if (at < text.size()) {
            if (text[at] != ',') return false;
            ++at;
        }
    }
    return mask != 0;
}

inline std::string cpuListText(uint64_t mask) {
    if (mask == 0) return "any";
    std::string out;
    for (int c = 0; c < 64; ++c) {
        if (!(mask & (uint64_t(1) << c))) continue;
        int e = c;
        while (e + 1 < 64 && (mask & (uint64_t(1) << (e + 1)))) ++e;
        char b[32];
        if (e > c) std::snprintf(b, sizeof b, "%s%d-%d", out.empty() ? "" : ",", c, e);
        else std::snprintf(b, sizeof b, "%s%d", out.empty() ? "" : ",", c);
        out += b;
        c = e;
    }
    return out;
}

}  // namespace nr
