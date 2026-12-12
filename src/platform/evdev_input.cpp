// SPDX-License-Identifier: GPL-3.0-or-later
// The evdev InputSource (Linux builds only): the Brick Pro's pad read straight from the
// kernel, without SDL's joystick layer. The events are turned into an InputFrame by EvdevPad
// (evdev_pad.cpp); this file opens the device, reads it without blocking once per frame, and
// moves the kernel's event times onto the app's clock.
//
// The device is never grabbed: keymon reads the same pad for Home and the volume keys.
#include "platform/input_source.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <SDL.h>

#include "platform/evdev_pad.h"

// The parser spells out the codes it needs; they must be the kernel's.
static_assert(EV_SYN == nr::plat::evc::kSyn && EV_KEY == nr::plat::evc::kKey && EV_ABS == nr::plat::evc::kAbs &&
                  EV_SW == nr::plat::evc::kSw, "event types");
static_assert(SYN_REPORT == nr::plat::evc::kSynReport && SYN_DROPPED == nr::plat::evc::kSynDropped, "SYN codes");
static_assert(ABS_X == nr::plat::evc::kAbsX && ABS_Y == nr::plat::evc::kAbsY && ABS_Z == nr::plat::evc::kAbsZ &&
                  ABS_RX == nr::plat::evc::kAbsRx && ABS_RY == nr::plat::evc::kAbsRy &&
                  ABS_RZ == nr::plat::evc::kAbsRz && ABS_HAT0X == nr::plat::evc::kAbsHat0X &&
                  ABS_HAT0Y == nr::plat::evc::kAbsHat0Y && ABS_CNT == nr::plat::evc::kAbsCount,
              "ABS codes");
static_assert(BTN_A == nr::plat::evc::kBtnA && BTN_B == nr::plat::evc::kBtnB && BTN_X == nr::plat::evc::kBtnX &&
                  BTN_Y == nr::plat::evc::kBtnY && BTN_TL == nr::plat::evc::kBtnTL &&
                  BTN_TR == nr::plat::evc::kBtnTR && BTN_TL2 == nr::plat::evc::kBtnTL2 &&
                  BTN_TR2 == nr::plat::evc::kBtnTR2 && BTN_SELECT == nr::plat::evc::kBtnSelect &&
                  BTN_START == nr::plat::evc::kBtnStart && BTN_MODE == nr::plat::evc::kBtnMode &&
                  BTN_THUMBL == nr::plat::evc::kBtnThumbL && BTN_THUMBR == nr::plat::evc::kBtnThumbR,
              "BTN codes");
static_assert(KEY_F1 == nr::plat::evc::kKeyF1 && KEY_F2 == nr::plat::evc::kKeyF2 &&
                  KEY_VOLUMEDOWN == nr::plat::evc::kKeyVolumeDown && KEY_VOLUMEUP == nr::plat::evc::kKeyVolumeUp &&
                  KEY_HOMEPAGE == nr::plat::evc::kKeyHomepage && KEY_CNT == nr::plat::evc::kKeyCount,
              "KEY codes");
static_assert(SW_TABLET_MODE == nr::plat::evc::kSwTabletMode, "SW code");

namespace nr {
namespace plat {

namespace {

const double kRetrySeconds = 2.0;      // how often to look for a pad that is not there
const double kQuitHoldSeconds = 1.0;   // Select + Start held this long leaves the app

double clockSeconds(clockid_t id) {
    timespec ts;
    clock_gettime(id, &ts);
    return double(ts.tv_sec) + double(ts.tv_nsec) * 1e-9;
}

bool testBit(const unsigned char* bits, int n) { return (bits[n / 8] & (1u << (n % 8))) != 0; }

std::string deviceName(int fd) {
    char name[256] = "";
    if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) < 0) return std::string();
    name[sizeof(name) - 1] = '\0';
    return name;
}

double eventSeconds(const input_event& e) {
#ifdef input_event_sec
    return double(e.input_event_sec) + double(e.input_event_usec) * 1e-6;
#else
    return double(e.time.tv_sec) + double(e.time.tv_usec) * 1e-6;
#endif
}

class EvdevInput : public InputSource {
public:
    explicit EvdevInput(const EvdevSettings& s) : settings_(s), pad_(s.sliderPlayValue) {}

    ~EvdevInput() override {
        if (pad_.dropCount() > 0)
            std::printf("namireel: input: the kernel dropped pad events %ld times (each resynced)\n", pad_.dropCount());
        closeDevice();
    }

