// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/bt_route.h"

#include <cstdio>

namespace nr {
namespace plat {

namespace {

bool isHex(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f'); }
bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

}  // namespace

std::string parseBtAddress(const std::string& text) {
    size_t a = 0, b = text.size();
    while (a < b && isSpace(text[a])) ++a;
    while (b > a && isSpace(text[b - 1])) --b;
    if (b - a != 17) return "";
    std::string out;
    for (size_t i = 0; i < 17; ++i) {
        const char c = text[a + i];
        if (i % 3 == 2) {
            if (c != ':') return "";
            out += ':';
        } else {
            if (!isHex(c)) return "";
            out += char(c >= 'a' && c <= 'f' ? c - 'a' + 'A' : c);
        }
    }
    if (out == "00:00:00:00:00:00") return "";   // "no device" in the firmware's own files
    return out;
}

std::string readBtAddress(const std::string& path) {
    if (path.empty()) return "";
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return "";
    char buf[64];
    const size_t n = std::fread(buf, 1, sizeof(buf), f);
    std::fclose(f);
    return parseBtAddress(std::string(buf, n));
}

std::string btPcmName(const std::string& address) { return "bluealsa:DEV=" + address + ",PROFILE=a2dp"; }

OutputRouter::Route OutputRouter::want(double now, const std::string& address, Route current) {
    if (address != address_) {
        // Another headset, a first one, or none: what went wrong with the last is forgotten.
        address_ = address;
        since_ = now;
        failures_ = 0;
        // The output that is open belongs to the headset before: leave it first.
        if (current == Bluetooth) return Codec;
    }
    if (address_.empty()) return Codec;
    if (current == Bluetooth) {
        failures_ = 0;   // it plays: what failed before is forgotten
        return Bluetooth;
    }
    if (now - since_ < kSettleSeconds) return Codec;
    if (failures_ > 0 && now < retryAt_) return Codec;
    return Bluetooth;
}

void OutputRouter::failed(double now, double longest) {
    ++failures_;
    double d = kFirstRetry;
    for (int i = 1; i < failures_ && d < longest; ++i) d *= 2.0;
    retryAt_ = now + (d < longest ? d : longest);
}

void OutputRouter::headsetAbsent(double now) { failed(now, kLongestAbsent); }
void OutputRouter::bluetoothFailed(double now) { failed(now, kLongestRetry); }

double OutputRouter::retryIn(double now) const {
    if (address_.empty() || failures_ == 0) return 0.0;
    return retryAt_ > now ? retryAt_ - now : 0.0;
}

}  // namespace plat
}  // namespace nr
