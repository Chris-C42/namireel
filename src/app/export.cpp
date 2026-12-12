// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/export.h"

#include <algorithm>
#include <cmath>

#include "audio/machine.h"
#include "model/fs.h"

namespace nr {

TapeExport::TapeExport(const Plan& plan, const TakeStore& takes, const ModuleRegistry& registry)
    : plan_(plan), registry_(registry) {
    passes_.push_back(-1);
    snaps_.push_back(makeSnapshot(plan_.project, takes));
    if (plan_.tracksToo) {
        const uint32_t heard = heardTracks(plan_.project);
        for (int t = 0; t < kTracks; ++t) {
            if (!(heard & (1u << t))) continue;
            passes_.push_back(t);
            snaps_.push_back(makeSnapshot(soloedProject(plan_.project, t), takes));
        }
    }
    // Silence, for ending the tail: well under anything heard, and above the machine's own
    // hiss, which never dies away.
    const MachineSpec* machine = plan_.project.arrangement ? findMachine(plan_.project.arrangement->machine.c_str()) : nullptr;
    quiet_ = std::max(0.0005f, machine ? machine->hissLevel * 6.f : 0.f);
    mix_.resize(size_t(kChunk) * 2);
    pcm_.resize(size_t(kChunk) * 2);
    if (plan_.to <= plan_.from) fail("nothing to export");
}

TapeExport::~TapeExport() {}

void TapeExport::fail(const std::string& why) {
    if (error_.empty()) error_ = why;
    writer_.abandon();
    render_.reset();
    finished_.store(true);
}

bool TapeExport::beginPass() {
    const int track = passes_[pass_];
    std::string path = fs::join(plan_.folder, plan_.name);
    if (track >= 0) path += " track " + std::to_string(track + 1);
    path += ".wav";
    if (!writer_.open(path)) {
        fail("could not write " + path);
        return false;
    }
    render_.reset(new MixPass(snaps_[pass_], registry_, plan_.from));
    snaps_[pass_].reset();   // the pass holds it from here; let it go when the pass is over
    written_ = 0;
    return true;
}

// One chunk of the pass in hand. False when the export is over.
bool TapeExport::chunk() {
    if (!render_ && !beginPass()) return false;
    const bool mix = pass_ == 0;
    const int64_t body = plan_.to - plan_.from;
    // The mix finds out how long the song is; the tracks are made as long as the mix.
    const int64_t known = mix ? (plan_.tail ? -1 : body) : total_;
    const bool inTail = mix && plan_.tail && written_ >= body;
    int64_t n = kChunk;
    if (!inTail) n = std::min(n, (known >= 0 ? known : body) - written_);

    render_->render(mix_.data(), n);
    bool last = known >= 0 && written_ + n >= known;
    if (inTail) {
        float peak = 0.f;
        for (int64_t i = 0; i < n * 2; ++i) peak = std::max(peak, std::fabs(mix_[size_t(i)]));
        last = !(peak >= quiet_) || written_ + n - body >= kMaxTail;
    }
    if (plan_.tail && (last || !mix)) {
        // The very end of the song: down to nothing over its last quarter second. A track's
        // file fades over the same frames as the mix does, wherever its own chunks fall.
        const int64_t end = mix ? written_ + n : total_;
        for (int64_t i = 0; i < n; ++i) {
            const int64_t pos = written_ + i;
            if (pos < end - kChunk) continue;
            const float g = float(end - 1 - pos) / float(kChunk);
            mix_[size_t(i) * 2] *= g;
            mix_[size_t(i) * 2 + 1] *= g;
        }
    }
    floatToPcm16(mix_.data(), n * 2, pcm_.data(), noise_);
    if (!writer_.write(pcm_.data(), n)) {
        fail("could not write " + writer_.path() + ": is the card full?");
        return false;
    }
    written_ += n;

    // How far along: each pass is one share, and the mix's tail counts as the end of its share.
    const double share = mix && plan_.tail ? std::min(1.0, double(written_) / double(body + kChunk))
                                           : double(written_) / double(std::max<int64_t>(known, 1));
    permille_.store(int((double(pass_) + std::min(share, 1.0)) / double(passes_.size()) * 1000.0));

    if (!last) return true;
    if (mix) total_ = written_;
    const std::string path = writer_.path();
    if (!writer_.finish()) {
        fail("could not write " + path);
        return false;
    }
    files_.push_back(path);
    render_.reset();
    if (++pass_ < passes_.size()) return true;
    permille_.store(1000);
    finished_.store(true);
    return false;
}

bool TapeExport::step(int64_t frames) {
    if (finished_.load()) return false;
    for (int64_t done = 0; done < frames; done += kChunk) {
        if (cancel_.load()) {
            writer_.abandon();
            render_.reset();
            finished_.store(true);
            return false;
        }
        if (!chunk()) return false;
    }
    return true;
}

}  // namespace nr