    void poll(double now, float dt, InputFrame& frame) override {
        pad_.beginFrame();
        drainSdl();

        if (fd_ < 0 && now >= nextTry_) {
            nextTry_ = now + kRetrySeconds;
            openDevice();
        }
        if (fd_ >= 0) readEvents(now);

        const uint32_t combo = bit(Btn::Select) | bit(Btn::Start);
        if ((pad_.held() & combo) == combo) {
            if (comboSince_ < 0.0) comboSince_ = now;
            else if (now - comboSince_ >= kQuitHoldSeconds && !quit_) {
                std::printf("namireel: input: Select + Start held, leaving\n");
                quit_ = true;
            }
        } else {
            comboSince_ = -1.0;
        }

        frame = InputFrame();
        frame.time = now;
        frame.dt = dt;
        pad_.fill(frame);
        lastNow_ = now;
    }

    bool quitRequested() const override { return quit_; }

private:
    // SDL keeps its own event queue (window and quit events, SIGTERM). Drain it; only a quit
    // request matters here. SDL's joystick subsystem is never started, so the pad is not
    // read twice.
    void drainSdl() {
        SDL_PumpEvents();
        SDL_Event ev;
        while (SDL_PollEvent(&ev))
            if (ev.type == SDL_QUIT) quit_ = true;
    }

    int openPath(const std::string& path, bool report) {
        const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0 && report)
            std::fprintf(stderr, "namireel: input: cannot open %s: %s\n", path.c_str(), std::strerror(errno));
        return fd;
    }

    void openDevice() {
        std::string path = settings_.devicePath, name, seen;
        int fd = -1;
        if (!path.empty()) {
            fd = openPath(path, !reportedMissing_);
            if (fd >= 0) name = deviceName(fd);
        } else if (DIR* dir = opendir("/dev/input")) {
            // Lowest event number first, so the choice is the same on every run.
            int best = -1;
            while (dirent* de = readdir(dir)) {
                int n = -1;
                if (std::sscanf(de->d_name, "event%d", &n) != 1 || n < 0) continue;
                const std::string p = std::string("/dev/input/") + de->d_name;
                const int f = openPath(p, false);
                if (f < 0) continue;
                const std::string nm = deviceName(f);
                ::close(f);
                if (seen.size() < 400) seen += (seen.empty() ? "" : ", ") + std::string(de->d_name) + " \"" + nm + "\"";
                if (nm == settings_.deviceName && (best < 0 || n < best)) best = n;
            }
            closedir(dir);
            if (best >= 0) {
                char p[64];
                std::snprintf(p, sizeof(p), "/dev/input/event%d", best);
                path = p;
                fd = openPath(path, true);
                name = settings_.deviceName;
            }
        }
        if (fd < 0) {
            if (!reportedMissing_) {
                if (settings_.devicePath.empty())
                    std::fprintf(stderr, "namireel: input: no evdev device named \"%s\" (found: %s); looking again every %.0f s\n",
                                 settings_.deviceName.c_str(), seen.empty() ? "none readable" : seen.c_str(),
                                 kRetrySeconds);
                else
                    std::fprintf(stderr, "namireel: input: looking again for %s every %.0f s\n", path.c_str(), kRetrySeconds);
                std::fflush(stderr);
                reportedMissing_ = true;
            }
            return;
        }
        fd_ = fd;
        path_ = path;
        reportedMissing_ = false;

        // Event times on the monotonic clock if the kernel allows it (3.4 and later).
        int clk = CLOCK_MONOTONIC;
        clock_ = ioctl(fd_, EVIOCSCLOCKID, &clk) == 0 ? CLOCK_MONOTONIC : CLOCK_REALTIME;

        EvdevSnapshot s;
        readSnapshot(s, true);
        pad_.start(s);

        char slider[96];
        if (s.slider < 0)
            std::snprintf(slider, sizeof(slider), "no slider");
        else
            std::snprintf(slider, sizeof(slider), "slider %d = %s (PLAY is %d)", s.slider,
                          pad_.play() ? "PLAY" : "EDIT", settings_.sliderPlayValue);
        std::printf("namireel: input: evdev %s \"%s\": %s, %s, event times on the %s clock; "
                    "Select + Start held 1 s leaves\n",
                    path_.c_str(), name.c_str(), ranges_.c_str(), slider,
                    clock_ == CLOCK_MONOTONIC ? "monotonic" : "wall");
        std::fflush(stdout);
    }

