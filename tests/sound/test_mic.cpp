// SPDX-License-Identifier: GPL-3.0-or-later
// Recording from the microphone (wave 6): the capture ring between a device thread and the UI
// thread, and the record panel in SOUND with a fake device: the meter, a recording normalised
// and named on the keyboard, written to <data>/samples, and put on the sampler it was made for;
// "no microphone"; the 30-second limit.
#include <atomic>
#include <cmath>
#include <string>
#include <thread>
#include <vector>

#include "doctest.h"

#include "app/mic_input.h"
#include "app/storage.h"
#include "core/capture.h"
#include "dr_wav.h"
#include "engines/inst/drift.h"
#include "engines/inst/sample_library.h"
#include "harness.h"
#include "model/fs.h"
#include "ui/rooms/desk.h"
#include "ui/sound/kit_ui.h"

using namespace nr;
using namespace nrtest;

namespace {

// A microphone that hears a sine, as much as the test hands it.
class FakeMic : public CaptureDevice {
public:
    bool present = true;
    int opens = 0, closes = 0;
    float level = 0.03f;   // -30 dBFS: someone humming a little way off
    bool open(std::string& error) override {
        if (!present) {
            error = "no such device";
            return false;
        }
        ++opens;
        isOpen_ = true;
        return true;
    }
    void close() override {
        if (isOpen_) ++closes;
        isOpen_ = false;
    }
    bool isOpen() const override { return isOpen_; }
    uint32_t read(float* out, uint32_t count) override { return ring_.read(out, count); }
    uint32_t dropped() const override { return ring_.dropped(); }
    std::string describe() const override { return "fake"; }
    // The device hears `frames` more frames.
    void hear(int frames) {
        std::vector<float> x((size_t)frames);
        for (int i = 0; i < frames; ++i, ++t_) x[(size_t)i] = level * float(std::sin(6.283185307179586 * 220.0 * double(t_) / 48000.0));
        ring_.write(x.data(), (uint32_t)frames);
    }

private:
    CaptureRing ring_{1u << 17};
    bool isOpen_ = false;
    long t_ = 0;
};

// Frames of the app, the fake microphone hearing a frame's worth each.
void framesHearing(Driver& d, FakeMic& mic, int n) {
    for (int i = 0; i < n; ++i) {
        if (mic.isOpen()) mic.hear(800);
        d.frame();
    }
}

PageModel& soundPages(Driver& d) { return *d.core().desk().roomAt(RoomId::Sound).model(); }

void toDrift(Driver& d) {
    d.down(Btn::Select);
    d.frame();
    d.tap(Btn::Up);
    d.tap(Btn::Up);
    d.up(Btn::Select);
    d.frame();
    REQUIRE(d.doc().project().sounds[0].instrument.id == "nami.drift");
}

}  // namespace

TEST_CASE("capture ring: what one thread writes the other reads, in order, across the wrap; overflow is counted") {
    CaptureRing ring(1024);
    CHECK(ring.capacity() == 1024);
    std::vector<float> in(700), out(1024);
    for (int round = 0; round < 10; ++round) {
        for (int i = 0; i < 700; ++i) in[(size_t)i] = float(round * 700 + i);
        CHECK(ring.write(in.data(), 700) == 700);
        CHECK(ring.read(out.data(), 1024) == 700);
        for (int i = 0; i < 700; ++i) CHECK(out[(size_t)i] == float(round * 700 + i));
    }
    // Full: what does not fit is dropped and counted; nothing already there is spoilt.
    std::vector<float> lots(1500, 1.f);
    CHECK(ring.write(lots.data(), 1500) == 1024);
    CHECK(ring.dropped() == 476);
    CHECK(ring.read(out.data(), 1024) == 1024);
    ring.drain();
    CHECK(ring.available() == 0);

    // A source on its own thread, as a device's is: a counting signal arrives whole and in order.
    CaptureRing shared(4096);
    std::atomic<bool> done{false};
    const int total = 200000;
    std::thread source([&] {
        std::vector<float> chunk(97);
        int next = 0;
        while (next < total) {
            const int n = total - next < 97 ? total - next : 97;
            for (int i = 0; i < n; ++i) chunk[(size_t)i] = float(next + i);
            uint32_t put = 0;
            while (put < (uint32_t)n) {
                const uint32_t room = shared.capacity() - shared.available();
                const uint32_t k = std::min<uint32_t>((uint32_t)n - put, room);
                if (k > 0) put += shared.write(chunk.data() + put, k);
                else std::this_thread::yield();
            }
            next += n;
        }
        done.store(true);
    });
    int expect = 0;
    bool inOrder = true;
    std::vector<float> got(512);
    while (expect < total) {
        const uint32_t n = shared.read(got.data(), 512);
        for (uint32_t i = 0; i < n; ++i) inOrder = inOrder && got[i] == float(expect++);
        if (n == 0) std::this_thread::yield();
    }
    source.join();
    CHECK(inOrder);
    CHECK(expect == total);
    CHECK(shared.dropped() == 0);
}

