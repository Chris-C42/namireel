// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/rooms/studio.h"

#include <cmath>

namespace nr {

const char* roomName(RoomId room) {
    switch (room) {
    case RoomId::Sound: return "sound";
    case RoomId::Tape: return "tape";
    case RoomId::Mix: return "mix";
    case RoomId::Notes: return "notes";
    }
    return "";
}

double Studio::tapePos() const {
    if (locatePending > 0) return (double)locateFrame;
    return live.tapePos;
}

void Studio::locate(int64_t frame) {
    frame = clamp<int64_t>(frame, 0, kTapeFrames);
    engine.locate(frame);
    locateFrame = frame;
    locatePending = 3;
    dragDirty = false;
}

void Studio::tick() {
    if (dragDirty) {
        // The hand's place is the one shown until the engine has been sent there.
        locatePending = 3;
        if (time - dragSentAt >= kDragLocateSeconds) {
            engine.locate(locateFrame);
            dragSentAt = time;
            dragDirty = false;
        }
    } else if (locatePending > 0) {
        --locatePending;
    }
    // A scrub nobody has fed for a couple of frames has been let go, whatever the reason.
    if (scrubbing && time - scrubAt > 2.5 * (double)dt) endScrub();
}

void Studio::scrub(float speed, int bars) {
    speed = clamp(speed, -1.f, 1.f);
    const double framesPerSecond =
        (double)speed * (double)(bars > 0 ? bars : zoomBars) * 0.5 * (double)ticksPerBar() * framesPerTick();
    if (transport || live.playing || live.counting) {
        // The tape is running: drag the playhead through it. The engine is sent to the hand's
        // place a dozen times a second, not every frame: a jump a frame would chop the tape
        // into grains too short to make anything out, a buzz at the frame rate.
        endScrub();
        const int64_t to = clamp<int64_t>((int64_t)std::llround(tapePos() + framesPerSecond * (double)dt), 0, kTapeFrames);
        if (to != (int64_t)std::llround(tapePos())) {
            locateFrame = to;
            locatePending = 3;
            dragDirty = true;
            if (time - dragSentAt >= kDragLocateSeconds) {
                engine.locate(to);
                dragSentAt = time;
                dragDirty = false;
            }
        }
        return;
    }
    const float rate = (float)(framesPerSecond / (double)kSampleRate);
    if (!scrubbing || rate != scrubSent) engine.scrub(rate);
    scrubbing = true;
    scrubSent = rate;
    scrubAt = time;
}

void Studio::endScrub() {
    if (!scrubbing) return;
    engine.scrub(0.f);
    scrubbing = false;
    scrubSent = 0.f;
}

bool Studio::refusedWhileLocked() {
    if (!tapeLocked) return false;
    say(std::string(lockedFor ? lockedFor : "printing") + ": one moment");
    return true;
}

bool Studio::commit(const char* label, ArrangementPtr next) {
    if (refusedWhileLocked()) return false;
    return doc.commit(label, next);
}

bool Studio::undo() {
    if (refusedWhileLocked()) return false;
    return doc.undo();
}

bool Studio::redo() {
    if (refusedWhileLocked()) return false;
    return doc.redo();
}

int64_t Studio::tickAtFrame(double frame) const {
    return (int64_t)std::floor(frame / framesPerTick() + 1e-9);
}

int64_t Studio::barStart(int64_t tick) const {
    const int64_t bar = ticksPerBar();
    if (tick < 0) return 0;
    return tick - tick % bar;
}

void Studio::say(const std::string& text, double seconds) {
    flash = text;
    flashUntil = time + seconds;
}

}  // namespace nr
