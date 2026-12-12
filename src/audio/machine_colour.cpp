// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/machine_colour.h"

#include <cstring>

namespace nr {

// ---- one machine's stage ----

MachineKind TapeColour::kindOf(const MachineSpec& spec) {
    return spec.character > 0.f ? spec.kind : MachineKind::Plain;
}

void TapeColour::Voice::configure(const MachineSpec& spec) {
    kind = kindOf(spec);
    character = spec.character;
    trim = spec.playTrim > 0.f ? spec.playTrim : 1.f;
    switch (kind) {
    case MachineKind::Worn: worn.configure(character); break;
    case MachineKind::Memo: memo.configure(spec.hissLevel, character); break;
    case MachineKind::Video: video.configure(spec.hissLevel, character); break;
    case MachineKind::Twelve: twelve.configure(character); break;
    case MachineKind::Disc: disc.configure(character); break;
    default: break;
    }
}

void TapeColour::Voice::setCharacter(const MachineSpec& spec) {
    character = spec.character;
    trim = spec.playTrim > 0.f ? spec.playTrim : 1.f;
    switch (kind) {
    case MachineKind::Worn: worn.setCharacter(character); break;
    case MachineKind::Memo: memo.setCharacter(spec.hissLevel, character); break;
    case MachineKind::Video: video.setCharacter(spec.hissLevel, character); break;
    case MachineKind::Twelve: twelve.setCharacter(character); break;
    case MachineKind::Disc: disc.setCharacter(character); break;
    default: break;
    }
}

void TapeColour::Voice::reset(uint32_t seed) {
    switch (kind) {
    case MachineKind::Worn: worn.reset(seed); break;
    case MachineKind::Memo: memo.reset(seed); break;
    case MachineKind::Video: video.reset(seed); break;
    case MachineKind::Twelve: twelve.reset(); break;
    case MachineKind::Disc: disc.reset(seed); break;
    default: break;
    }
}

void TapeColour::Voice::clear() {
    switch (kind) {
    case MachineKind::Worn: worn.clear(); break;
    case MachineKind::Memo: memo.clear(); break;
    case MachineKind::Video: video.clear(); break;
    case MachineKind::Twelve: twelve.clear(); break;
    case MachineKind::Disc: disc.clear(); break;
    default: break;
    }
}

void TapeColour::Voice::process(float* l, float* r, int n, const machines::PlayClock& clock) {
    switch (kind) {
    case MachineKind::Worn: worn.process(l, r, n, clock); break;
    case MachineKind::Memo: memo.process(l, r, n, clock); break;
    case MachineKind::Video: video.process(l, r, n, clock); break;
    case MachineKind::Twelve: twelve.process(l, r, n, clock); break;
    case MachineKind::Disc: disc.process(l, r, n, clock); break;
    default: return;
    }
    if (trim != 1.f) {
        for (int i = 0; i < n; ++i) {
            l[i] *= trim;
            r[i] *= trim;
        }
    }
}

// ---- the stage with its crossfade ----

void TapeColour::configure(const MachineSpec& spec, bool glide) {
    if (!glide) {
        voice_[cur_].configure(spec);
        fadeLeft_ = 0;
        hasPending_ = false;
        return;
    }
    if (fadeLeft_ > 0) {
        pending_ = spec;
        hasPending_ = true;
        return;
    }
    // One machine per kind, apart from the plain ones, which have no stage: the same kind is
    // the same stage, and there is nothing to change but its character amount.
    if (kindOf(spec) == voice_[cur_].kind) {
        if (voice_[cur_].kind == MachineKind::Plain || spec.character == voice_[cur_].character) return;
        // Another amount: the stage as it is now, every state and all, retuned, fades in over
        // itself, so the change glides.
        voice_[1 - cur_] = voice_[cur_];
        cur_ = 1 - cur_;
        voice_[cur_].setCharacter(spec);
        fadeLeft_ = kFadeFrames;
        return;
    }
    cur_ = 1 - cur_;
    voice_[cur_].configure(spec);
    fadeLeft_ = kFadeFrames;
}

void TapeColour::reset(uint32_t seed) {
    voice_[0].reset(seed);
    voice_[1].reset(seed);
}

void TapeColour::clear() {
    voice_[0].clear();
    voice_[1].clear();
}

void TapeColour::process(float* l, float* r, int frames, float rate, float runFrom, float runTo) {
    if (!active() || frames <= 0) return;
    // In pieces of at most one engine block (the size of the leaving voice's buffers); the
    // renderer always sends exactly one.
    for (int at = 0; at < frames; at += kBlock) {
        const int n = frames - at < kBlock ? frames - at : kBlock;
        machines::PlayClock clock;
        clock.rate = rate;
        clock.run0 = runFrom + (runTo - runFrom) * float(at) / float(frames);
        clock.run1 = runFrom + (runTo - runFrom) * float(at + n) / float(frames);
        run(l + at, r + at, n, clock);
    }
}

void TapeColour::run(float* l, float* r, int n, const machines::PlayClock& clock) {
    if (fadeLeft_ <= 0) {
        voice_[cur_].process(l, r, n, clock);
        return;
    }
    // Both stages hear the block; the new one's share rises in a straight line.
    std::memcpy(oldL_, l, size_t(n) * sizeof(float));
    std::memcpy(oldR_, r, size_t(n) * sizeof(float));
    voice_[1 - cur_].process(oldL_, oldR_, n, clock);
    voice_[cur_].process(l, r, n, clock);
    const int done = kFadeFrames - fadeLeft_;
    const float inv = 1.f / float(kFadeFrames);
    for (int i = 0; i < n; ++i) {
        float w = float(done + i + 1) * inv;
        if (w > 1.f) w = 1.f;
        l[i] = oldL_[i] + (l[i] - oldL_[i]) * w;
        r[i] = oldR_[i] + (r[i] - oldR_[i]) * w;
    }
    fadeLeft_ -= n;
    if (fadeLeft_ <= 0) {
        fadeLeft_ = 0;
        voice_[1 - cur_].kind = MachineKind::Plain;   // gone: it runs no more
        if (hasPending_) {
            hasPending_ = false;
            configure(pending_, true);
        }
    }
}

}  // namespace nr