TEST_CASE("mic: on the sample list's record row, A opens the panel; a recording is normalised, named, kept, and played") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    FakeMic mic;
    d.core().setCapture(&mic);
    toDrift(d);
    Studio& s = d.studio();
    PageModel& pages = soundPages(d);
    const int count = sampleLibrary().count();
    // The sample cell to its last row: "record".
    REQUIRE(pages.step(s, 0, 0, 0, count + 5));
    CHECK(pages.text(s, 0, 0, 0) == "record");
    d.frame();
    d.tap(Btn::A);   // the panel
    CHECK(mic.opens == 1);
    CHECK(d.core().micState() == 1);
    framesHearing(d, mic, 20);
    CHECK(d.core().micLevel() > 0.02f);   // the meter moves before anything is recorded
    CHECK(d.core().micLevel() < 0.04f);

    d.tap(Btn::A);   // record
    CHECK(d.core().micState() == 2);
    framesHearing(d, mic, 60);   // a second
    CHECK(d.core().micSeconds() == doctest::Approx(1.0).epsilon(0.05));
    d.tap(Btn::A);   // stop: the take waits to be trimmed (wave 7)
    CHECK(d.core().micState() == 4);
    CHECK_FALSE(d.core().makingSample());
    d.tap(Btn::R1);   // keep: the keyboard names it
    REQUIRE(d.core().makingSample());
    const std::string offered = d.core().offeredSampleName();
    REQUIRE_FALSE(offered.empty());
    framesHearing(d, mic, 2);
    d.tap(Btn::R1);   // done
    framesHearing(d, mic, 2);
    CHECK_FALSE(d.core().makingSample());
    CHECK(mic.closes == 1);   // the panel closed with it
    CHECK(d.core().micState() == 0);

    // The file: mono, 48 kHz, about a second, its peak at -1 dBFS.
    const std::string path = fs::join(fs::join(dir.path, "samples"), offered + ".wav");
    REQUIRE(fs::isFile(path));
    unsigned ch = 0, rate = 0;
    drwav_uint64 frames = 0;
    int16_t* pcm = drwav_open_file_and_read_pcm_frames_s16(path.c_str(), &ch, &rate, &frames, nullptr);
    REQUIRE(pcm);
    CHECK(ch == 1);
    CHECK(rate == 48000);
    CHECK(double(frames) == doctest::Approx(48000.0).epsilon(0.05));
    int peak = 0;
    for (drwav_uint64 i = 0; i < frames; ++i) peak = std::max(peak, std::abs(int(pcm[i])));
    drwav_free(pcm, nullptr);
    CHECK(double(peak) / 32767.0 == doctest::Approx(0.891).epsilon(0.02));

    // On Drift at once, by name; one undo step.
    const int at = sampleLibrary().find(offered);
    REQUIRE(at >= 0);
    CHECK(d.doc().project().sounds[0].instrument.sample == offered);
    CHECK(kitui::driftSample(d.doc().project().sounds[0].instrument) == at);
    CHECK(std::string(d.doc().undoLabel()) == "recording");
}

