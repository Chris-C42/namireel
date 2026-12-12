// SPDX-License-Identifier: GPL-3.0-or-later
// Finding things in the guide's tables (guide_data.cpp is written by guide/app_export.py).
#include <cstring>

#include "ui/help/guide_data.h"

namespace nr {
namespace guide {

const Control* findControl(const char* id) {
    if (!id) return nullptr;
    for (int i = 0; i < kBrick.controlCount; ++i)
        if (std::strcmp(kBrick.controls[i].id, id) == 0) return &kBrick.controls[i];
    return nullptr;
}

const Map* findMap(const char* id) {
    if (!id) return nullptr;
    for (int i = 0; i < kMapCount; ++i)
        if (std::strcmp(kMaps[i].id, id) == 0) return &kMaps[i];
    return nullptr;
}

const Layer* findLayer(const Map* map, const char* id) {
    if (!map || !id) return nullptr;
    for (int i = 0; i < map->layerCount; ++i)
        if (std::strcmp(map->layers[i].id, id) == 0) return &map->layers[i];
    return nullptr;
}

const GullPose* findGullPose(const char* name) {
    if (!name) return nullptr;
    for (int i = 0; i < kGullPoseCount; ++i)
        if (std::strcmp(kGullPoses[i].name, name) == 0) return &kGullPoses[i];
    return nullptr;
}

}  // namespace guide
}  // namespace nr
