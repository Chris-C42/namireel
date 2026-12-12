// SPDX-License-Identifier: GPL-3.0-or-later
// Sampling the tape: a stretch of some tracks rendered to audio for the samplers, the way a
// bounce renders the other tracks (audio/tape_render.h). Never call it on the audio thread.
#pragma once

#include <cstdint>
#include <vector>

#include "engines/registry.h"
#include "model/project.h"
#include "model/takes.h"

namespace nr {

// The project a sample of `tracks` (a bit per track) is rendered from: those tracks as they are
// heard, after their strips and with their sends (their mutes count, solos do not: the
// selection is the solo), every other track silent, the loop off, and the master's own stages
// and the machine's transport and playback stages left out, as for a bounce
// (bounceSource in audio/tape_render.h).
Project sampleSource(const Project& project, uint32_t tracks);

// Renders tape frames [frameFrom, frameTo) of sampleSource(project, tracks) into 16-bit
// interleaved stereo PCM in `pcm`: through the machine's record stage, with the bounce's 5 ms
// fade at the end and the same dither, so the result is bit for bit what bounceRange() puts on
// a free track that is not selected. Returns false (and leaves `pcm` empty) when the range is
// empty or nothing in it sounded. `mono`, when given, says whether both sides were the same
// before the dither (the tracks were all mono and centred): then the left side alone is the
// sample, at half the memory.
bool sampleRange(const Project& project, const TakeStore& takes, const ModuleRegistry& registry, uint32_t tracks,
                 int64_t frameFrom, int64_t frameTo, std::vector<int16_t>& pcm, bool* mono = nullptr);

// The left side of interleaved stereo PCM.
std::vector<int16_t> leftOf(const std::vector<int16_t>& stereo);

}  // namespace nr