TEST_CASE("mic: no microphone says so; B closes the panel; a recording stops by itself at 30 seconds") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    FakeMic mic;
    mic.present = false;
    d.core().setCapture(&mic);
    toDrift(d);
    Studio& s = d.studio();
    PageModel& pages = soundPages(d);
    REQUIRE(pages.step(s, 0, 0, 0, sampleLibrary().count() + 5));
    d.frame();
    d.tap(Btn::A);
    CHECK(s.flash == "no microphone");
    CHECK(d.core().micState() == 0);
    d.core().setCapture(nullptr);
    d.tap(Btn::A);
    CHECK(s.flash == "no microphone");

    mic.present = true;
    d.core().setCapture(&mic);
    d.tap(Btn::A);
    REQUIRE(d.core().micState() == 1);
    d.tap(Btn::B);   // close
    CHECK(d.core().micState() == 0);
    CHECK_FALSE(mic.isOpen());

    d.tap(Btn::A);
    d.tap(Btn::A);   // record
    REQUIRE(d.core().micState() == 2);
    framesHearing(d, mic, 60 * 31);
    CHECK(d.core().micState() == 4);   // stopped by itself: the take waits
    CHECK(d.core().micSeconds() == doctest::Approx(30.0));
    d.tap(Btn::L1);   // let it go, back to the panel
    CHECK_FALSE(d.core().makingSample());
    CHECK(d.core().micState() == 1);

    // A whisper (-50 dBFS) is raised by +36 dB at most, not to full level: a quiet room stays quiet.
    mic.level = 0.00316f;
    framesHearing(d, mic, 20);   // listening: the DC follower settles on the quieter room
    d.tap(Btn::A);
    framesHearing(d, mic, 30);
    d.tap(Btn::A);
    REQUIRE(d.core().micState() == 4);
    d.tap(Btn::R1);
    REQUIRE(d.core().makingSample());
    framesHearing(d, mic, 2);
    d.tap(Btn::R1);
    framesHearing(d, mic, 2);
    CHECK(d.core().micState() == 0);   // kept: the panel closed
    const std::shared_ptr<const SampleData> last = sampleLibrary().at(sampleLibrary().count() - 1);
    REQUIRE(last.get() != nullptr);
    float peak = 0.f;
    for (float x : last->frames) peak = std::max(peak, std::fabs(x));
    CHECK(peak == doctest::Approx(0.00316f * AppCore::kMaxMicGain).epsilon(0.03));
}

// ---- wave 7: the microphone's controls ----

namespace {

// Opens the record panel from Drift's sample list on track 1.
void openPanel(Driver& d, FakeMic& mic) {
    d.core().setCapture(&mic);
    if (d.doc().project().sounds[0].instrument.id != "nami.drift") toDrift(d);
    PageModel& pages = soundPages(d);
    REQUIRE(pages.step(d.studio(), 0, 0, 0, sampleLibrary().count() + 5));
    d.frame();
    d.tap(Btn::A);
    REQUIRE(d.core().micState() == 1);
}

// A square wave of +-`level`, so the DC follower leaves it whole and every sample is at the peak.
std::vector<float> square(int n, float level) {
    std::vector<float> x((size_t)n);
    for (int i = 0; i < n; ++i) x[(size_t)i] = (i & 1) ? -level : level;
    return x;
}

}  // namespace

TEST_CASE("mic input: waiting for sound starts at the threshold, with the tenth of a second before it") {
    MicInput m;
    m.reset();
    m.setGainDb(0.f);
    m.setThresholdDb(-20.f);   // 0.1
    REQUIRE(m.arm());
    CHECK(m.state() == MicInput::State::Armed);
    const std::vector<float> quiet = square(20000, 0.001f), loud = square(2400, 0.5f);
    m.feed(quiet.data(), (int)quiet.size());
    CHECK(m.state() == MicInput::State::Armed);
    CHECK(m.frames() == 0);
    m.feed(loud.data(), (int)loud.size());
    CHECK(m.state() == MicInput::State::Recording);
    std::vector<float> take, peaks;
    m.stop(&take, &peaks);
    CHECK(m.state() == MicInput::State::Listening);
    const int pre = int(MicInput::kPreRollSeconds * 48000.f);
    REQUIRE((int)take.size() == pre + 2400);
    for (int i = 0; i < pre; ++i) REQUIRE(std::fabs(take[(size_t)i]) < 0.002f);
    CHECK(std::fabs(take[(size_t)pre]) > 0.45f);   // the first sample past the threshold, whole
    CHECK((int)peaks.size() == (pre + 2400 + MicInput::kPeakFrames - 1) / MicInput::kPeakFrames);
    CHECK(peaks[0] < 0.002f);
    CHECK(peaks.back() > 0.45f);

    // Armed for less than the pre-roll: as much as was heard.
    m.reset();
    m.setThresholdDb(-20.f);
    REQUIRE(m.arm());
    m.feed(quiet.data(), 1000);
    m.feed(loud.data(), 10);
    m.stop(&take, &peaks);
    CHECK(take.size() == 1010);

    // record() while waiting starts at once, the pre-roll in front.
    m.reset();
    REQUIRE(m.arm());
    m.feed(quiet.data(), 300);
    REQUIRE(m.record());
    CHECK(m.frames() == 300);
}

