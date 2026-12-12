// SPDX-License-Identifier: GPL-3.0-or-later
// A machine's own live playback stage, run on the master after the compressor and before the
// tape hiss and the click (DESIGN.md section 5). It holds what a machine does to everything it
// plays, so that clips played live and the takes printed from them go through it alike and
// sit together: the dictaphone's narrow band, the worn deck's soft highs and dropouts, the
// video recorder's buzz, the sampler's converter, the disc's decoder. The two first machines
// have none, and then it does nothing at all.
//
// A change of machine crossfades from the old stage to the new one over kFadeBlocks blocks,
// both running meanwhile, so switching machines on a playing tape does not click. A change
// that comes while a fade is still under way waits for it to finish.
//
// The machine's character amount (MachineSpec::character) sets the stage's own depths. A change
// of amount alone crossfades the same way, from the stage as it was to a copy of it, every
// state included, retuned to the new amount. At an amount of 0 there is no stage at all.
#pragma once

#include "audio/machine.h"
#include "audio/machines/video.h"

namespace nr {

class TapeColour {
public:
    // Also resets. With `glide` the old machine's stage fades out under the new one's.
    void configure(const MachineSpec& spec, bool glide);
    void reset(uint32_t seed);   // the random parts (dropouts, noise, tracking) start over from the seed
    void clear();                // every filter's state to zero
    // One engine block, in place. rate: the tape's signed rate, 0 when it stands still.
    // runFrom, runTo: how much the tape is playing at the block's start and end, 0..1.
    void process(float* left, float* right, int frames, float rate, float runFrom, float runTo);
    bool active() const { return voice_[cur_].kind != MachineKind::Plain || fadeLeft_ > 0; }

    static constexpr int kFadeBlocks = 16;   // 21 ms

    // One machine's stage.
    struct Voice {
        MachineKind kind = MachineKind::Plain;
        float character = 1.f;
        float trim = 1.f;   // MachineSpec::playTrim, after the stage
        machines::WornPlay worn;
        machines::MemoPlay memo;
        machines::VideoPlay video;
        machines::TwelvePlay twelve;
        machines::DiscPlay disc;

        void configure(const MachineSpec& spec);
        void setCharacter(const MachineSpec& spec);   // the same kind, another amount; states kept
        void reset(uint32_t seed);
        void clear();
        void process(float* left, float* right, int frames, const machines::PlayClock& clock);
    };
    const Voice& voice() const { return voice_[cur_]; }

private:
    static MachineKind kindOf(const MachineSpec& spec);   // Plain at a character of 0
    void run(float* left, float* right, int frames, const machines::PlayClock& clock);

    static constexpr int kFadeFrames = kFadeBlocks * kBlock;

    Voice voice_[2];
    int cur_ = 0;          // the voice now in charge; during a fade the other one is leaving
    int fadeLeft_ = 0;     // frames of the fade still to go
    MachineSpec pending_ = MachineSpec();   // a change that came during a fade
    bool hasPending_ = false;
    float oldL_[kBlock], oldR_[kBlock];
};

}  // namespace nr
