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
// The same build gives the same files. These three kits come to about 1.4 MB.
//
// Wave 11 adds three more ("signal box", "tar barrel", "wreck bell"), whose pads are made of one or
// two layers each, from any of the engines (kLayered below): the chip engine, Shingle's dusty
// drums through the drive effect, and the FM engine's struck metal over soft drums. Their tails
// are cut at 50 dB down or 0.7 s, to keep what travels over Wi-Fi small. To make only these, so
// the first three are left as they are: nr_make_kits assets/samples layered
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

// ---- the kits made of layers (wave 11) ----

struct Set {
    const char* param;
    float value;
};

// One engine playing one note.
struct Layer {
    const char* module = nullptr;    // nullptr: no layer
    int note = 60;
    float gain = 1.f;
    float seconds = 0.05f;           // how long the key is held
    std::vector<Set> set;            // what differs from the engine's defaults
};

struct LayeredPad {
    const char* name;
    std::vector<Layer> layers;
};

struct LayeredKit {
    const char* folder;
    const char* machine;
    std::vector<Set> drive;          // Breaker over the print, or empty for none
    std::vector<LayeredPad> pads;    // sixteen
};

// Arcade: a wave, a slide in semitones / 48 from where each note starts, its time, and the decay.
// The waves: 0 pulse 12, 1 pulse 25, 2 square, 3 triangle, 4 saw, 5 noise, 6 metal.
Layer chip(int wave, int note, float slide, float time, float decay, float gain = 1.f, float raw = 0.75f) {
    Layer l;
    l.module = "nami.arcade";
    l.note = note;
    l.gain = gain;
    l.seconds = 0.9f;                // held: the decay ends it
    l.set = {{"wave", float(wave) / 6.f}, {"slide", 0.5f + slide * 0.5f}, {"time", time}, {"raw", raw},
             {"attack", 0.f},             {"decay", decay},               {"sustain", 0.f}, {"release", 0.2f}};
    return l;
}

// Shingle: one of its characters, one pad.
Layer drum(int character, int pad, float tune, float decay, float gain = 1.f, float tone = 0.5f, float punch = 0.5f) {
    Layer l;
    l.module = "nami.shingle";
    l.note = Shingle::kFirstNote + pad;
    l.gain = gain;
    l.seconds = 0.1f;
    l.set = {{"kit", float(character) / 3.f}, {"tune", tune}, {"decay", decay}, {"tone", tone}, {"punch", punch}, {"spread", 0.f}};
    return l;
}

// Beacon: algorithm (0 pair, 1 twin, 2 stack, 3 bass, 4 keys, 5 bell, 6 glass, 7 organ), ratio (its place in the
// list), how hard it is struck, how fast that fades, and the decay.
Layer metal(int algorithm, int ratio, int note, float strike, float fade, float decay, float gain = 1.f,
            float feedback = 0.f, float fine = 0.5f) {
    Layer l;
    l.module = "nami.beacon";
    l.note = note;
    l.gain = gain;
    l.seconds = 0.9f;
    l.set = {{"algorithm", float(algorithm) / 7.f}, {"ratio", float(ratio) / 15.f}, {"depth", 0.15f}, {"strike", strike},
             {"fade", fade}, {"feedback", feedback}, {"fine", fine}, {"taper", 0.f}, {"attack", 0.f}, {"decay", decay},
             {"sustain", 0.f}, {"release", 0.2f}};
    return l;
}

