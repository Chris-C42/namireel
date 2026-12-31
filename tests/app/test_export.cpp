// SPDX-License-Identifier: GPL-3.0-or-later
// Export: the song as a WAV file in <data>/exports, the mix alone or with one file per track.
// The file is there, has the right length, and holds what the tape plays.
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#include "doctest.h"

#include "audio/engine.h"
#include "harness.h"
#include "model/fs.h"

using namespace nr;
using namespace nrtest;

namespace {

const int64_t kBar = 4 * kPPQ;
const int64_t kBarFrames = kBar * 30;   // at 100 BPM
const int64_t kChunk = kSampleRate / 4;  // an export's quarter second
const std::vector<std::string> kTapes = newTapeNames(2);

struct Wav {
    int rate = 0, channels = 0, bits = 0;
    std::vector<int16_t> pcm;   // interleaved
    int64_t frames() const { return int64_t(pcm.size() / 2); }
};

// Reads a 16-bit WAV as this app writes them: a 44-byte header, then the samples.
bool readWav(const std::string& path, Wav* out) {
    std::string bytes;
    if (!fs::readFile(path, &bytes) || bytes.size() < 44) return false;
    auto u16 = [&bytes](size_t at) { return int((unsigned char)bytes[at]) | int((unsigned char)bytes[at + 1]) << 8; };
    auto u32 = [&u16](size_t at) { return uint32_t(u16(at)) | uint32_t(u16(at + 2)) << 16; };
    if (bytes.compare(0, 4, "RIFF") != 0 || bytes.compare(8, 4, "WAVE") != 0 || bytes.compare(36, 4, "data") != 0) return false;
    out->channels = u16(22);
    out->rate = int(u32(24));
    out->bits = u16(34);
    const size_t dataBytes = u32(40);
    if (dataBytes != bytes.size() - 44 || u32(4) != bytes.size() - 8) return false;
    out->pcm.resize(dataBytes / 2);
    for (size_t i = 0; i < out->pcm.size(); ++i) out->pcm[i] = int16_t(u16(44 + i * 2));
    return true;
}

TakeId addTone(Driver& d, int track, int64_t startFrame, int64_t frames, double hz, double level) {
    std::vector<int16_t> pcm(size_t(frames) * 2);
    for (int64_t i = 0; i < frames; ++i) {
        const int16_t v = int16_t(level * 32767.0 * std::sin(6.283185307179586 * hz * double(i) / kSampleRate));
        pcm[size_t(i) * 2] = v;
        pcm[size_t(i) * 2 + 1] = int16_t(-v / 2);
    }
    const TakeId take = d.doc().takes().add(std::move(pcm));
    Region r;
    r.take = take;
    r.start = startFrame;
    r.length = frames;
    REQUIRE(d.doc().commit("region", insertRegion(d.doc().arrangement(), track, r, d.doc())));
    return take;
}

void addNotes(Driver& d, int track, int64_t start, int bars) {
    Clip c;
    c.start = start;
    c.length = int64_t(bars) * kBar;
    for (int i = 0; i < bars * 2; ++i) {
        Note n;
        n.start = i * 1920;
        n.length = 900;
        n.pitch = uint8_t(55 + i * 3);
        c.notes.push_back(n);
    }
    REQUIRE(d.doc().commit("clip", insertClip(d.doc().arrangement(), track, c, d.doc())));
}

// Runs the sheet's export row, mix alone or with the tracks.
void startExport(Driver& d, bool tracksToo) {
    Desk& desk = d.core().desk();
    d.tap(Btn::Menu);
    REQUIRE(desk.sheetOpen());
    const int row = tracksToo ? SystemSheet::kExportTracks : SystemSheet::kExport;
    REQUIRE(d.app().selectSheetRow(SystemSheet::rowLabel(row)));
    REQUIRE(desk.sheet().selected() == row);
    d.down(Btn::A);
    d.frame();
    d.up(Btn::A);
}

// An export stepped in place moves on every frame. One on a thread of its own runs on the
// clock, however busy the machine is (a counted number of frames ran out under load), so it
// is waited for by the clock, a millisecond whenever a frame did not move it on.
void finishExport(Driver& d) {
    const auto giveUp = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    while (d.core().exporting() && std::chrono::steady_clock::now() < giveUp) {
        const float before = d.core().exportProgress();
        d.frame();
        if (d.core().exporting() && d.core().exportProgress() == before)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE_FALSE(d.core().exporting());
}

// What the tape plays for these frames with the loop off: the reference a file is held to.
std::vector<float> played(Driver& d, int64_t from, int64_t to, int solo = -1) {
    Project p = d.doc().project();
    auto arr = std::make_shared<Arrangement>(*p.arrangement);
    arr->loop = false;
    p.arrangement = arr;
    if (solo >= 0) {
        for (int t = 0; t < kTracks; ++t) {
            p.strips[size_t(t)].solo = false;
            p.strips[size_t(t)].mute = t != solo;
        }
    }
    std::vector<float> out;
    renderMix(p, d.doc().takes(), d.core().registry(), from, to, out);
    return out;
}

// The largest difference between a file and the reference, in 16-bit steps.
int worstStep(const Wav& wav, const std::vector<float>& ref, int64_t frames) {
    int worst = 0;
    for (int64_t i = 0; i < frames * 2; ++i) {
        const double want = double(ref[size_t(i)]) * 32768.0;
        worst = std::max(worst, int(std::ceil(std::fabs(want - double(wav.pcm[size_t(i)])))));
    }
    return worst;
}

int peakOf(const Wav& wav, int64_t from, int64_t to) {
    int peak = 0;
    for (int64_t i = from * 2; i < to * 2 && i < int64_t(wav.pcm.size()); ++i) peak = std::max(peak, std::abs(int(wav.pcm[size_t(i)])));
    return peak;
}

}  // namespace

TEST_CASE("export: the mix is a WAV in the exports folder, as long as the song, and it is what the tape plays") {
    TempDir dir;
    Driver d(dir.path);
    Studio& s = d.studio();
    REQUIRE(d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean")));
    addTone(d, 1, 0, 2 * kBarFrames, 330.0, 0.25);
    addTone(d, 2, kBarFrames, 2 * kBarFrames, 495.0, 0.2);
    addNotes(d, 3, 0, 2);   // a synth with no effects: its last note dies away after the clips end
    d.frames(2);
    const int64_t body = 3 * kBarFrames;

    startExport(d, false);
    CHECK(d.core().desk().sheetOpen());   // the sheet stays up (wave 11), and B closes it
    d.tap(Btn::B);
    CHECK_FALSE(d.core().desk().sheetOpen());
    CHECK(d.core().exporting());
    CHECK(s.flash == "exporting " + kTapes[0]);
    // Under way: the strip says how far it has got, and nothing is locked.
    bool sawProgress = false;
    int lastPercent = -1;
    for (int i = 0; i < 2000 && d.core().exporting(); ++i) {
        d.frame();
        if (s.busy.compare(0, 10, "exporting ") == 0) {
            const int percent = std::atoi(s.busy.c_str() + 10);
            CHECK(percent >= lastPercent);
            lastPercent = percent;
            sawProgress = sawProgress || (percent > 0 && percent < 100);
        }
        CHECK_FALSE(s.tapeLocked);
    }
    CHECK(sawProgress);
    REQUIRE_FALSE(d.core().exporting());
    d.frame();
    CHECK(s.busy.empty());
    CHECK(s.flash == "exported " + kTapes[0]);

    const std::string path = fs::join(dir.path, "exports/" + kTapes[0] + ".wav");
    REQUIRE(d.core().exportedFiles().size() == 1);
    CHECK(d.core().exportedFiles()[0] == path);
    Wav wav;
    REQUIRE(readWav(path, &wav));
    CHECK(wav.rate == 48000);
    CHECK(wav.channels == 2);
    CHECK(wav.bits == 16);
    CHECK_FALSE(fs::exists(path + ".tmp"));

    // The song, then its tail in quarter seconds until it is quiet: at least one, and here
    // (no echo, a synth's release) no more than a few seconds.
    REQUIRE(wav.frames() > body);
    CHECK((wav.frames() - body) % kChunk == 0);
    CHECK(wav.frames() <= body + 4 * kSampleRate);
    // It is what the tape plays, to the sample, up to the fade over the last quarter second.
    const std::vector<float> ref = played(d, 0, wav.frames());
    CHECK(worstStep(wav, ref, wav.frames() - kChunk) <= 2);
    CHECK(peakOf(wav, 0, body) > 6000);
    // The end is silence, reached by a fade.
    CHECK(std::abs(int(wav.pcm[wav.pcm.size() - 2])) <= 1);
    CHECK(std::abs(int(wav.pcm[wav.pcm.size() - 1])) <= 1);
    CHECK(peakOf(wav, wav.frames() - kChunk, wav.frames()) < 40);

    // Nothing about the tape changed, and nothing was added to its history.
    CHECK(d.doc().undoDepth() == 4);
    // A second export does not write over the first.
    startExport(d, false);
    finishExport(d);
    CHECK(s.flash == "exported " + kTapes[0] + " 2");
    CHECK(fs::isFile(fs::join(dir.path, "exports/" + kTapes[0] + " 2.wav")));
    Wav again;
    REQUIRE(readWav(fs::join(dir.path, "exports/" + kTapes[0] + " 2.wav"), &again));
    CHECK(again.pcm == wav.pcm);   // and the same song gives the same file
    Wav first;
    REQUIRE(readWav(path, &first));
    CHECK(first.pcm == wav.pcm);
}

TEST_CASE("export: an echo's tail is in the file, and the machine's hiss does not keep it going") {
    TempDir dir;
    Driver d(dir.path);
    // Track 1 of a new tape has the echo in its first effect slot, on the cassette machine.
    REQUIRE(d.doc().arrangement().machine == "nami.pocket");
    REQUIRE(d.doc().project().sounds[0].fx[0].id == "nami.cove");
    addNotes(d, 0, 0, 1);
    d.frames(2);
    startExport(d, false);
    finishExport(d);
    Wav wav;
    REQUIRE(readWav(fs::join(dir.path, "exports/" + kTapes[0] + ".wav"), &wav));
    const int64_t body = kBarFrames;
    CHECK(wav.frames() >= body + 2 * kChunk);              // the echo rings on past the clip
    CHECK(wav.frames() <= body + 10 * kSampleRate);        // and the hiss is not taken for sound
    CHECK(wav.frames() < body + 10 * kSampleRate);
    CHECK(peakOf(wav, body, body + kChunk) > 300);         // repeats, right after the clip ends
    CHECK(std::abs(int(wav.pcm[wav.pcm.size() - 2])) <= 1);
}

TEST_CASE("export: with the tracks, each heard track gets a file of the same length that is the track alone") {
    TempDir dir;
    Driver d(dir.path);
    Studio& s = d.studio();
    REQUIRE(d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean")));
    addTone(d, 1, 0, 2 * kBarFrames, 330.0, 0.25);
    addTone(d, 2, kBarFrames, kBarFrames, 495.0, 0.2);
    addTone(d, 4, 0, kBarFrames, 220.0, 0.2);
    Strip muted = d.doc().project().strips[4];
    muted.mute = true;
    d.doc().setStrip(4, muted);   // muted: not in the mix, and no file of its own
    d.frames(2);

    startExport(d, true);
    finishExport(d);
    CHECK(s.flash == "exported " + kTapes[0] + " and 2 tracks");
    const std::string base = fs::join(dir.path, "exports/" + kTapes[0]);
    REQUIRE(d.core().exportedFiles().size() == 3);
    CHECK(d.core().exportedFiles()[0] == base + ".wav");
    CHECK(d.core().exportedFiles()[1] == base + " track 2.wav");
    CHECK(d.core().exportedFiles()[2] == base + " track 3.wav");
    CHECK_FALSE(fs::exists(base + " track 1.wav"));   // nothing on it
    CHECK_FALSE(fs::exists(base + " track 5.wav"));   // muted

    Wav mix, two, three;
    REQUIRE(readWav(base + ".wav", &mix));
    REQUIRE(readWav(base + " track 2.wav", &two));
    REQUIRE(readWav(base + " track 3.wav", &three));
    const int64_t body = 2 * kBarFrames;
    CHECK(mix.frames() == body + kChunk);   // regions end, and the first quarter second after is silent
    CHECK(two.frames() == mix.frames());
    CHECK(three.frames() == mix.frames());
    CHECK(worstStep(mix, played(d, 0, mix.frames()), body) <= 2);
    CHECK(worstStep(two, played(d, 0, mix.frames(), 1), body) <= 2);
    CHECK(worstStep(three, played(d, 0, mix.frames(), 2), body) <= 2);
    CHECK(peakOf(three, 0, kBarFrames - 100) <= 1);   // track 3 starts a bar in: only the dither before
    CHECK(peakOf(three, kBarFrames + 200, 2 * kBarFrames - 200) > 5000);
    // On the clean machine with a flat master the tracks add up to the mix.
    int worst = 0;
    for (size_t i = 0; i < size_t(body) * 2; ++i)
        worst = std::max(worst, std::abs(int(mix.pcm[i]) - int(two.pcm[i]) - int(three.pcm[i])));
    CHECK(worst <= 4);
}

TEST_CASE("export: with the loop on the file is exactly the loop") {
    TempDir dir;
    Driver d(dir.path);
    REQUIRE(d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean")));
    addTone(d, 1, 0, 6 * kBarFrames, 330.0, 0.25);
    REQUIRE(d.doc().commit("loop", setLoop(d.doc().arrangement(), true, 2 * kBar, 4 * kBar)));
    d.frames(2);
    startExport(d, false);
    finishExport(d);
    Wav wav;
    REQUIRE(readWav(fs::join(dir.path, "exports/" + kTapes[0] + ".wav"), &wav));
    CHECK(wav.frames() == 2 * kBarFrames);
    CHECK(worstStep(wav, played(d, 2 * kBarFrames, 4 * kBarFrames), wav.frames()) <= 2);
    // No fade: it ends in full voice, to go round.
    CHECK(peakOf(wav, wav.frames() - 400, wav.frames()) > 5000);
}

TEST_CASE("export: an empty tape, a second export at once, and leaving half-way") {
    TempDir dir;
    {
        Driver d(dir.path);
        Studio& s = d.studio();
        startExport(d, false);
        CHECK_FALSE(d.core().exporting());
        CHECK(s.flash == "nothing on the tape to export");
        CHECK_FALSE(fs::exists(fs::join(dir.path, "exports/" + kTapes[0] + ".wav")));

        addTone(d, 1, 0, 40 * kBarFrames, 330.0, 0.25);   // over a minute and a half
        d.frames(2);
        d.core().exportTape(true);
        REQUIRE(d.core().exporting());
        d.frames(3);
        d.core().exportTape(false);
        CHECK(s.flash == "still exporting");
        // The tape can be worked on, and another opened, while it runs.
        d.doc().setFocusTrack(5);
        d.core().newTape();
        d.frames(3);
        CHECK(d.core().tapeName() == kTapes[1]);
        CHECK(d.core().exporting());
        CHECK(d.core().exportProgress() > 0.f);
        CHECK(d.core().exportProgress() < 0.5f);
        // Leaving now gives the export up.
    }
    CHECK_FALSE(fs::exists(fs::join(dir.path, "exports/" + kTapes[0] + ".wav")));
    CHECK_FALSE(fs::exists(fs::join(dir.path, "exports/" + kTapes[0] + ".wav.tmp")));
}

TEST_CASE("export: on a thread of its own it writes the file it writes in place, and saves go on meanwhile") {
    std::vector<int16_t> pcm[2];
    for (int mode = 0; mode < 2; ++mode) {
        CAPTURE(mode);
        TempDir dir;
        Driver d(dir.path);
        d.core().setJobMode(mode == 0 ? AppCore::JobMode::InPlace : AppCore::JobMode::Worker);
        REQUIRE(d.doc().commit("clean", setMachine(d.doc().arrangement(), "nami.clean")));
        addTone(d, 1, 0, 8 * kBarFrames, 330.0, 0.25);
        addNotes(d, 3, 0, 4);
        d.frames(2);
        d.core().exportTape(true);
        REQUIRE(d.core().exporting());
        if (mode == 1) {
            // A save does not wait for the export.
            d.doc().setFocusTrack(3);
            d.core().saveSoon();
            const auto giveUp = std::chrono::steady_clock::now() + std::chrono::seconds(60);   // by the clock, as above
            while (d.core().saving() && std::chrono::steady_clock::now() < giveUp) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                d.frame();
            }
            CHECK_FALSE(d.core().saving());
        }
        finishExport(d);
        REQUIRE(d.core().exportedFiles().size() == 3);
        Wav wav;
        REQUIRE(readWav(d.core().exportedFiles()[0], &wav));
        pcm[mode] = wav.pcm;
        Wav track;
        REQUIRE(readWav(d.core().exportedFiles()[2], &track));
        CHECK(track.frames() == wav.frames());
        d.core().setJobMode(AppCore::JobMode::InPlace);
    }
    CHECK(pcm[0].size() > size_t(8 * kBarFrames) * 2);
    CHECK(pcm[0] == pcm[1]);
}
