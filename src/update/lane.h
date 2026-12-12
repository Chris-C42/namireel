// SPDX-License-Identifier: GPL-3.0-or-later
// The lane file: a small JSON file the Brick Pro fetches at start to learn whether a newer
// version is out. There is one per lane, <base>/stable.json and <base>/test.json; the release
// tool writes them (tools/release.py, docs/releasing.md).
//
//   {
//     "format": 1,
//     "app": "namireel",
//     "platform": "brick",
//     "lane": "stable",
//     "version": "0.8.1",
//     "notes": ["three short lines", "of what is new", "at most 64 bytes each"],
//     "url": "https://github.com/.../namireel-0.8.1-brick.tar.gz",
//     "size": 9876543,
//     "sha256": "64 hex digits",
//     "unpacked_size": 23456789,       optional
//     "min_from": "0.8.0"              optional
//   }
//
// Versions in the field must read the files of the future, so:
//   - Any field this code does not know is ignored, so fields can be added (a signature, say)
//     without changing "format". "format" goes up only when a file must NOT be read by older
//     versions; they then offer nothing, so a change like that needs a bridge release that
//     older versions can still read, published first.
//   - "notes" may hold more than three entries, and entries that are not text; the first three
//     texts are shown.
//   - "min_from": the oldest version that may install this one directly. Older ones are not
//     offered it.
//   - "lane", when present, must be the lane asked for (a test file published as the stable one
//     is refused).
// Only https:// downloads are accepted; file:// only when a test asks for it.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nr {
namespace upd {

constexpr int kLaneFormat = 1;
constexpr size_t kMaxLaneBytes = 64 * 1024;
constexpr int64_t kMaxPackageBytes = int64_t(256) << 20;
constexpr int kNoteLines = 3;
constexpr size_t kMaxNoteBytes = 64;

struct Lane {
    int format = 0;
    std::string lane;              // as the file says, or "" when it does not
    std::string version;
    std::vector<std::string> notes;   // at most kNoteLines, each cleaned and cut to kMaxNoteBytes
    std::string url;
    int64_t size = 0;              // of the download, in bytes
    std::string sha256;            // of the download: 64 lower-case hex digits
    int64_t unpackedSize = 0;      // what it takes once unpacked; 0 when the file does not say
    std::string minFrom;           // "" when the file does not say
};

// Reads a lane file. `wantLane` is the lane it was fetched for. False, with a short reason in
// `why` for the log, when the file cannot be used.
bool parseLane(const std::string& text, const std::string& wantLane, bool allowFileUrls, Lane& out, std::string& why);

// True for a URL the updater may fetch: https:// (or file:// when allowed), printable ASCII
// with no spaces, at most 2000 bytes.
bool acceptableUrl(const std::string& url, bool allowFileUrls);

// What the updater makes of a lane file, given the version running and the versions gone back
// from (which are never offered by themselves again).
enum class OfferWhy { Offer, Same, Older, Skipped, NeedsNewerFirst };
OfferWhy decideOffer(const std::string& running, const Lane& lane, const std::vector<std::string>& skipped);
const char* offerWhyText(OfferWhy why);

}  // namespace upd
}  // namespace nr