TEST_CASE("mic input: the gain comes before the meter and the threshold, and clips at full scale") {
    MicInput m;
    m.reset();
    m.setGainDb(20.f);   // x10
    const std::vector<float> x = square(4800, 0.01f);
    m.feed(x.data(), (int)x.size());
    m.tick();
    CHECK(m.level() == doctest::Approx(0.1f).epsilon(0.02));
    CHECK(m.rawLevel() == doctest::Approx(0.01f).epsilon(0.02));
    CHECK_FALSE(m.clipping());
    // Loud enough to clip: the meter says so for a second, and so does the take.
    REQUIRE(m.record());
    const std::vector<float> hot = square(480, 0.2f);
    m.feed(hot.data(), (int)hot.size());
    m.tick();
    CHECK(m.clipping());
    CHECK(m.clippedTake());
    CHECK(m.level() == doctest::Approx(1.f));
    for (int i = 0; i < MicInput::kClipHoldFrames; ++i) m.tick();
    CHECK_FALSE(m.clipping());
    std::vector<float> take;
    m.stop(&take, nullptr);
    float peak = 0.f;
    for (float v : take) peak = std::max(peak, std::fabs(v));
    CHECK(peak == 1.f);
}

TEST_CASE("mic take: normalised to -1 dBFS or kept as heard, trimmed, and faded where it was cut") {
    std::vector<float> take(48000, 0.f);
    for (size_t i = 0; i < take.size(); ++i) take[i] = 0.1f * float(std::sin(0.03 * double(i)));
    std::vector<int16_t> pcm;
    // Whole and normalised: the peak at -1 dBFS; the take's own ends are not faded.
    float gain = takeToPcm(take, 0, 48000, true, AppCore::kMaxMicGain, pcm);
    REQUIRE(pcm.size() == 48000);
    int peak = 0;
    for (int16_t v : pcm) peak = std::max(peak, std::abs(int(v)));
    CHECK(double(peak) / 32767.0 == doctest::Approx(0.891).epsilon(0.01));
    CHECK(gain == doctest::Approx(8.91f).epsilon(0.01));
    // Kept as heard.
    CHECK(takeToPcm(take, 0, 48000, false, AppCore::kMaxMicGain, pcm) == 1.f);
    peak = 0;
    for (int16_t v : pcm) peak = std::max(peak, std::abs(int(v)));
    CHECK(double(peak) / 32767.0 == doctest::Approx(0.1).epsilon(0.01));
    // Trimmed: its length, and a fade from silence at both cut ends.
    takeToPcm(take, 4800, 24000, false, AppCore::kMaxMicGain, pcm);
    REQUIRE(pcm.size() == 19200);
    CHECK(pcm.front() == 0);
    CHECK(pcm.back() == 0);
    CHECK(std::abs(int(pcm[48])) < std::abs(int(std::lround(take[4848] * 32767.f))) + 1);
    // The cap: a whisper is raised by +36 dB at most.
    std::vector<float> whisper(4800);
    for (size_t i = 0; i < whisper.size(); ++i) whisper[i] = 0.001f * float(std::sin(0.03 * double(i)));
    CHECK(takeToPcm(whisper, 0, 4800, true, AppCore::kMaxMicGain, pcm) == AppCore::kMaxMicGain);
    // Silence keeps nothing.
    std::vector<float> none(4800, 0.f);
    CHECK(takeToPcm(none, 0, 4800, true, AppCore::kMaxMicGain, pcm) == 0.f);
    CHECK(pcm.empty());
}

