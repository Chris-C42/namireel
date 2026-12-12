// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/fs.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>

#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace nr {
namespace fs {

namespace {

bool isSeparator(char c) {
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

// "dir/" means "dir". The C library on Windows refuses to stat a path that ends in a
// separator, so trailing ones are dropped before a path is looked up. A root ("/", "C:/")
// keeps its separator.
std::string trimmed(const std::string& path) {
    size_t n = path.size();
    while (n > 1 && isSeparator(path[n - 1])) {
#ifdef _WIN32
        if (n == 3 && path[1] == ':') break;
#endif
        --n;
    }
    return path.substr(0, n);
}

bool statPath(const std::string& path, struct stat* st) {
    if (path.empty()) return false;
    return stat(trimmed(path).c_str(), st) == 0;
}

bool makeOneDir(const std::string& path) {
#ifdef _WIN32
    const int r = _mkdir(path.c_str());
#else
    const int r = mkdir(path.c_str(), 0755);
#endif
    return r == 0 || isDir(path);
}

}  // namespace

bool syncToStorage(std::FILE* f) {
    if (!f || std::fflush(f) != 0) return false;
#ifdef _WIN32
    return _commit(_fileno(f)) == 0;
#else
    // Some filesystems do not support fsync; that is not a write failure.
    return fsync(fileno(f)) == 0 || errno == EINVAL || errno == ENOSYS;
#endif
}

std::string join(const std::string& dir, const std::string& name) {
    if (dir.empty()) return name;
    if (name.empty()) return dir;
    if (isSeparator(dir[dir.size() - 1])) return dir + name;
    return dir + "/" + name;
}

bool exists(const std::string& path) {
    struct stat st;
    return statPath(path, &st);
}

bool isDir(const std::string& path) {
    struct stat st;
    return statPath(path, &st) && (st.st_mode & S_IFMT) == S_IFDIR;
}

bool isFile(const std::string& path) {
    struct stat st;
    return statPath(path, &st) && (st.st_mode & S_IFMT) == S_IFREG;
}

bool makeDirs(const std::string& rawPath) {
    if (rawPath.empty()) return false;
    const std::string path = trimmed(rawPath);
    if (isDir(path)) return true;
    // Create each prefix that ends at a separator, then the whole path.
    for (size_t i = 1; i < path.size(); ++i) {
        if (!isSeparator(path[i]) || isSeparator(path[i - 1])) continue;
        const std::string prefix = path.substr(0, i);
#ifdef _WIN32
        if (prefix.size() == 2 && prefix[1] == ':') continue;   // a drive letter, not a folder
#endif
        makeOneDir(prefix);   // failures show up when the full path is tried
    }
    return makeOneDir(path);
}

bool listDir(const std::string& dir, std::vector<std::string>* names) {
    if (names) names->clear();
    if (dir.empty()) return false;
    DIR* d = opendir(trimmed(dir).c_str());
    if (!d) return false;
    while (dirent* e = readdir(d)) {
        const std::string name = e->d_name;
        if (name == "." || name == "..") continue;
        if (names) names->push_back(name);
    }
    closedir(d);
    if (names) std::sort(names->begin(), names->end());
    return true;
}

bool removeFile(const std::string& path) {
    if (isDir(path)) return false;   // std::remove would take an empty folder on some systems
    if (std::remove(path.c_str()) == 0) return true;
    return !exists(path);
}

bool removeDir(const std::string& rawPath) {
    const std::string path = trimmed(rawPath);
    if (!exists(path)) return true;
    if (!isDir(path)) return false;
#ifdef _WIN32
    if (_rmdir(path.c_str()) == 0) return true;
#else
    if (rmdir(path.c_str()) == 0) return true;
#endif
    return !exists(path);
}

bool replaceFile(const std::string& from, const std::string& to) {
    if (std::rename(from.c_str(), to.c_str()) == 0) return true;
    // Only an ordinary file is ever removed to make way; a folder in the way is a failure.
    if (!isFile(from) || !isFile(to)) return false;
    if (std::remove(to.c_str()) != 0) return false;
    return std::rename(from.c_str(), to.c_str()) == 0;
}

bool renameDir(const std::string& rawFrom, const std::string& rawTo) {
    const std::string from = trimmed(rawFrom), to = trimmed(rawTo);
    if (!isDir(from) || exists(to)) return false;
    return std::rename(from.c_str(), to.c_str()) == 0;
}

bool copyFile(const std::string& from, const std::string& to) {
    if (!isFile(from)) return false;
    std::FILE* in = std::fopen(from.c_str(), "rb");
    if (!in) return false;
    const std::string tmp = tempName(to);
    std::FILE* out = std::fopen(tmp.c_str(), "wb");
    if (!out) {
        std::fclose(in);
        return false;
    }
    bool ok = true;
    char buf[65536];
    size_t n;
    while (ok && (n = std::fread(buf, 1, sizeof buf, in)) > 0) ok = std::fwrite(buf, 1, n, out) == n;
    ok = ok && std::ferror(in) == 0;
    std::fclose(in);
    ok = ok && syncToStorage(out);
    ok = (std::fclose(out) == 0) && ok;
    if (ok && replaceFile(tmp, to)) return true;
    std::remove(tmp.c_str());
    return false;
}

int64_t modifiedTime(const std::string& path) {
    struct stat st;
    return statPath(path, &st) ? int64_t(st.st_mtime) : 0;
}

bool readFile(const std::string& path, std::string* out) {
    if (out) out->clear();
    if (!isFile(path)) return false;
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::string data;
    char buf[16384];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) data.append(buf, n);
    const bool ok = std::ferror(f) == 0;
    std::fclose(f);
    if (ok && out) out->swap(data);
    return ok;
}

std::string tempName(const std::string& path) { return path + ".tmp"; }

bool writeFile(const std::string& path, const std::string& data) {
    const std::string tmp = tempName(path);
    std::FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = data.empty() || std::fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = ok && syncToStorage(f);
    ok = (std::fclose(f) == 0) && ok;
    if (!ok) {
        std::remove(tmp.c_str());
        return false;
    }
    if (replaceFile(tmp, path)) return true;
    // If the old file is already gone, the temporary file is the only copy left: keep it.
    if (exists(path)) std::remove(tmp.c_str());
    return false;
}

}  // namespace fs
}  // namespace nr