// The order is Shingle's, so a beat moves between kits; folders sort after "pier head", so a kit
// cell that is stepped by hand finds the older kits where they were.
std::vector<LayeredKit> layeredKits() {
    return {
        // Everything on the chip: falling triangles, noise, and beeps, through the 12-bit sampler.
        {"signal box", "nami.twelve", {},
         {{"kick", {chip(3, 31, 0.62f, 0.42f, 0.6f)}},
          {"snare", {chip(5, 84, 0.f, 0.f, 0.44f), chip(3, 52, 0.4f, 0.3f, 0.34f, 0.7f)}},
          {"closed hat", {chip(5, 108, 0.f, 0.f, 0.2f, 0.45f)}},
          {"open hat", {chip(5, 106, 0.f, 0.f, 0.5f, 0.42f)}},
          {"clap", {chip(5, 77, 0.12f, 0.3f, 0.4f, 1.1f)}},
          {"low tom", {chip(3, 41, 0.4f, 0.5f, 0.52f, 0.9f)}},
          {"high tom", {chip(3, 50, 0.4f, 0.48f, 0.48f, 0.9f)}},
          {"rim", {chip(2, 79, 0.25f, 0.1f, 0.18f, 0.5f)}},
          {"kick 2", {chip(2, 28, 0.8f, 0.38f, 0.52f, 1.f, 1.f)}},
          {"snare 2", {chip(6, 86, 0.3f, 0.35f, 0.42f, 0.8f)}},
          {"cowbell", {chip(1, 79, 0.f, 0.f, 0.42f, 0.4f), chip(1, 86, 0.f, 0.f, 0.36f, 0.3f)}},
          {"shaker", {chip(5, 100, 0.f, 0.f, 0.27f, 0.35f)}},
          {"zap", {chip(0, 48, 0.9f, 0.55f, 0.5f, 0.5f)}},
          {"blip", {chip(2, 96, 0.f, 0.f, 0.24f, 0.4f)}},
          {"coin", {chip(1, 83, -0.1f, 0.42f, 0.5f, 0.45f)}},
          {"crash", {chip(5, 94, 0.15f, 0.7f, 0.66f, 0.55f)}}}},
        // Dusty drums driven hard, on the cassette.
        {"tar barrel", "nami.pocket",
         {{"kind", 1.f / 3.f}, {"drive", 0.42f}, {"tone", 0.45f}, {"cabinet", 0.35f}, {"mix", 0.75f}, {"tight", 0.1f},
          {"size", 0.7f}, {"bias", 0.3f}},
         {{"kick", {drum(3, 0, 0.42f, 0.42f, 1.f, 0.4f, 0.8f)}},
          {"snare", {drum(3, 1, 0.44f, 0.46f, 0.9f, 0.55f, 0.7f), drum(1, 4, 0.4f, 0.35f, 0.35f)}},
          {"closed hat", {drum(3, 2, 0.45f, 0.42f, 1.7f, 0.4f)}},
          {"open hat", {drum(3, 3, 0.45f, 0.42f, 1.3f, 0.4f)}},
          {"clap", {drum(3, 4, 0.42f, 0.46f, 0.8f)}},
          {"low tom", {drum(3, 5, 0.4f, 0.42f, 0.9f)}},
          {"high tom", {drum(3, 6, 0.42f, 0.42f, 0.9f)}},
          {"rim", {drum(1, 7, 0.38f, 0.5f, 1.1f)}},
          {"kick 2", {drum(2, 0, 0.36f, 0.5f, 1.f, 0.3f, 0.6f)}},
          {"snare 2", {drum(1, 9, 0.36f, 0.55f, 1.6f)}},
          {"cowbell", {drum(3, 10, 0.4f, 0.42f, 1.1f)}},
          {"shaker", {drum(3, 11, 0.4f, 0.58f, 1.9f)}},
          {"conga", {drum(3, 12, 0.38f, 0.46f, 0.8f)}},
          {"clave", {drum(1, 13, 0.36f, 0.5f, 1.1f)}},
          {"tambourine", {drum(3, 14, 0.42f, 0.5f, 1.5f)}},
          {"cymbal", {drum(3, 15, 0.4f, 0.4f, 1.3f)}}}},
        // Struck metal and glass over soft drums, on the magneto-optical disc.
        {"wreck bell", "nami.disc", {},
         {{"kick", {drum(0, 0, 0.44f, 0.46f, 1.f, 0.3f, 0.35f), metal(0, 1, 36, 0.35f, 0.2f, 0.42f, 0.4f)}},
          {"snare", {metal(2, 7, 55, 0.8f, 0.3f, 0.42f, 1.1f, 0.9f), drum(0, 1, 0.5f, 0.35f, 0.35f)}},
          {"closed hat", {metal(2, 15, 88, 0.9f, 0.2f, 0.22f, 0.45f, 0.95f, 0.7f)}},
          {"open hat", {metal(2, 15, 86, 0.9f, 0.5f, 0.48f, 0.42f, 0.95f, 0.7f)}},
          {"tin", {metal(5, 7, 74, 0.7f, 0.28f, 0.44f, 0.7f, 0.3f)}},
          {"low bowl", {metal(5, 5, 48, 0.45f, 0.45f, 0.62f, 0.8f)}},
          {"high bowl", {metal(5, 5, 60, 0.45f, 0.42f, 0.58f, 0.75f)}},
          {"tick", {metal(0, 13, 84, 0.7f, 0.1f, 0.2f, 0.6f)}},
          {"hull", {metal(0, 2, 29, 0.6f, 0.4f, 0.55f, 1.f, 0.2f), drum(0, 8, 0.4f, 0.3f, 0.4f)}},
          {"plate", {metal(1, 7, 50, 0.85f, 0.4f, 0.5f, 0.6f, 0.4f)}},
          {"bell", {metal(5, 7, 72, 0.55f, 0.5f, 0.66f, 0.6f)}},
          {"chain", {metal(2, 14, 79, 0.8f, 0.24f, 0.3f, 0.4f, 0.8f, 0.8f)}},
          {"glass", {metal(6, 11, 79, 0.4f, 0.3f, 0.52f, 0.55f)}},
          {"wood", {metal(0, 3, 67, 0.5f, 0.12f, 0.27f, 0.7f)}},
          {"spoon", {metal(4, 15, 84, 0.7f, 0.25f, 0.42f, 0.5f)}},
          {"gong", {metal(1, 2, 43, 0.7f, 0.62f, 0.72f, 0.65f, 0.3f, 0.6f)}}}},
    };
}

