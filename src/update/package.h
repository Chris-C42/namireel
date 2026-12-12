// SPDX-License-Identifier: GPL-3.0-or-later
// What a release archive must hold, and the checks made on it before a version is trusted.
//
// A release is namireel-<version>-brick.tar.gz holding the whole app folder, NamiReel/, so the
// same file serves a first install by hand. The updater takes only NamiReel/v<version>/ out of
// it. That folder's MANIFEST lists the SHA-256 of every other file in it, one per line, as
// sha256sum writes them ("<64 hex>  <path>", the path relative to the folder).
#pragma once

#include <atomic>
#include <string>
#include <vector>

namespace nr {
namespace upd {

// The names `tar -t` gave for an archive. Every one must lie under NamiReel/, be relative, and
// have no ".." part, and NamiReel/v<version>/ must be among them. `types`, when not empty, is the
// first character of each line of `tar -tv` (the kind of entry): only '-' (a file) and 'd' (a
// folder) are allowed, so links never reach the card.
bool checkArchiveNames(const std::vector<std::string>& names, const std::vector<char>& types,
                       const std::string& version, std::string& why);

// Every file in the folder matches its line in the folder's MANIFEST, and every line has its
// file: nothing missing, nothing extra, no links. run.sh and namireel must be listed.
bool verifyManifest(const std::string& slotDir, std::string& why, const std::atomic<bool>* cancel = nullptr);

// Removes a folder and everything in it, without following links. True when it is gone.
bool removeTree(const std::string& path);

}  // namespace upd
}  // namespace nr
