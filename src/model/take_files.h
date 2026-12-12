// SPDX-License-Identifier: GPL-3.0-or-later
// How takes are named on disk: <project dir>/takes/<id as at least 6 digits>.wav.
// Shared by the take store and the project saver.
#pragma once

#include <cstdio>
#include <string>

#include "model/fs.h"
#include "model/project.h"

namespace nr {

inline std::string takesDir(const std::string& projectDir) { return fs::join(projectDir, "takes"); }

inline std::string takeFileName(TakeId id) {
    char name[32];
    std::snprintf(name, sizeof name, "%06u.wav", (unsigned)id);
    return name;
}

// Reads the id from a take's file name. Only the exact name takeFileName() would produce is
// accepted, so no two files can ever claim the same take.
inline bool parseTakeFileName(const std::string& name, TakeId* idOut) {
    if (name.size() < 10 || name.size() > 14) return false;   // 6 to 10 digits plus ".wav"
    const size_t digits = name.size() - 4;
    if (name.compare(digits, 4, ".wav") != 0) return false;
    uint64_t id = 0;
    for (size_t i = 0; i < digits; ++i) {
        if (name[i] < '0' || name[i] > '9') return false;
        id = id * 10 + uint64_t(name[i] - '0');
    }
    if (id == 0 || id > 0xFFFFFFFFull) return false;
    if (takeFileName(TakeId(id)) != name) return false;
    if (idOut) *idOut = TakeId(id);
    return true;
}

}  // namespace nr