    static std::string rangeText(const input_absinfo& ai) {
        char b[48];
        std::snprintf(b, sizeof(b), "%d..%d", int(ai.minimum), int(ai.maximum));
        return b;
    }

    // The whole state, from the driver. With `ranges` it also hands the axis ranges to the pad.
    void readSnapshot(EvdevSnapshot& s, bool ranges) {
        s = EvdevSnapshot();
        s.haveKeys = ioctl(fd_, EVIOCGKEY(sizeof(s.keys)), s.keys) >= 0;
        if (!s.haveKeys) std::memset(s.keys, 0, sizeof(s.keys));

        static const int kAxes[] = {ABS_X, ABS_Y, ABS_Z, ABS_RX, ABS_RY, ABS_RZ, ABS_HAT0X, ABS_HAT0Y};
        static const char* const kAxisNames[] = {"X", "Y", "Z", "RX", "RY", "RZ", "HAT0X", "HAT0Y"};
        if (ranges) ranges_ = "axes";
        for (size_t i = 0; i < sizeof(kAxes) / sizeof(kAxes[0]); ++i) {
            input_absinfo ai;
            std::memset(&ai, 0, sizeof(ai));
            if (ioctl(fd_, EVIOCGABS(kAxes[i]), &ai) != 0) continue;
            s.setAbs(kAxes[i], ai.value);
            if (!ranges) continue;
            pad_.setAxisRange(kAxes[i], ai.minimum, ai.maximum);
            ranges_ += std::string(ranges_ == "axes" ? " " : ", ") + kAxisNames[i] + " " + rangeText(ai);
        }
        if (ranges && ranges_ == "axes") ranges_ = "no axes";

        // The slider, if the device has one.
        unsigned char caps[SW_MAX / 8 + 1];
        unsigned char state[SW_MAX / 8 + 1];
        std::memset(caps, 0, sizeof(caps));
        std::memset(state, 0, sizeof(state));
        if (ioctl(fd_, EVIOCGBIT(EV_SW, sizeof(caps)), caps) >= 0 && testBit(caps, SW_TABLET_MODE) &&
            ioctl(fd_, EVIOCGSW(sizeof(state)), state) >= 0)
            s.slider = testBit(state, SW_TABLET_MODE) ? 1 : 0;
    }

    void readEvents(double now) {
        // The kernel's clock and the app's (SDL's) clock tick at the same rate; read both now
        // and the difference moves an event time from one to the other.
        const double offset = now - clockSeconds(clock_);
        input_event buf[64];
        RawInputEvent raw[64];
        for (;;) {
            const ssize_t n = ::read(fd_, buf, sizeof(buf));
            if (n < 0) {
                if (errno == EINTR) continue;
                if (errno != EAGAIN && errno != EWOULDBLOCK) lost(now, errno);
                return;
            }
            const int count = int(size_t(n) / sizeof(input_event));
            for (int i = 0; i < count; ++i) {
                double t = eventSeconds(buf[i]) + offset;
                if (t > now) t = now;
                if (t < lastNow_) t = lastNow_;   // queued before the last frame: it lands at its start
                raw[i].time = t;
                raw[i].type = buf[i].type;
                raw[i].code = buf[i].code;
                raw[i].value = buf[i].value;
            }
            pad_.feed(raw, count);
            if (pad_.needsResync()) {
                EvdevSnapshot s;
                readSnapshot(s, false);
                pad_.resync(s, now);
            }
            if (size_t(n) < sizeof(buf)) return;   // drained
        }
    }

    void lost(double now, int err) {
        std::fprintf(stderr, "namireel: input: lost %s (%s); looking for it again\n", path_.c_str(), std::strerror(err));
        std::fflush(stderr);
        pad_.releaseAll(now);
        closeDevice();
        nextTry_ = now + kRetrySeconds;
    }

    void closeDevice() {
        if (fd_ >= 0) ::close(fd_);
        fd_ = -1;
    }

    EvdevSettings settings_;
    EvdevPad pad_;
    int fd_ = -1;
    std::string path_;
    std::string ranges_;   // for the log
    clockid_t clock_ = CLOCK_MONOTONIC;
    double nextTry_ = 0.0;
    bool reportedMissing_ = false;
    double lastNow_ = 0.0;
    double comboSince_ = -1.0;
    bool quit_ = false;
};

}  // namespace

std::unique_ptr<InputSource> makeEvdevInput(const EvdevSettings& settings) {
    return std::unique_ptr<InputSource>(new EvdevInput(settings));
}

}  // namespace plat
}  // namespace nr