TEST_CASE("mic: the panel's cells set gain, threshold, start, and normalise, kept in state.json") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    FakeMic mic;
    openPanel(d, mic);
    Studio& s = d.studio();
    PageModel& cells = *d.core().desk().current().model();
    const int page = d.core().desk().current().page;
    CHECK(cells.cell(s, page, 0, 0).name == std::string("gain"));
    CHECK(cells.cell(s, page, 0, 1).name == std::string("threshold"));
    CHECK(cells.cell(s, page, 0, 2).name == std::string("start"));
    CHECK(cells.cell(s, page, 0, 3).name == std::string("normalise"));
    CHECK(cells.text(s, page, 0, 0) == "0 db");
    CHECK(cells.text(s, page, 0, 2) == "at once");
    // The D-pad steps the last-touched cell: touch blue with Y, then +10 dB and +2.
    d.tap(Btn::Y);
    d.tap(Btn::Up);
    d.tap(Btn::Right);
    d.tap(Btn::Right);
    CHECK(s.prefs.micGainDb == doctest::Approx(12.f));
    CHECK(cells.text(s, page, 0, 0) == "+12 db");
    // The sticks: the right stick's up/down is orange (normalise), left/right white (start).
    d.stick(true, 1.f, 0.f);
    d.frames(3);
    d.stick(true, 0.f, 0.f);
    d.frame();
    CHECK(s.prefs.micOnSound);
    CHECK(cells.text(s, page, 0, 2) == "on sound");
    d.stick(true, 0.f, -1.f);
    d.frames(3);
    d.stick(true, 0.f, 0.f);
    d.frame();
    CHECK_FALSE(s.prefs.micNormalise);
    // Select + a colour resets it.
    d.chord(Btn::Select, Btn::Y);
    CHECK(s.prefs.micGainDb == 0.f);
    s.prefs.micGainDb = 6.f;
    s.prefs.micThresholdDb = -42.f;

    // They are the player's: state.json keeps them, and an older file leaves the defaults.
    PlayerState st;
    st.prefs = s.prefs;
    const PlayerState back = stateFromJson(stateToJson(st));
    CHECK(back.prefs.micGainDb == 6.f);
    CHECK(back.prefs.micThresholdDb == -42.f);
    CHECK(back.prefs.micOnSound);
    CHECK_FALSE(back.prefs.micNormalise);
    const PlayerState old = stateFromJson("{\n  \"noteLayout\": \"clockwise\"\n}\n");
    CHECK(old.prefs.micGainDb == 0.f);
    CHECK(old.prefs.micThresholdDb == -30.f);
    CHECK_FALSE(old.prefs.micOnSound);
    CHECK(old.prefs.micNormalise);
    d.tap(Btn::B);   // close
    CHECK(d.core().micState() == 0);
}

TEST_CASE("mic: start on sound waits in the panel, then records from just before the sound") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    FakeMic mic;
    openPanel(d, mic);
    Studio& s = d.studio();
    s.prefs.micOnSound = true;
    s.prefs.micThresholdDb = -30.f;
    mic.level = 0.001f;   // -60 dBFS: the room
    framesHearing(d, mic, 10);
    d.tap(Btn::A);
    CHECK(d.core().micState() == 3);   // waiting
    framesHearing(d, mic, 60);
    CHECK(d.core().micState() == 3);
    CHECK(d.core().micSeconds() == 0.0);
    mic.level = 0.1f;     // -20 dBFS: someone speaks
    framesHearing(d, mic, 1);
    CHECK(d.core().micState() == 2);
    framesHearing(d, mic, 29);
    d.tap(Btn::A);        // stop
    REQUIRE(d.core().micState() == 4);
    StudioHost::MicTakeView v;
    REQUIRE(d.core().micTake(&v));
    // A tenth of a second of the room, then the voice.
    const int pre = int(MicInput::kPreRollSeconds * 48000.f) / MicInput::kPeakFrames;
    REQUIRE(v.peakCount > pre + 2);
    for (int i = 0; i < pre - 1; ++i) CHECK(v.peaks[i] < 0.002f);
    CHECK(v.peaks[pre + 1] > 0.09f);
    CHECK(v.frames == doctest::Approx(4800 + 30 * 800).epsilon(0.02));
    // B while waiting stops waiting.
    d.tap(Btn::L1);   // let the take go
    REQUIRE(d.core().micState() == 1);
    mic.level = 0.001f;
    d.tap(Btn::A);
    REQUIRE(d.core().micState() == 3);
    d.tap(Btn::B);
    CHECK(d.core().micState() == 1);
}