constexpr float kLayeredFloorDb = -50.f;
constexpr size_t kLayeredMaxFrames = 33600;        // 0.7 s

// A layer played on its own and printed through the machine, as the kits above are. Empty when it
// names a module or a parameter that is not there.
std::vector<float> renderLayer(const ModuleRegistry& reg, const char* machine, const Layer& layer) {
    const ModuleInfo* info = reg.find(layer.module);
    if (!info) return {};
    Project p;
    auto a = std::make_shared<Arrangement>();
    for (auto& t : a->tracks) t = std::make_shared<TrackLane>();
    a->bpm = kBpm;
    a->machine = machine;
    ModuleState& ms = p.sounds[0].instrument;
    ms.id = info->id;
    defaultParams(*info, ms.params.data());
    for (const Set& s : layer.set) {
        bool found = false;
        for (int i = 0; i < kParamsPerModule; ++i) {
            const ParamInfo* pi = paramAt(*info, i);
            if (!pi || std::string(pi->id) != s.param) continue;
            ms.params[(size_t)i] = s.value;
            found = true;
        }
        if (!found) {
            std::fprintf(stderr, "%s has no %s\n", layer.module, s.param);
            return {};
        }
    }
    auto lane = std::make_shared<TrackLane>();
    auto c = std::make_shared<Clip>();
    c->id = 1;
    c->length = kRangeTicks;
    Note n;
    n.length = int32_t(layer.seconds * float(kBpm / 60.0) * float(kPPQ));
    n.pitch = uint8_t(layer.note);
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
    for (size_t i = 0; i + 1 < pcm.size(); i += 2) mono.push_back(layer.gain * 0.5f * (float(pcm[i]) + float(pcm[i + 1])) / 32768.f);
    return mono;
}

// Breaker over a hit, in place.
bool driven(const ModuleRegistry& reg, const std::vector<Set>& set, std::vector<float>& x) {
    std::unique_ptr<Effect> fx(reg.makeEffect("nami.breaker"));
    if (!fx) return false;
    fx->prepare(kSampleRate);
    float params[kParamsPerModule] = {};
    defaultParams(fx->info(), params);
    for (const Set& s : set)
        for (int i = 0; i < kParamsPerModule; ++i)
            if (paramAt(fx->info(), i) && std::string(paramAt(fx->info(), i)->id) == s.param) params[i] = s.value;
    for (int i = 0; i < kParamsPerModule; ++i)
        if (paramAt(fx->info(), i)) fx->setParam(i, params[i]);
    fx->reset();
    HostClock clock;
    x.resize(x.size() / kBlock * kBlock);
    for (size_t at = 0; at < x.size(); at += kBlock) {
        float l[kBlock], r[kBlock];
        for (int i = 0; i < kBlock; ++i) l[i] = r[i] = x[at + size_t(i)];
        fx->process(l, r, kBlock, clock);
        for (int i = 0; i < kBlock; ++i) x[at + size_t(i)] = 0.5f * (l[i] + r[i]);
    }
    return true;
}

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

