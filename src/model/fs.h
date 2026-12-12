// SPDX-License-Identifier: GPL-3.0-or-later
// The few file operations the model needs. <filesystem> is not usable with the device's
// GCC 8.3, so these sit on calls that exist on Linux and on MinGW-w64.
//
// Paths are plain byte strings handed to the C library as they are. '/' works as a separator
// on every platform; '\\' is also understood on Windows. None of these functions throws.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace nr {
namespace fs {

// "dir/name", without doubling a separator that is already there.
std::string join(const std::string& dir, const std::string& name);

bool exists(const std::string& path);
bool isDir(const std::string& path);
bool isFile(const std::string& path);

// Creates the directory and every missing parent. True when it exists afterwards.
bool makeDirs(const std::string& path);

// The names in a directory (no "." or ".."), sorted. False when it cannot be read.
bool listDir(const std::string& dir, std::vector<std::string>* names);

// True when the file is gone afterwards (also when it was never there). Never removes a
// directory.
bool removeFile(const std::string& path);
// Removes an empty directory. True when it is gone afterwards (also when it was never there).
bool removeDir(const std::string& path);

// Renames the file `from` to `to`, replacing the file `to` if it exists. Where rename cannot
// replace a file (Windows, some FAT drivers), the old file is removed first.
bool replaceFile(const std::string& from, const std::string& to);

// Renames a directory with everything in it. `to` must not exist, and its parent must: this
// never merges two folders and never moves one onto another storage.
bool renameDir(const std::string& from, const std::string& to);

// Copies a file through "<to>.tmp", so `to` is either the whole copy or not there. A file
// already at `to` is replaced.
bool copyFile(const std::string& from, const std::string& to);

// When a file or directory was last written, in seconds since 1970; 0 when it cannot be told.
int64_t modifiedTime(const std::string& path);

bool readFile(const std::string& path, std::string* out);

// Writes to "<path>.tmp", flushes it to storage, then renames it over `path`, so a crash
// never leaves a half-written file under the real name.
bool writeFile(const std::string& path, const std::string& data);

// The temporary name writeFile() uses for a path.
std::string tempName(const std::string& path);

// Flushes an open file's buffers and asks the system to put the data on storage. For code
// that writes a temporary file itself before calling replaceFile().
bool syncToStorage(std::FILE* file);

}  // namespace fs
}  // namespace nr