TEST_CASE("mic: the take is trimmed with in and out, heard as it will be kept, and kept that way") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    FakeMic mic;
    openPanel(d, mic);
    Studio& s = d.studio();
    mic.level = 0.001f;
    framesHearing(d, mic, 10);
    d.tap(Btn::A);
    framesHearing(d, mic, 30);   // half a second of the room
    mic.level = 0.1f;
    framesHearing(d, mic, 30);   // half a second of voice
    d.tap(Btn::A);
    REQUIRE(d.core().micState() == 4);
    StudioHost::MicTakeView v;
    REQUIRE(d.core().micTake(&v));
    CHECK(v.from == 0);
    CHECK(v.to == v.frames);
    // The cells: blue is "in", white "out"; the D-pad steps them 10 ms, up 100 ms.
    PageModel& cells = *d.core().desk().current().model();
    const int page = d.core().desk().current().page;
    CHECK(cells.cell(s, page, 0, 0).name == std::string("in"));
    CHECK(cells.cell(s, page, 0, 2).name == std::string("out"));
    d.tap(Btn::Y);
    for (int i = 0; i < 4; ++i) d.tap(Btn::Up);   // in: 400 ms
    REQUIRE(d.core().micTake(&v));
    CHECK(v.from == 4 * 4800);
    CHECK(cells.text(s, page, 0, 0) == "0.40 s");
    REQUIRE(cells.step(s, page, 0, 2, -10));      // out: 100 ms earlier
    REQUIRE(d.core().micTake(&v));
    const int64_t from = v.from, to = v.to;
    CHECK(to == v.frames - 4800);
    // Normalised: it will be raised to -1 dBFS.
    CHECK(20.f * std::log10(v.gain) == doctest::Approx(20.f * std::log10(0.891f / 0.1f)).epsilon(0.03));

    // A hears it as it will be kept, through the engine; again, it stops.
    const int64_t heard = d.heardFrames();
    d.tap(Btn::A);
    CHECK(d.core().auditioning() == StudioHost::kAuditionTake);
    framesHearing(d, mic, 20);
    CHECK(peakAbs(d.audio(), heard, d.heardFrames()) > 0.3);
    d.tap(Btn::A);
    CHECK(d.core().auditioning() == -1);

    // R1 keeps it: the keyboard; R1 again, under the name offered.
    d.tap(Btn::R1);
    REQUIRE(d.core().makingSample());
    const std::string name = d.core().offeredSampleName();
    // L1 on the keyboard goes back to the take, whole.
    d.tap(Btn::L1);
    CHECK_FALSE(d.core().makingSample());
    REQUIRE(d.core().micState() == 4);
    d.tap(Btn::R1);
    REQUIRE(d.core().makingSample());
    d.tap(Btn::R1);
    framesHearing(d, mic, 2);
    CHECK(d.core().micState() == 0);
    const std::string path = fs::join(fs::join(dir.path, "samples"), name + ".wav");
    unsigned ch = 0, rate = 0;
    drwav_uint64 frames = 0;
    int16_t* pcm = drwav_open_file_and_read_pcm_frames_s16(path.c_str(), &ch, &rate, &frames, nullptr);
    REQUIRE(pcm);
    CHECK(int64_t(frames) == to - from);
    CHECK(pcm[0] == 0);   // faded in where it was cut
    int peak = 0;
    for (drwav_uint64 i = 0; i < frames; ++i) peak = std::max(peak, std::abs(int(pcm[i])));
    drwav_free(pcm, nullptr);
    CHECK(double(peak) / 32767.0 == doctest::Approx(0.891).epsilon(0.02));
}

