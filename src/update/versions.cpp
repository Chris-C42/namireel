// SPDX-License-Identifier: GPL-3.0-or-later
#include "update/versions.h"

namespace nr {
namespace upd {

namespace {
constexpr int kMaxPart = 99999;
}

bool parseVersion(const std::string& text, Version& out) {
    Version v;
    size_t i = 0;
    const size_t n = text.size();
    if (n == 0 || n > 32) return false;
    while (true) {
        if (v.count == 4) return false;
        if (i >= n || text[i] < '0' || text[i] > '9') return false;
        long part = 0;
        size_t digits = 0;
        while (i < n && text[i] >= '0' && text[i] <= '9') {
            part = part * 10 + (text[i] - '0');
            if (part > kMaxPart) return false;
            ++i;
            ++digits;
        }
        if (digits > 5) return false;
        v.parts[v.count++] = int(part);
        if (i == n) break;
        if (text[i] != '.') return false;
        ++i;
    }
    out = v;
    return true;
}

bool isVersion(const std::string& text) {
    Version v;
    return parseVersion(text, v);
}

int compareVersions(const Version& a, const Version& b) {
    for (int i = 0; i < 4; ++i) {
        if (a.parts[i] != b.parts[i]) return a.parts[i] < b.parts[i] ? -1 : 1;
    }
    return 0;
}

int compareVersions(const std::string& a, const std::string& b, bool* ok) {
    Version va, vb;
    const bool good = parseVersion(a, va) && parseVersion(b, vb);
    if (ok) *ok = good;
    return good ? compareVersions(va, vb) : 0;
}

}  // namespace upd
}  // namespace nr
