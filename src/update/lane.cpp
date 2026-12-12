// SPDX-License-Identifier: GPL-3.0-or-later
#include "update/lane.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <limits>

#include "nlohmann/json.hpp"
#include "update/versions.h"

namespace nr {
namespace upd {

namespace {

using json = nlohmann::json;

const json* member(const json& j, const char* name) {
    const json::const_iterator it = j.find(name);
    return it == j.end() ? nullptr : &*it;
}

bool textMember(const json& j, const char* name, std::string& out) {
    const json* m = member(j, name);
    if (!m || !m->is_string()) return false;
    out = m->get_ref<const std::string&>();
    return true;
}

// A whole number of bytes: an unsigned or signed integer, or a float with no fraction.
bool bytesMember(const json& j, const char* name, int64_t& out) {
    const json* m = member(j, name);
    if (!m) return false;
    if (m->is_number_unsigned()) {
        const uint64_t v = m->get<uint64_t>();
        if (v > uint64_t(std::numeric_limits<int64_t>::max())) return false;
        out = int64_t(v);
        return true;
    }
    if (m->is_number_integer()) {
        out = m->get<int64_t>();
        return true;
    }
    return false;
}

bool isHex(const std::string& s) {
    for (char c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
    return true;
}

// Control characters become spaces, runs of spaces become one, the ends are trimmed, and the
// line is cut to kMaxNoteBytes without splitting a UTF-8 character.
std::string cleanNote(const std::string& in) {
    std::string s;
    for (char ch : in) {
        const unsigned char c = (unsigned char)ch;
        const char put = (c < 0x20 || c == 0x7f) ? ' ' : ch;
        if (put == ' ' && (s.empty() || s.back() == ' ')) continue;
        s.push_back(put);
    }
    while (!s.empty() && s.back() == ' ') s.pop_back();
    if (s.size() > kMaxNoteBytes) {
        size_t cut = kMaxNoteBytes;
        while (cut > 0 && ((unsigned char)s[cut] & 0xC0) == 0x80) --cut;
        s.resize(cut);
        while (!s.empty() && s.back() == ' ') s.pop_back();
    }
    return s;
}

}  // namespace

bool acceptableUrl(const std::string& url, bool allowFileUrls) {
    if (url.empty() || url.size() > 2000) return false;
    for (char ch : url) {
        const unsigned char c = (unsigned char)ch;
        if (c <= 0x20 || c >= 0x7f) return false;
    }
    std::string scheme;
    const size_t colon = url.find("://");
    if (colon == std::string::npos || colon == 0) return false;
    for (size_t i = 0; i < colon; ++i) scheme.push_back(char(std::tolower((unsigned char)url[i])));
    if (scheme == "https") return url.size() > colon + 3;
    if (scheme == "file" && allowFileUrls) return url.size() > colon + 3;
    return false;
}

bool parseLane(const std::string& text, const std::string& wantLane, bool allowFileUrls, Lane& out, std::string& why) {
    if (text.empty()) {
        why = "the lane file is empty";
        return false;
    }
    if (text.size() > kMaxLaneBytes) {
        why = "the lane file is too large";
        return false;
    }
    const json j = json::parse(text, nullptr, false);
    if (j.is_discarded()) {
        why = "the lane file is not JSON (cut short, or not a lane file)";
        return false;
    }
    if (!j.is_object()) {
        why = "the lane file is not a JSON object";
        return false;
    }
    Lane l;
    {
        const json* f = member(j, "format");
        if (!f || !f->is_number_integer() || f->get<int64_t>() < 1) {
            why = "the lane file has no format number";
            return false;
        }
        if (f->get<int64_t>() > kLaneFormat) {
            why = "the lane file is format " + std::to_string(f->get<int64_t>()) + ", newer than this version reads (" +
                  std::to_string(kLaneFormat) + ")";
            return false;
        }
        l.format = int(f->get<int64_t>());
    }
    std::string app, platform;
    if (!textMember(j, "app", app) || app != "namireel") {
        why = "the lane file is not for NamiReel";
        return false;
    }
    if (!textMember(j, "platform", platform) || platform != "brick") {
        why = "the lane file is not for the Brick Pro";
        return false;
    }
    if (member(j, "lane")) {
        if (!textMember(j, "lane", l.lane)) {
            why = "the lane file's lane is not text";
            return false;
        }
        if (!wantLane.empty() && l.lane != wantLane) {
            why = "the lane file is for the " + l.lane + " lane, not " + wantLane;
            return false;
        }
    }
    if (!textMember(j, "version", l.version) || !isVersion(l.version)) {
        why = "the lane file has no usable version";
        return false;
    }
    if (!textMember(j, "url", l.url) || !acceptableUrl(l.url, allowFileUrls)) {
        why = "the lane file's download address is missing or not https://";
        return false;
    }
    if (!bytesMember(j, "size", l.size) || l.size <= 0 || l.size > kMaxPackageBytes) {
        why = "the lane file's download size is missing or out of range";
        return false;
    }
    if (!textMember(j, "sha256", l.sha256) || l.sha256.size() != 64 || !isHex(l.sha256)) {
        why = "the lane file's SHA-256 is missing or not 64 hex digits";
        return false;
    }
    std::transform(l.sha256.begin(), l.sha256.end(), l.sha256.begin(),
                   [](char c) { return char(std::tolower((unsigned char)c)); });
    if (member(j, "unpacked_size")) {
        if (!bytesMember(j, "unpacked_size", l.unpackedSize) || l.unpackedSize < 0 || l.unpackedSize > 4 * kMaxPackageBytes) {
            why = "the lane file's unpacked size is out of range";
            return false;
        }
    }
    if (member(j, "min_from")) {
        if (!textMember(j, "min_from", l.minFrom) || !isVersion(l.minFrom)) {
            why = "the lane file's min_from is not a version";
            return false;
        }
    }
    if (const json* notes = member(j, "notes")) {
        if (notes->is_array()) {
            for (const json& n : *notes) {
                if (int(l.notes.size()) >= kNoteLines) break;
                if (!n.is_string()) continue;
                const std::string line = cleanNote(n.get_ref<const std::string&>());
                if (!line.empty()) l.notes.push_back(line);
            }
        } else if (notes->is_string()) {
            const std::string line = cleanNote(notes->get_ref<const std::string&>());
            if (!line.empty()) l.notes.push_back(line);
        }
    }
    out = l;
    why.clear();
    return true;
}

OfferWhy decideOffer(const std::string& running, const Lane& lane, const std::vector<std::string>& skipped) {
    bool ok = false;
    const int c = compareVersions(lane.version, running, &ok);
    if (!ok) return OfferWhy::Same;   // a running version that is not one: offer nothing
    if (c == 0) return OfferWhy::Same;
    if (c < 0) return OfferWhy::Older;
    for (const std::string& s : skipped) {
        bool sok = false;
        if (compareVersions(s, lane.version, &sok) == 0 && sok) return OfferWhy::Skipped;
    }
    if (!lane.minFrom.empty() && compareVersions(running, lane.minFrom) < 0) return OfferWhy::NeedsNewerFirst;
    return OfferWhy::Offer;
}

const char* offerWhyText(OfferWhy why) {
    switch (why) {
    case OfferWhy::Offer: return "newer";
    case OfferWhy::Same: return "up to date";
    case OfferWhy::Older: return "up to date (the lane has an older version)";
    case OfferWhy::Skipped: return "up to date (the lane's version was gone back from)";
    case OfferWhy::NeedsNewerFirst: return "the lane's version cannot be installed from this one";
    }
    return "";
}

}  // namespace upd
}  // namespace nr