TEST_CASE("mic: with normalise off a take is kept as heard, the gain in it") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    FakeMic mic;
    openPanel(d, mic);
    Studio& s = d.studio();
    s.prefs.micNormalise = false;
    s.prefs.micGainDb = 12.f;   // x3.98
    mic.level = 0.02f;
    framesHearing(d, mic, 10);
    CHECK(d.core().micLevel() == doctest::Approx(0.02f * 3.98f).epsilon(0.05));
    CHECK(d.core().micInputLevel() == doctest::Approx(0.02f).epsilon(0.05));
    d.tap(Btn::A);
    framesHearing(d, mic, 30);
    d.tap(Btn::A);
    REQUIRE(d.core().micState() == 4);
    StudioHost::MicTakeView v;
    REQUIRE(d.core().micTake(&v));
    CHECK(v.gain == 1.f);
    CHECK_FALSE(v.clipped);
    d.tap(Btn::R1);
    const std::string name = d.core().offeredSampleName();
    d.tap(Btn::R1);
    const int at = sampleLibrary().find(name);
    REQUIRE(at >= 0);
    float peak = 0.f;
    for (float x : sampleLibrary().raw(at)->frames) peak = std::max(peak, std::fabs(x));
    CHECK(peak == doctest::Approx(0.02f * 3.98f).epsilon(0.05));

    // Too much gain clips: the meter says so, and so does the take.
    openPanel(d, mic);
    s.prefs.micGainDb = 36.f;
    mic.level = 0.1f;
    framesHearing(d, mic, 4);
    CHECK(d.core().micClipping());
    d.tap(Btn::A);
    framesHearing(d, mic, 10);
    d.tap(Btn::A);
    REQUIRE(d.core().micTake(&v));
    CHECK(v.clipped);
}

TEST_CASE("mic: keeping a recording writes and reads it on the worker; the library takes it a frame later") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    FakeMic mic;
    openPanel(d, mic);
    d.core().setJobMode(AppCore::JobMode::Worker);
    mic.level = 0.05f;
    d.tap(Btn::A);
    framesHearing(d, mic, 60);
    d.tap(Btn::A);
    d.tap(Btn::R1);
    REQUIRE(d.core().makingSample());
    const std::string name = d.core().offeredSampleName();
    const int count = sampleLibrary().count();
    // The keyboard's done: the frame hands the take to the worker and goes on.
    d.down(Btn::R1);
    d.frame();
    CHECK_FALSE(d.core().makingSample());
    CHECK(sampleLibrary().find(name) < 0);   // only once the work has landed (Jobs::poll)
    CHECK(sampleLibrary().count() == count);
    d.up(Btn::R1);
    for (int i = 0; i < 600 && d.core().working(); ++i) d.frame();
    d.frame();
    const int at = sampleLibrary().find(name);
    REQUIRE(at >= 0);
    CHECK(fs::isFile(sampleLibrary().info(at).file));
    CHECK(sampleLibrary().info(at).fileSize > 0);
    CHECK(kitui::driftSample(d.doc().project().sounds[0].instrument) == at);
    d.core().setJobMode(AppCore::JobMode::Auto);
}
TEST_CASE("mic: drawing the panel costs a handful of calls and little heap") {
    TempDir dir;
    Driver d(dir.path, true, NR_ASSET_DIR);
    FakeMic mic;
    openPanel(d, mic);
    StatCanvas stat;
    auto measure = [&](const char* what) {
        d.target = &stat;
        long calls = 0, allocs = 0;
        for (int i = 0; i < 10; ++i) {
            stat.reset();
            mic.hear(800);
            d.frame();
            calls += stat.total.leanCalls + stat.total.texts;
            allocs += d.drawAllocs;
        }
        d.target = &d.canvas;
        std::printf("[drawcost] %-30s draw calls %5.0f  allocs %4.1f\n", what, double(calls) / 10.0, double(allocs) / 10.0);
        CHECK(calls / 10 < 220);
        CHECK(allocs / 10 < 12);
    };
    measure("record panel, listening");
    d.tap(Btn::A);
    measure("record panel, recording");
    framesHearing(d, mic, 30);
    d.tap(Btn::A);
    REQUIRE(d.core().micState() == 4);
    measure("record panel, the take");
    d.tap(Btn::A);
    measure("record panel, hearing the take");
}