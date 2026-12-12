// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/names.h"

namespace nr {

namespace {

constexpr const char* kFirstWords[16] = {"salt",  "brine", "kelp",  "foam",    "gull",  "pier", "dune",  "reef",
                                         "misty", "sandy", "flint", "harbour", "jetty", "tern", "spray", "pebble"};
constexpr const char* kSecondWords[16] = {"wave", "shell", "buoy", "rope", "sail", "pool",   "breeze",  "anchor",
                                          "net",  "crab",  "wake", "mast", "keel", "beacon", "current", "shoal"};

}  // namespace

std::string twoWordName(uint32_t seed) {
    return std::string(kFirstWords[seed % 16u]) + " " + kSecondWords[(seed / 16u) % 16u];
}

uint32_t nameSeed(const std::vector<std::string>& taken) {
    uint32_t h = 2166136261u;
    for (const std::string& name : taken) {
        for (char ch : name) {
            h ^= uint32_t((unsigned char)ch);
            h *= 16777619u;
        }
        h ^= 0xFFu;   // the end of a name, so "ab", "c" and "a", "bc" differ
        h *= 16777619u;
    }
    // The low bits of this hash move little between short inputs; fold the high ones in.
    return h ^ (h >> 15);
}

std::string tidyName(const std::string& name, int maxLength) {
    std::string out;
    bool gap = false;
    for (char ch : name) {
        char c = ch;
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        const bool keep = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
        if (keep) {
            if (gap && !out.empty()) out += ' ';
            out += c;
            gap = false;
        } else {
            gap = true;   // a space, or anything a folder name should not hold
        }
    }
    if (maxLength > 0 && out.size() > size_t(maxLength)) out.resize(size_t(maxLength));
    while (!out.empty() && out[out.size() - 1] == ' ') out.erase(out.size() - 1);
    return out;
}

}  // namespace nr
