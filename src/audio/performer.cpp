// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/performer.h"

#include <cmath>

namespace nr {

namespace {

// The first multiple of `step` at or after `t`.
int64_t lineAtOrAfter(double t, int64_t step) {
    return (int64_t)std::ceil(t / (double)step - 1e-9) * step;
}

}  // namespace

// ---- bookkeeping ----

bool LivePerformer::inHeld(int note) const {
    for (int i = 0; i < heldCount_; ++i)
        if (held_[i] == note) return true;
    return false;
}

int LivePerformer::sounding() const {
    int n = 0;
    for (int i = 0; i < 128; ++i) n += on_[i] ? 1 : 0;
    return n;
}

bool LivePerformer::gridTick(int index, int64_t* tick) const {
    for (int i = 0; i < markCount_; ++i) {
        if (marks_[i].index != index) continue;
        if (tick) *tick = marks_[i].tick;
        return true;
    }
    return false;
}

uint32_t LivePerformer::random() {
    // xorshift32: cheap, and the same sequence on every run.
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return rng_;
}

double LivePerformer::slopFrames() {
    const int slop = settings().slop;
    if (slop <= 0) return 0.0;
    const double u = double(random() >> 8) / double(1u << 24);   // 0..1
    return u * (double)slop / 100.0 * (double)kSlopMs * 0.001 * (double)kSampleRate;
}

float LivePerformer::slopVelocity(float v) {
    const int slop = settings().slop;
    if (slop <= 0) return v;
    const float u = float(random() >> 8) / float(1u << 24) * 2.f - 1.f;   // -1..1
    return clamp(v + u * float(slop) / 100.f * kSlopVelocity, 0.05f, 1.f);
}

void LivePerformer::noteOn(Renderer& r, int note, float velocity, bool grid, int64_t tick) {
    if (note < 0 || note > 127) return;
    const int index = r.eventCount();
    // A note that is still on is struck again: the instrument gives it the same voice, and the
    // recorder ends the old one where the new one starts.
    r.noteOn(track_, note, velocity);
    on_[note] = 1;
    if (grid && r.eventCount() > index && markCount_ < kMaxMarks) marks_[markCount_++] = {index, tick};
}

void LivePerformer::noteOff(Renderer& r, int note, bool grid, int64_t tick) {
    if (note < 0 || note > 127 || !on_[note]) return;
    const int index = r.eventCount();
    r.noteOff(track_, note);
    on_[note] = 0;
    if (grid && r.eventCount() > index && markCount_ < kMaxMarks) marks_[markCount_++] = {index, tick};
}

void LivePerformer::queue(const Pending& p) {
    if (pendingCount_ >= kMaxPending) return;   // more than any chord or step can ask for
    int i = pendingCount_;
    while (i > 0 && pending_[i - 1].at > p.at) {
        pending_[i] = pending_[i - 1];
        --i;
    }
    pending_[i] = p;
    ++pendingCount_;
}

void LivePerformer::cancelPending(int note) {
    int n = 0;
    for (int i = 0; i < pendingCount_; ++i)
        if (note >= 0 && pending_[i].note != note) pending_[n++] = pending_[i];
    pendingCount_ = n;
}

void LivePerformer::stopAll(Renderer& r) {
    cancelPending(-1);
    if (track_ >= 0)
        for (int n = 0; n < 128; ++n) noteOff(r, n, false, 0);
    arpOn_ = false;
    arpNote_ = -1;
    for (PhraseKey& k : keys_) k.on = false;
    ringingCount_ = 0;
}

void LivePerformer::reset() {
    for (uint8_t& o : on_) o = 0;
    pendingCount_ = 0;
    heldCount_ = 0;
    arpOn_ = false;
    arpNote_ = -1;
    markCount_ = 0;
    for (PhraseKey& k : keys_) k.on = false;
    ringingCount_ = 0;
    if (recTrack_ >= 0) phraseDone();   // whoever listens is told that it is over
}

// ---- commands ----

void LivePerformer::configure(Renderer& r, int track, const PerformSettings& settings) {
    if (track < 0 || track >= kTracks) return;
    const PerformSettings old = set_[track];
    set_[track] = sanitized(settings);
    if (track != track_ || heldCount_ == 0) return;
    const PerformSettings& p = set_[track];
    const bool wasArp = old.arp != ArpMode::Off, isArp = p.arp != ArpMode::Off;
    if (old.phrase != p.phrase && !isArp && !wasArp) {
        // The held keys play the phrase from now on, or stop playing it and sound themselves.
        stopAll(r);
        if (const Phrase* phrase = phraseOf(r)) phraseHold(r, *phrase, true);
        else strikeDirect(r);
        return;
    }
    if (wasArp != isArp) {
        // The held notes play on under the new settings, struck again.
        stopAll(r);
        if (isArp) {
            buildSequence();
            startArp(r);
        } else if (const Phrase* phrase = phraseOf(r)) {
            phraseHold(r, *phrase, true);
        } else {
            strikeDirect(r);
        }
        return;
    }
    if (!isArp) return;
    if (old.arp != p.arp || old.arpOctaves != p.arpOctaves) {
        buildSequence();
        lastPick_ = -1;
        if (seqLen_ > 0) stepIndex_ %= (p.arp == ArpMode::UpDown && seqLen_ > 1) ? 2 * seqLen_ - 2 : seqLen_;
    }
    if (old.arpRate != p.arpRate && locked_) {
        // The next step goes on the new grid.
        const double t = r.tapePos() / r.snapshot().framesPerTick;
        nextTick_ = lineAtOrAfter(t, kArpRateTicks[p.arpRate]);
    }
}

void LivePerformer::hold(Renderer& r, int track, const uint8_t* notes, int count, float velocity, bool strike) {
    if (track < 0 || track >= kTracks) return;
    if (track_ >= 0 && track != track_) {
        stopAll(r);
        heldCount_ = 0;
    }
    track_ = track;
    int n = 0;
    for (int i = 0; notes && i < count && n < kMaxHeld; ++i) {
        const int v = notes[i];
        if (v > 127) continue;
        bool twice = false;
        for (int j = 0; j < n; ++j) twice = twice || held_[j] == v;
        if (!twice) held_[n++] = uint8_t(v);
    }
    heldCount_ = n;
    velocity_ = clamp(velocity, 0.f, 1.f);
    const Phrase* phrase = settings().arp == ArpMode::Off ? phraseOf(r) : nullptr;
    if (phrase || phrasesRunning() > 0) {
        if (phrase) {
            if (arpOn_) stopAll(r);
            phraseHold(r, *phrase, strike);
            return;
        }
        stopAll(r);   // the phrase went away under its keys
    }
    if (n == 0) {
        stopAll(r);
        return;
    }
    if (settings().arp != ArpMode::Off) {
        buildSequence();
        if (strike || !arpOn_) startArp(r);
        else followOn();
        return;
    }
    if (arpOn_) stopAll(r);
    if (strike) strikeDirect(r);
    else changeDirect(r);
}

void LivePerformer::strikeDirect(Renderer& r) {
    const PerformSettings& p = settings();
    cancelPending(-1);
    for (int note = 0; note < 128; ++note)
        if (on_[note] && !inHeld(note)) noteOff(r, note, false, 0);
    // Lowest first, as sent or not.
    uint8_t order[kMaxHeld];
    for (int i = 0; i < heldCount_; ++i) order[i] = held_[i];
    for (int i = 1; i < heldCount_; ++i) {
        const uint8_t v = order[i];
        int j = i;
        for (; j > 0 && order[j - 1] > v; --j) order[j] = order[j - 1];
        order[j] = v;
    }
    bool down = p.strum == StrumMode::Down;
    if (p.strum == StrumMode::Alternate) {
        down = strumDown_;
        strumDown_ = !strumDown_;
    }
    const double gap = p.strum == StrumMode::Off ? 0.0 : (double)p.strumMs * 0.001 * (double)kSampleRate;
    for (int i = 0; i < heldCount_; ++i) {
        Pending q;
        q.note = down ? order[heldCount_ - 1 - i] : order[i];
        q.at = clock_ + gap * (double)i + slopFrames();
        q.velocity = slopVelocity(velocity_);
        queue(q);
    }
}

void LivePerformer::changeDirect(Renderer& r) {
    for (int note = 0; note < 128; ++note) {
        if (inHeld(note)) continue;
        if (on_[note]) noteOff(r, note, false, 0);
        cancelPending(note);
    }
    for (int i = 0; i < heldCount_; ++i) {
        const int note = held_[i];
        bool waiting = false;
        for (int k = 0; k < pendingCount_; ++k) waiting = waiting || pending_[k].note == note;
        if (on_[note] || waiting) continue;
        Pending q;
        q.note = uint8_t(note);
        q.at = clock_;
        q.velocity = velocity_;
        queue(q);
    }
}

// ---- the arpeggio ----

void LivePerformer::buildSequence() {
    const PerformSettings& p = settings();
    uint8_t base[kMaxHeld];
    for (int i = 0; i < heldCount_; ++i) base[i] = held_[i];
    if (p.arp != ArpMode::AsPlayed) {
        for (int i = 1; i < heldCount_; ++i) {
            const uint8_t v = base[i];
            int j = i;
            for (; j > 0 && base[j - 1] > v; --j) base[j] = base[j - 1];
            base[j] = v;
        }
    }
    seqLen_ = 0;
    for (int o = 0; o < p.arpOctaves; ++o) {
        for (int i = 0; i < heldCount_; ++i) {
            const int v = int(base[i]) + 12 * o;
            if (v <= 127 && seqLen_ < kMaxSequence) seq_[seqLen_++] = uint8_t(v);
        }
    }
}

// The held notes changed under a running arpeggio: it goes on from the note it played last, as
// if that note had always been in the new sequence, so adding a key never restarts it.
void LivePerformer::followOn() {
    if (seqLen_ <= 0) return;
    const ArpMode mode = settings().arp;
    const int len = seqLen_;
    const int period = (mode == ArpMode::UpDown && len > 1) ? 2 * len - 2 : len;
    int at = -1;
    for (int i = 0; i < len && at < 0; ++i)
        if (seq_[i] == lastStepNote_) at = i;
    if (at < 0) {
        stepIndex_ %= period;
        return;
    }
    switch (mode) {
    case ArpMode::Down: stepIndex_ = (len - at) % len; break;
    case ArpMode::UpDown:
        // Carry on the way it was going: up while the last step was in the rising half.
        if (descending_ && at > 0 && at < len - 1) stepIndex_ = (period - at + 1) % period;
        else stepIndex_ = (at + 1) % period;
        if (at == len - 1) stepIndex_ = len % period;   // the top: turn round
        break;
    case ArpMode::Random: break;
    default: stepIndex_ = (at + 1) % len; break;
    }
}

int LivePerformer::nextArpNote() {
    if (seqLen_ <= 0) return -1;
    const int len = seqLen_;
    int at = 0;
    switch (settings().arp) {
    case ArpMode::Down:
        at = len - 1 - stepIndex_ % len;
        stepIndex_ = (stepIndex_ + 1) % len;
        break;
    case ArpMode::UpDown: {
        const int period = len > 1 ? 2 * len - 2 : 1;
        const int k = stepIndex_ % period;
        at = k < len ? k : period - k;
        descending_ = k >= len - 1 && len > 1 && k != 0;
        stepIndex_ = (stepIndex_ + 1) % period;
        break;
    }
    case ArpMode::Random:
        if (len == 1) {
            at = 0;
        } else if (lastPick_ < 0 || lastPick_ >= len) {
            at = int(random() % uint32_t(len));
        } else {
            // Any note but the last one.
            at = int(random() % uint32_t(len - 1));
            if (at >= lastPick_) ++at;
        }
        lastPick_ = at;
        break;
    default:   // up, and as played (the sequence is already in playing order)
        at = stepIndex_ % len;
        stepIndex_ = (stepIndex_ + 1) % len;
        break;
    }
    lastStepNote_ = seq_[at];
    return seq_[at];
}

void LivePerformer::scheduleStep(bool grid, int64_t gridTick, double framesPerTick) {
    const PerformSettings& p = settings();
    const int note = nextArpNote();
    if (note < 0) return;
    const double stepTicks = (double)kArpRateTicks[p.arpRate];
    const double gate = stepTicks * (double)p.arpGate / 100.0;
    const double late = slopFrames();
    Pending q;
    q.note = uint8_t(note);
    q.arp = true;
    q.grid = grid;
    q.velocity = slopVelocity(velocity_);
    q.at = clock_ + late;
    if (grid) {
        q.tick = gridTick + (int64_t)std::llround(late / framesPerTick);
        q.offTick = (double)gridTick + late / framesPerTick + gate;
    } else {
        q.offAt = q.at + gate * framesPerTick;
    }
    lastStepAt_ = clock_;
    queue(q);
}

void LivePerformer::startArp(Renderer& r) {
    // A strike starts the pattern again from its first note, at once.
    cancelPending(-1);
    for (int note = 0; note < 128; ++note) noteOff(r, note, false, 0);
    arpOn_ = true;
    arpNote_ = -1;
    stepIndex_ = 0;
    lastPick_ = -1;
    const double fpt = r.snapshot().framesPerTick;
    const int64_t step = kArpRateTicks[settings().arpRate];
    scheduleStep(false, 0, fpt);
    locked_ = r.playing() && forward_;
    if (locked_) nextTick_ = lineAtOrAfter(r.tapePos() / fpt + (double)step * 0.5, step);
    else nextAt_ = clock_ + (double)step * fpt;
}

// ---- each block ----

void LivePerformer::firePending(Renderer& r) {
    int done = 0;
    while (done < pendingCount_ && pending_[done].at <= clock_ + 1e-6) {
        const Pending q = pending_[done++];
        if (q.voice >= 0) {
            phraseRing(r, q);
        } else if (q.arp) {
            // The step before ends where this one starts, if its gate has not ended it already.
            if (arpNote_ >= 0 && arpNote_ != q.note) noteOff(r, arpNote_, q.grid, q.tick);
            noteOn(r, q.note, q.velocity, q.grid, q.tick);
            arpNote_ = q.note;
            offGrid_ = q.grid;
            offTick_ = q.offTick;
            offAt_ = q.offAt;
        } else {
            noteOn(r, q.note, q.velocity, false, 0);
        }
    }
    if (done > 0) {
        for (int i = done; i < pendingCount_; ++i) pending_[i - done] = pending_[i];
        pendingCount_ -= done;
    }
}

void LivePerformer::before(Renderer& r) {
    markCount_ = 0;
    const double fpt = r.snapshot().framesPerTick;
    const double t = r.tapePos() / fpt;
    startTick_ = t;
    if (track_ < 0) return;
    // A locate moved the tape since the last block.
    if (endTick_ >= 0.0 && std::fabs(t - endTick_) > 1e-6) jumped_ = true;

    if (arpOn_) {
        const PerformSettings& p = settings();
        const int64_t step = kArpRateTicks[p.arpRate];
        const double stepFrames = (double)step * fpt;
        const bool locked = r.playing() && forward_;
        if (locked != locked_ || (locked && jumped_)) {
            // A change of clock, a wrap, or a locate: the step sounding ends here, and the next
            // goes on the new clock. After a wrap the loop's first line is still to come (the
            // tape has just passed it), so lines up to one block back count.
            if (arpNote_ >= 0) {
                noteOff(r, arpNote_, false, 0);
                arpNote_ = -1;
            }
            if (locked) {
                if (jumped_) {
                    nextTick_ = lineAtOrAfter(t - blockTicks_ - 1e-6, step);
                } else {
                    // The tape has just started: give the last step at least half a step.
                    const double since = (clock_ - lastStepAt_) / fpt;
                    const double wait = since < (double)step * 0.5 ? (double)step * 0.5 - since : 0.0;
                    nextTick_ = lineAtOrAfter(t + wait, step);
                }
            } else {
                // The tape has stopped: the next step comes when the grid's would have.
                const double left = ((double)nextTick_ - t) * fpt;
                nextAt_ = clock_ + (left > 0.0 && left <= stepFrames ? left : 0.0);
            }
            locked_ = locked;
        }
        // The sounding step's gate.
        if (arpNote_ >= 0) {
            const bool due = offGrid_ ? (locked && t + 1e-9 >= offTick_) : (clock_ + 1e-6 >= offAt_);
            if (due) {
                noteOff(r, arpNote_, offGrid_, (int64_t)std::llround(offTick_));
                arpNote_ = -1;
            }
        }
        // The steps that are due. After a long wait only the latest is played.
        if (locked) {
            if ((double)nextTick_ < t - (double)step) nextTick_ = (int64_t)std::floor(t / (double)step) * step;
            while ((double)nextTick_ <= t + 1e-9) {
                scheduleStep(true, nextTick_, fpt);
                nextTick_ += step;
            }
        } else {
            if (nextAt_ < clock_ - stepFrames) nextAt_ = clock_;
            while (nextAt_ <= clock_ + 1e-6) {
                scheduleStep(false, 0, fpt);
                nextAt_ += stepFrames;
            }
        }
    }
    if (phrasesRunning() > 0 || ringingCount_ > 0) phraseBlock(r);
    jumped_ = false;
    firePending(r);
}

void LivePerformer::after(const Renderer& r) {
    clock_ += (double)kBlock;
    const Snapshot& s = r.snapshot();
    const double fpt = s.framesPerTick;
    const double end = r.tapePos() / fpt;
    bool wrapped = false, wrappedForward = true;
    freeTicks_ += (double)kBlock / fpt;
    for (int i = 0; i < r.eventCount(); ++i) {
        const EngineEvent& e = r.event(i);
        if (e.type != EngineEventType::LoopWrapped) continue;
        wrapped = true;
        wrappedForward = e.frame == s.loopInFrame;
    }
    if (r.playing()) {
        if (wrapped) {
            forward_ = wrappedForward;
            jumped_ = true;
        } else {
            forward_ = end >= startTick_;
            if (end != startTick_) blockTicks_ = std::fabs(end - startTick_);
        }
    } else {
        forward_ = true;   // what a tape that starts again will most likely do
    }
    endTick_ = end;
    // Where the phrase's clock should stand at the next block, had nothing moved the tape.
    phraseNow_ = !phraseLocked_ ? freeTicks_ : (wrapped ? startTick_ + blockTicks_ : end);
    if (recTrack_ >= 0) phraseListen(r, r.playing() && blockTicks_ > 0.0 ? blockTicks_ : (double)kBlock / fpt);
}

}  // namespace nr
