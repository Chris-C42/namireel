// SPDX-License-Identifier: GPL-3.0-or-later
// Shared by the model tests.
#pragma once

#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <ostream>   // doctest prints the shared pointers that the sharing checks compare
#include <string>
#include <vector>

#include "doctest.h"

#include "model/edit.h"
#include "model/fs.h"
#include "model/project.h"

namespace nrtest {

// Ids for pieces an edit creates. They start high so a test can tell them from its own.
struct SeqIds : nr::IdSource {
    uint32_t next = 1000;
    uint32_t newId() override { return next++; }
};

inline nr::Note makeNote(int32_t start, int32_t length, int pitch, int velocity = 100) {
    nr::Note n;
    n.start = start;
    n.length = length;
    n.pitch = uint8_t(pitch);
    n.velocity = uint8_t(velocity);
    return n;
}

inline nr::Clip makeClip(uint32_t id, int64_t start, int64_t length) {
    nr::Clip c;
    c.id = id;
    c.start = start;
    c.length = length;
    return c;
}

inline nr::Region makeRegion(uint32_t id, nr::TakeId take, int64_t start, int64_t length, int64_t offset = 0) {
    nr::Region r;
    r.id = id;
    r.take = take;
    r.start = start;
    r.length = length;
    r.offset = offset;
    return r;
}

// The take frame a region plays at a tape frame, by the rule written in edit.h.
inline int64_t takeFrameAt(const nr::Region& r, int64_t tapeFrame) {
    const int64_t i = tapeFrame - r.start;
    return r.reversed ? r.offset + r.length - 1 - i : r.offset + i;
}

// Fails the test, with the reason, when an arrangement breaks a rule.
#define NR_CHECK_VALID(arr)                                   \
    do {                                                      \
        std::string nrWhy_;                                   \
        const bool nrOk_ = nr::validate(*(arr), &nrWhy_);     \
        CHECK_MESSAGE(nrOk_, nrWhy_);                         \
    } while (0)

#define NR_REQUIRE_VALID(arr)                                 \
    do {                                                      \
        std::string nrWhy_;                                   \
        const bool nrOk_ = nr::validate(*(arr), &nrWhy_);     \
        REQUIRE_MESSAGE(nrOk_, nrWhy_);                       \
    } while (0)

// ---- temporary folders (always under the system's temporary directory) ----

inline void removeTree(const std::string& path) {
    if (nr::fs::isDir(path)) {
        std::vector<std::string> names;
        nr::fs::listDir(path, &names);
        for (const std::string& name : names) removeTree(nr::fs::join(path, name));
        nr::fs::removeDir(path);
    } else {
        nr::fs::removeFile(path);
    }
}

struct TempDir {
    std::string path;

    explicit TempDir(const char* tag) {
        static int counter = 0;
        const char* base = std::getenv("TMPDIR");
#ifdef _WIN32
        if (!base) base = std::getenv("TEMP");
#endif
        if (!base || !*base) base = "/tmp";
        path = nr::fs::join(base, std::string("nr_model_") + tag + "_" + std::to_string((long long)std::time(nullptr)) +
                                      "_" + std::to_string((long)std::clock()) + "_" + std::to_string(counter++));
        removeTree(path);
        REQUIRE(nr::fs::makeDirs(path));
    }
    ~TempDir() { removeTree(path); }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    std::string file(const std::string& name) const { return nr::fs::join(path, name); }
};

}  // namespace nrtest