// Cuts each hit's tail where it falls below `floorDb` against the kit's peak or at `maxFrames`, scales
// the kit to its peak, and writes the pads. Adds the bytes written to `total`.
bool writeKit(const std::string& dir, const char* folderName, const std::vector<std::vector<float>>& hits,
              const std::vector<std::string>& names, float floorDb, size_t maxFrames, size_t* total) {
    float peak = 0.f;
    for (const std::vector<float>& x : hits)
        for (float v : x) peak = std::fmax(peak, std::fabs(v));
    if (!(peak > 0.f)) return false;
    const float gain = kPeak / peak;
    const float floor = peak * std::pow(10.f, floorDb / 20.f);
    const std::string folder = dir + "/" + folderName;
    mkdir(folder.c_str(), 0755);
    for (size_t pad = 0; pad < hits.size(); ++pad) {
        const std::vector<float>& x = hits[pad];
        size_t end = x.size();
        while (end > 0 && std::fabs(x[end - 1]) < floor) --end;
        end = end + kFadeFrames < x.size() ? end + kFadeFrames : x.size();
        if (end < 64) end = x.size() < 64 ? x.size() : 64;
        const int fadeLen = end > maxFrames ? kCapFadeFrames : kFadeFrames;
        if (end > maxFrames) end = maxFrames;
        std::vector<int16_t> pcm(end);
        for (size_t i = 0; i < end; ++i) {
            const size_t fromEnd = end - i;
            const float fade = fromEnd <= (size_t)fadeLen ? float(fromEnd) / float(fadeLen) : 1.f;
            float v = x[i] * gain * fade * 32767.f;
            v = v > 32767.f ? 32767.f : (v < -32768.f ? -32768.f : v);
            pcm[i] = int16_t(std::lround(v));
        }
        char file[256];
        std::snprintf(file, sizeof file, "%s/%02d-%s.wav", folder.c_str(), int(pad) + 1, names[pad].c_str());
        if (!writeSampleFile(file, pcm.data(), (int64_t)pcm.size(), 1, kSampleRate)) {
            std::fprintf(stderr, "cannot write %s\n", file);
            return false;
        }
        *total += 44 + pcm.size() * 2;
        std::printf("%-12s %02d %-12s %.3f s\n", folderName, int(pad) + 1, names[pad].c_str(), double(end) / kSampleRate);
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "assets/samples";
    const bool onlyLayered = argc > 2 && std::string(argv[2]) == "layered";
    ModuleRegistry reg;
    registerBuiltinModules(reg);
    size_t total = 0;
    for (const KitSpec& k : kKits) {
        if (onlyLayered) break;
        if (!findMachine(k.machine)) {
            std::fprintf(stderr, "no machine %s\n", k.machine);
            return 1;
        }
        std::vector<std::vector<float>> hits;
        std::vector<std::string> names;
        for (int pad = 0; pad < 16; ++pad) {
            hits.push_back(renderHit(reg, k, pad));
            const char* name = Shingle::moduleInfo().padName(pad, nullptr);
            names.push_back(name ? name : "pad");
        }
        if (!writeKit(dir, k.folder, hits, names, kFloorDb, kMaxFrames, &total)) return 1;
    }
    for (const LayeredKit& k : layeredKits()) {
        if (!findMachine(k.machine) || k.pads.size() != 16) return 1;
        std::vector<std::vector<float>> hits;
        std::vector<std::string> names;
        for (const LayeredPad& pad : k.pads) {
            std::vector<float> sum;
            for (const Layer& layer : pad.layers) {
                const std::vector<float> x = renderLayer(reg, k.machine, layer);
                if (x.empty()) return 1;
                if (sum.size() < x.size()) sum.resize(x.size(), 0.f);
                for (size_t i = 0; i < x.size(); ++i) sum[i] += x[i];
            }
            if (!k.drive.empty() && !driven(reg, k.drive, sum)) return 1;
            hits.push_back(sum);
            names.push_back(pad.name);
        }
        if (!writeKit(dir, k.folder, hits, names, kLayeredFloorDb, kLayeredMaxFrames, &total)) return 1;
    }
    std::printf("all kits: %.2f MB\n", double(total) / (1024.0 * 1024.0));
    return 0;
}
