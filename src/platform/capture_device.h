// SPDX-License-Identifier: GPL-3.0-or-later
// The microphone (wave 6): the platform's CaptureDevices (core/capture.h). The playback
// backends are left alone: capture opens a stream of its own, on its own thread, only while the
// app records, and never touches the mixer.
//
//  - ALSA (Linux builds; the default on the Brick Pro): hw:audiocodec,0, the codec playback also
//    uses, at 48 kHz, 16 bit, two channels, falling back to plughw:audiocodec,0 and "default".
//    NR_CAPTURE_DEVICE names another PCM. The Brick Pro's microphone is on MIC1, the left
//    channel; MIC2 is not connected. So the app is given the left channel alone
//    (NR_CAPTURE_CHANNEL=1 picks the right, "mix" the two).
//  - SDL (the desktop): the system's default recording device, mixed to mono.
#pragma once

#include <memory>
#include <string>

#include "core/capture.h"

namespace nr {
namespace plat {

// What a capture device has heard since it was opened, per channel of the device itself (before
// the channel is picked): for the self-test and the log.
struct CaptureStats {
    int channels = 0;
    long frames = 0;
    float peak[2] = {0.f, 0.f};
    double sumSquares[2] = {0.0, 0.0};
    unsigned overruns = 0;   // times the device's buffer overflowed (the thread was late)
};

class PlatformCapture : public CaptureDevice {
public:
    virtual CaptureStats stats() const = 0;
    // Standing by (wave 7). Opening the capture stream costs the Brick Pro's playback an
    // underrun, heard as a click, every time (NOTES.md, 2026-12-10). A device that can stand by
    // opens its stream once, here, and keeps it running until it is destroyed: what it hears is
    // thrown away until open() asks for it, and open() and close() no longer touch the sound
    // card at all. Call it once, at start-up, after the playback device has started (the one
    // underrun then falls where nothing is playing). False, with the reason, when the stream
    // will not open or the device cannot stand by: open() then opens it on demand, as before.
    virtual bool standBy(std::string& error) {
        error = "this device does not stand by";
        return false;
    }
    virtual bool standingBy() const { return false; }
};

// The ALSA capture device (Linux builds only; capture_alsa.cpp). `device` empty: the usual chain.
std::unique_ptr<PlatformCapture> makeAlsaCapture(const std::string& device);
// For --self-test-capture (Linux builds only): how finely the sound card says where it is
// between two period interrupts. Opens the capture stream for a twelfth of a second, asks for
// its position four times a millisecond, and says in one line what it saw: whether the
// position is read from the hardware whenever it is asked for (so a thread that wakes by its
// own clock can see room the card has not announced: platform/alsa_audio.cpp) or only moves
// when a period interrupt has been handled. The capture stream only; no sound.
std::string alsaPointerProbe(const std::string& device);
// SDL's default recording device (capture_sdl.cpp).
std::unique_ptr<PlatformCapture> makeSdlCapture();
// The build's choice: ALSA on the device (and with --audio alsa), SDL otherwise.
std::unique_ptr<PlatformCapture> makeCapture(bool alsa);

// For scripted runs, which have no sound device and run in virtual time: a microphone that
// hears a soft hum, a screen frame's worth each time it is told to (capture_script.cpp), so the
// record panel can be shown and what it records heard in the run's WAV. The same every run.
class ScriptCapture : public PlatformCapture {
public:
    virtual void hear(int frames) = 0;   // when open
};
std::unique_ptr<ScriptCapture> makeScriptCapture();

// --self-test-capture: opens the capture device, records one second, prints peak and RMS for
// each channel, and returns 0 when it could record (whatever it heard). No window, no sound out.
int runCaptureSelfTest(bool alsa);

}  // namespace plat
}  // namespace nr
