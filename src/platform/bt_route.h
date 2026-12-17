// SPDX-License-Identifier: GPL-3.0-or-later
// Where the sound goes on the handheld: its own codec (the speaker and wired headphones), or a
// Bluetooth headset.
//
// The stock firmware names a headset in a small file (/tmp/btdev_addr holds its address) and
// its own programs then play through the "bluealsa" PCM instead of the codec. The file names
// the headset last connected: it stays when the headset is switched off (seen on firmware
// 1.1.2), so whether the headset is there now has to be asked of bluealsa itself. This is the
// reading of that file and the rule for when to try and when to change over, with nothing of
// ALSA in it, so that it can be tested anywhere. The ALSA backend (alsa_audio.cpp) asks it
// about once a second, does the asking of bluealsa, and does the changing.
#pragma once

#include <string>

namespace nr {
namespace plat {

// The address in a marker file's text ("12:34:56:ab:cd:ef\n"), in capitals. "" when the text
// is not exactly one Bluetooth address: nothing else ever reaches a PCM's name.
std::string parseBtAddress(const std::string& text);

// The address the marker file holds now; "" when there is no file, or no address in it.
std::string readBtAddress(const std::string& path);

// The ALSA PCM that plays to that headset.
std::string btPcmName(const std::string& address);

class OutputRouter {
public:
    enum Route { Codec = 0, Bluetooth = 1 };

    static constexpr double kSettleSeconds = 1.0;   // a headset must have been named this long
    static constexpr double kFirstRetry = 1.5;      // after a try that failed: wait this long, then
    static constexpr double kLongestRetry = 30.0;   // twice as long each time, up to this
    static constexpr double kLongestAbsent = 5.0;   // ... or this, when the headset just was not there

    // Which output the sound should be on, given where it is (`current`) and what the marker
    // holds (`address`, "" for no headset). `now` is seconds on any steady clock. Bluetooth is
    // answered only once the headset has been named for kSettleSeconds, and not while a try
    // that failed is being waited out. Answered while the sound is on the codec, it means:
    // look whether the headset is there, and if it is, open it.
    Route want(double now, const std::string& address, Route current);

    // The headset named is not connected now. Looking again costs nothing that can be heard,
    // so the waits stay short.
    void headsetAbsent(double now);
    // The headset's output could not be opened, or broke while playing. Trying again can cost
    // the sound a gap, so the waits grow long.
    void bluetoothFailed(double now);

    // The headset the last want() was about ("" for none).
    const std::string& address() const { return address_; }
    // Seconds until the next try, for the log; 0 when none is being waited out.
    double retryIn(double now) const;

private:
    std::string address_;
    double since_ = 0.0;       // when address_ was first seen
    int failures_ = 0;         // tries in a row that failed for address_
    double retryAt_ = 0.0;     // when the next may be made
    void failed(double now, double longest);
};

}  // namespace plat
}  // namespace nr
