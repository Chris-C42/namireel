// SPDX-License-Identifier: GPL-3.0-or-later
// Modulation in the renderer: each track's two sources, A and B, the parameters they move, and
// what those were last told. The Renderer keeps one ModTrack per track and drives it from
// audio/modulation.cpp (see engines/module.h for the source's side of the contract):
//
//  - applySnapshot() calls modSync() for every track once the slots are up to date: the
//    sources' own parameters are passed on, and the lists of targets are rebuilt from the
//    sound's depths. A parameter that stops being modulated gets its own value back at once.
//  - Every block, after the clip notes and the automation and before anything is rendered,
//    modulate() ticks B, moves A's own parameters by B where the sound says so, then ticks A,
//    and sends each target
//        base + depthA * A + depthB * B, kept within 0..1
//    where base is what the renderer last sent the parameter by itself (the sound's value, or
//    its automation). B can move A but A never moves B, so there is no loop. A target that only
//    one source moves is sent exactly modulatedValue(base, depth, value), as when a sound had
//    one source. Only values that changed are sent, plus any the renderer has just overwritten.
//  - The track's audio is measured for the sources only when one wants it (Wake): its peak
//    before the effects and after them. Both sources get the same keys and levels.
//
// A track with both mod slots empty costs two pointer tests a block. Nothing here allocates.
#pragma once

#include <cstdint>

#include "core/types.h"
#include "engines/module.h"

namespace nr {

// One parameter the sources move.
struct ModTarget {
    uint8_t slot = 0;        // kSlotInstrument, kSlotFx1, kSlotFx2
    uint8_t index = 0;       // paramIndex()
    float depth = 0.f;       // source A's depth, -1..1 (0 when A does not move it, or is off)
    float depthB = 0.f;      // source B's; the two are never both 0
    float sent = -1.f;       // what the module was last told; -1 sends again
};

struct ModTrack {
    static constexpr int kMaxTargets = 3 * kParamsPerModule;

    bool active = false;     // source A is in its slot and switched on
    bool activeB = false;    // ... and source B
    bool listen = false;     // ... and one of them reads the track's level
    int keys = 0;            // notes started since the last tick
    float levelPre = 0.f, levelPost = 0.f;   // the track's peaks since the last tick
    float value = 0.f;       // A's latest output; 0 without it
    float valueB = 0.f;      // B's
    int count = 0;
    ModTarget targets[kMaxTargets];
    uint32_t mask[3] = {0, 0, 0};    // which parameters of each slot are in targets[]
    uint32_t dirty[3] = {0, 0, 0};   // ... and which the renderer has sent its own value since
    float params[kParamsPerModule] = {};    // A's own parameters as last told
    float paramsB[kParamsPerModule] = {};   // B's
    // The clip's moves of the sources' own parameters (audio/clip_moves.cpp; [kModA], [kModB]):
    // while a bit of `moved` is set, that parameter's base is `move`, not the sound's value.
    uint32_t moved[2] = {0, 0};
    float move[2][kParamsPerModule] = {};
    float baseA(int i) const { return moved[0] & (1u << i) ? move[0][i] : params[i]; }
    // B moving A's own parameters: which ones, by how much, and what A was last told.
    uint32_t maskOnA = 0;
    float depthOnA[kParamsPerModule] = {};
    float sentOnA[kParamsPerModule] = {};

    // The renderer has sent a parameter its unmodulated value.
    void overwritten(int slot, int index) {
        if (slot >= 0 && slot < 3 && index >= 0 && index < kParamsPerModule) dirty[slot] |= 1u << index;
    }
    // A note started on the track's instrument.
    void keyStarted() { ++keys; }
    // A block of the track's audio, before (post = false) or after its effects.
    void hear(const float* left, const float* right, int frames, bool post);
};

}  // namespace nr
