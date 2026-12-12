// SPDX-License-Identifier: GPL-3.0-or-later
// Makes the sample kits NamiReel ships (wave 6): Shingle's sixteen drums, each kit one of its
// characters printed through one of the tape machines, written as folders of 16-bit mono WAV
// files that Flotsam loads as kits (assets/samples/<kit>/NN-name.wav).
//
// Every hit is rendered by the app's own engine: a clip with the one hit on a Shingle track,
// printed (audio/engine.h, printRange) through the machine's record stage, which is how a print
// gets the machine's colour. Then it is folded to mono, its tail cut where it has fallen 60 dB
// below the kit's loudest hit (with a 5 ms fade) or at one second (with a 20 ms fade), and the
// whole kit scaled so that hit peaks at -1 dBFS, keeping Shingle's balance between the drums.
// The same build gives the same files. All three kits come to about 1.4 MB.
//
//   wsl-build.sh build nr_make_kits
//   ~/work/<tree>/build/linux/bin/nr_make_kits assets/samples
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include <sys/stat.h>

#include "audio/engine.h"
#include "engines/inst/sample_library.h"
#include "engines/inst/shingle.h"
#include "engines/registry.h"
#include "model/edit.h"
#include "model/project.h"

using namespace nr;

namespace {

struct KitSpec {
    const char* folder;    // the kit's name, as the folder
    int character;         // Shingle's kit selector: 0 clean, 1 boxy, 2 electro, 3 dusty
    const char* machine;   // the machine it is printed through
    float tune;            // Shingle's tune, normalised
    float decay;           // Shingle's decay, normalised
};

// Folders sort by name; the first is the kit a new Flotsam starts with.
const KitSpec kKits[] = {
    {"dry dock", 0, "nami.pocket", 0.5f, 0.45f},    // the clean kit on the cassette
    {"net loft", 1, "nami.worn", 0.46f, 0.5f},      // the boxy kit on the tired reel-to-reel
    {"pier head", 2, "nami.twelve", 0.54f, 0.4f},   // the electro kit through the 12-bit sampler
};

constexpr double kBpm = 120.0;
constexpr int64_t kRangeTicks = 3 * kPPQ;          // 1.5 s at 120 BPM: the longest a hit may ring
constexpr float kFloorDb = -60.f;                  // the tail is cut below this, against the kit's peak
constexpr int kFadeFrames = 240;                   // 5 ms
constexpr size_t kMaxFrames = 48000;               // a hit is one second at most (the long kick, the cymbal)...
constexpr int kCapFadeFrames = 960;                // ...faded over 20 ms where that cuts it
constexpr float kPeak = 0.891f;                    // -1 dBFS

std::vector<float> renderHit(const ModuleRegistry& reg, const KitSpec& k, int pad) {
    Project p;
    auto a = std::make_shared<Arrangement>();
    for (auto& t : a->tracks) t = std::make_shared<TrackLane>();
    a->bpm = kBpm;
    a->machine = k.machine;
    ModuleState& ms = p.sounds[0].instrument;
    ms.id = Shingle::moduleInfo().id;
    defaultParams(Shingle::moduleInfo(), ms.params.data());
    ms.params[Shingle::kKit] = float(k.character) / 3.f;
    ms.params[Shingle::kTune] = k.tune;
    ms.params[Shingle::kDecay] = k.decay;
    ms.params[Shingle::kSpread] = 0.f;   // every drum in the centre: the pad pans it
    auto lane = std::make_shared<TrackLane>();
    auto c = std::make_shared<Clip>();
    c->id = 1;
    c->start = 0;
    c->length = kRangeTicks;
    c->drum = true;
    Note n;
    n.start = 0;
    n.length = kPPQ / 4;
    n.pitch = uint8_t(Shingle::kFirstNote + pad);
    n.velocity = 112;
    c->notes.push_back(n);
    lane->clips.push_back(c);
    a->tracks[0] = lane;
    p.arrangement = a;
    TakeStore takes, out;
    const TakeId id = printRange(p, takes, reg, 0, 0, kRangeTicks, out);
    std::vector<float> mono;
    if (!id) return mono;
    const std::vector<int16_t>& pcm = out.get(id)->pcm;
    mono.resize(pcm.size() / 2);
    for (size_t i = 0; i < mono.size(); ++i) mono[i] = 0.5f * (float(pcm[2 * i]) + float(pcm[2 * i + 1])) / 32768.f;
    return mono;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "assets/samples";
    ModuleRegistry reg;
    registerBuiltinModules(reg);
    size_t total = 0;
    for (const KitSpec& k : kKits) {
        if (!findMachine(k.machine)) {
            std::fprintf(stderr, "no machine %s\n", k.machine);
            return 1;
        }
        std::vector<std::vector<float>> hits;
        float peak = 0.f;
        for (int pad = 0; pad < 16; ++pad) {
            hits.push_back(renderHit(reg, k, pad));
            for (float x : hits.back()) peak = std::fmax(peak, std::fabs(x));
        }
        if (!(peak > 0.f)) return 1;
        const float gain = kPeak / peak;
        const float floor = peak * std::pow(10.f, kFloorDb / 20.f);
        const std::string folder = dir + "/" + k.folder;
        mkdir(folder.c_str(), 0755);
        for (int pad = 0; pad < 16; ++pad) {
            std::vector<float>& x = hits[(size_t)pad];
            size_t end = x.size();
            while (end > 0 && std::fabs(x[end - 1]) < floor) --end;
            end = end + kFadeFrames < x.size() ? end + kFadeFrames : x.size();
            if (end < 64) end = x.size() < 64 ? x.size() : 64;
            const int fadeLen = end > kMaxFrames ? kCapFadeFrames : kFadeFrames;
            if (end > kMaxFrames) end = kMaxFrames;
            std::vector<int16_t> pcm(end);
            for (size_t i = 0; i < end; ++i) {
                const size_t fromEnd = end - i;
                const float fade = fromEnd <= (size_t)fadeLen ? float(fromEnd) / float(fadeLen) : 1.f;
                float v = x[i] * gain * fade * 32767.f;
                v = v > 32767.f ? 32767.f : (v < -32768.f ? -32768.f : v);
                pcm[i] = int16_t(std::lround(v));
            }
            const char* name = Shingle::moduleInfo().padName(pad, nullptr);
            char file[160];
            std::snprintf(file, sizeof file, "%s/%02d-%s.wav", folder.c_str(), pad + 1, name ? name : "pad");
            if (!writeSampleFile(file, pcm.data(), (int64_t)pcm.size(), 1, kSampleRate)) {
                std::fprintf(stderr, "cannot write %s\n", file);
                return 1;
            }
            total += 44 + pcm.size() * 2;
            std::printf("%-12s %02d %-12s %.3f s\n", k.folder, pad + 1, name ? name : "", double(end) / kSampleRate);
        }
    }
    std::printf("all kits: %.2f MB\n", double(total) / (1024.0 * 1024.0));
    return 0;
}
