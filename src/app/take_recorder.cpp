// SPDX-License-Identifier: GPL-3.0-or-later
// See take_recorder.h.
#include "app/take_recorder.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <new>

#include "audio/interp.h"
#include "model/audio_take.h"

namespace nr {

namespace {

// Small noise source for dither, -0.5..0.5 (as a print's: audio/offline.cpp).
inline float ditherNoise(uint32_t& s) {
    s = s * 1664525u + 1013904223u;
    return (float)(s >> 8) * (1.f / 16777216.f) - 0.5f;
}

inline int16_t toPcm(float v, uint32_t& noise) {
    if (!(v == v)) v = 0.f;   // NaN in, silence out
    // Triangular dither of one step, then round and clip.
    float x = v * 32768.f + ditherNoise(noise) + ditherNoise(noise);
    x = x < -32768.f ? -32768.f : (x > 32767.f ? 32767.f : x);
    return (int16_t)(x < 0.f ? x - 0.5f : x + 0.5f);
}

const char* sourceText(TakeRecorder::Source s) { return s == TakeRecorder::Source::Mic ? "the microphone" : "the track's sound"; }

}  // namespace

// ---- TakeWriter ----

void TakeWriter::begin(const MachineSpec& machine, int64_t capFrames) {
    std::vector<int16_t>().swap(pcm_);
    int64_t want = capFrames > 0 ? capFrames : 0;
    // Room for the whole of it now, so that nothing is moved while the recording runs. The
    // system only backs the pages that get written. If it will not promise that much, less.
    while (want > 0) {
        try {
            pcm_.reserve((size_t)want * 2);
            break;
        } catch (const std::bad_alloc&) {
            want /= 2;
        }
    }
    cap_ = want;
    fed_ = 0;
    opened_ = false;
    from_ = next_ = 0;
    record_.configure(machine);
    latency_ = record_.latency();
    drop_ = latency_;
    stN_ = 0;
    noise_ = 0x2545f491u;
    between_ = primed_ = false;
}

void TakeWriter::runStage() {
    if (stN_ == 0) return;
    record_.process(stL_, stR_, stN_);
    for (int i = 0; i < stN_; ++i) {
        if (drop_ > 0) {
            --drop_;
            continue;
        }
        pcm_.push_back(toPcm(stL_[i], noise_));
        pcm_.push_back(toPcm(stR_[i], noise_));
    }
    stN_ = 0;
}

void TakeWriter::push(float l, float r) {
    if (fed_ >= cap_) return;
    stL_[stN_] = l;
    stR_[stN_] = r;
    ++fed_;
    if (++stN_ == 256) runStage();
}

// Writes the tape frames that lie between the middle two of the last four source frames.
void TakeWriter::bracket() {
    const double q1 = hq_[1], q2 = hq_[2];
    while ((double)next_ <= q2 && !full()) {
        const double f = (double)next_;
        if (f < q1) {
            push(0.f, 0.f);   // frames that never arrived
        } else {
            const float t = q2 > q1 ? (float)((f - q1) / (q2 - q1)) : 1.f;
            push(hermite4(hl_[0], hl_[1], hl_[2], hl_[3], t), hermite4(hr_[0], hr_[1], hr_[2], hr_[3], t));
        }
        ++next_;
    }
}

void TakeWriter::feed(double pos, double rate, float l, float r) {
    if (!opened_) {
        opened_ = true;
        from_ = next_ = (int64_t)std::ceil(pos - 1e-9);
    }
    if (!between_ && rate == 1.0 && pos == std::floor(pos)) {
        // On whole tape frames at normal speed: the frame is the sample.
        const int64_t f = (int64_t)pos;
        if (f < next_) return;
        while (next_ < f && !full()) {
            push(0.f, 0.f);   // frames that never arrived
            ++next_;
        }
        push(l, r);
        ++next_;
        return;
    }
    between_ = true;
    if (!primed_) {
        for (int k = 0; k < 4; ++k) {
            hq_[k] = pos;
            hl_[k] = l;
            hr_[k] = r;
        }
        primed_ = true;
    } else {
        for (int k = 0; k < 3; ++k) {
            hq_[k] = hq_[k + 1];
            hl_[k] = hl_[k + 1];
            hr_[k] = hr_[k + 1];
        }
        hq_[3] = pos;
        hl_[3] = l;
        hr_[3] = r;
    }
    bracket();
}

void TakeWriter::gap() {
    if (primed_) {
        // The last source frame once more, so the stretch up to it is written.
        for (int k = 0; k < 3; ++k) {
            hq_[k] = hq_[k + 1];
            hl_[k] = hl_[k + 1];
            hr_[k] = hr_[k + 1];
        }
        bracket();
    }
    primed_ = between_ = false;
}

void TakeWriter::finish() {
    if (!opened_) return;
    gap();
    // What the record stage still holds back (a machine that looks ahead).
    for (int i = 0; i < latency_; ++i) {
        stL_[stN_] = 0.f;
        stR_[stN_] = 0.f;
        if (++stN_ == 256) runStage();
    }
    runStage();
}

// ---- TakeRecorder ----

double TakeRecorder::seconds() const {
    if (!on() || !writer_.opened()) return 0.0;
    const double d = (lastPos_ - (double)writer_.from()) / (double)kSampleRate;
    return d > 0.0 ? d : 0.0;
}

bool TakeRecorder::start(Studio& s, const Recorder& rec, Source source, RecordMode mode, CaptureDevice* mic, double freeMb,
                         int tripFrames, float micGainDb) {
    if (on()) return false;
    const Arrangement& a = s.arr();
    source_ = source;
    mode_ = mode;
    track_ = rec.track();
    loop_ = rec.looping();
    tripFrames_ = tripFrames;

    // The stretch of tape a pass may cover, and where the first one may begin.
    const int64_t from = rec.fromFrame();
    if (loop_) {
        rangeFrom_ = s.frameAtTick(rec.loopInTick());
        rangeTo_ = loopOut_ = s.frameAtTick(rec.loopOutTick());
    } else {
        rangeFrom_ = from;
        rangeTo_ = kTapeFrames;
        loopOut_ = 0;
    }
    if (rec.punching()) {
        const int64_t in = s.frameAtTick(rec.punchInTick()), out = s.frameAtTick(rec.punchOutTick());
        rangeFrom_ = loop_ ? std::max(rangeFrom_, in) : in;
        rangeTo_ = std::min(rangeTo_, out);
    }
    firstFrom_ = std::max(rangeFrom_, std::min(from, rangeTo_));
    if (rec.punching() && !loop_) firstFrom_ = std::max(rangeFrom_, std::min(from, rangeTo_));
    if (rangeTo_ - firstFrom_ < kMinPassFrames && !loop_) {
        s.say("no tape left to record on");
        return false;
    }

    // How long a take there is room for.
    capFrames_ = roomFrames_ = rangeTo_ - std::min(rangeFrom_, firstFrom_);
    if (freeMb >= 0.0) {
        const double spare = (freeMb - kKeepFreeMb) * 1048576.0 / 4.0;   // frames of 16-bit stereo
        if (spare < 5.0 * kSampleRate) {
            std::fprintf(stderr, "namireel: record: %.0f MB of memory free: not enough to record audio\n", freeMb);
            s.say("not enough memory to record");
            return false;
        }
        if ((double)capFrames_ > spare) capFrames_ = (int64_t)spare;
    }

    mic_ = nullptr;
    micOpened_ = false;
    if (source_ == Source::Mic) {
        if (!mic) {
            s.say("no microphone");
            return false;
        }
        if (!mic->isOpen()) {
            std::string error;
            if (!mic->open(error)) {
                std::fprintf(stderr, "namireel: microphone: %s\n", error.c_str());
                s.say("no microphone");
                return false;
            }
            micOpened_ = true;
        }
        mic_ = mic;
        micBuf_.clear();
        micBase_ = 0;
        micAny_ = false;
        micDc_ = 0.f;
        micGain_ = std::pow(10.f, micGainDb / 20.f);
        placed_ = false;
        micOffset_ = 0;
        micTimed_ = false;
        micDropped_ = mic->dropped();
    }

    const MachineSpec* spec = findMachine(a.machine.c_str());
    machine_ = withCharacter(spec ? *spec : machineAt(0), a.character);

    tapId_ = s.engine.setTap(source_ == Source::Track ? track_ : AudioEngine::kTapTiming);
    nextSeq_ = 0;
    stops0_ = rec.stops();
    pending_.clear();
    sawBlock_ = false;
    lastPos_ = (double)firstFrom_;
    newestOut_ = 0;
    report_ = Report();
    report_.track = track_;
    report_.source = source_;
    report_.mode = mode_;
    coveredFrom_ = coveredTo_ = 0;
    firstPass_ = true;
    state_ = State::Recording;
    beginPass(s);
    if (log) {
        std::printf("namireel: record: %s onto track %d from %.3f s (%s%s%s); ", sourceText(source_), track_ + 1,
                    (double)firstFrom_ / kSampleRate, mode_ == RecordMode::Overdub ? "overdub" : "replace", loop_ ? ", round the loop" : "",
                    rec.punching() ? ", punched into the selection" : "");
        if (capFrames_ < roomFrames_)
            std::printf("memory for %.1f min of the %.1f min the tape has room for", (double)capFrames_ / kSampleRate / 60.0,
                        (double)roomFrames_ / kSampleRate / 60.0);
        else if (loop_ || rec.punching()) std::printf("%.2f s to a pass", (double)roomFrames_ / kSampleRate);
        else std::printf("%.1f min to the end of the tape", (double)roomFrames_ / kSampleRate / 60.0);
        if (source_ == Source::Mic) std::printf("; microphone gain %+.0f dB", (double)micGainDb);
        std::printf("\n");
    }
    return true;
}

void TakeRecorder::beginPass(const Studio&) {
    writer_.begin(machine_, capFrames_);
    headLaid_ = false;
    passBase_.reset();
    headResult_.reset();
    headTake_ = 0;
}

void TakeRecorder::abort(Studio& s) {
    if (!on()) return;
    if (headLaid_ && log) std::printf("namireel: record: given up; the part of the pass already on the tape stays\n");
    close(s);
}

void TakeRecorder::close(Studio& s) {
    s.engine.setTap(AudioEngine::kTapOff);
    if (mic_ && micOpened_) mic_->close();
    mic_ = nullptr;
    micOpened_ = false;
    pending_.clear();
    std::vector<float>().swap(micBuf_);
    std::vector<int16_t>().swap(writer_.pcm());
    state_ = State::Off;
}

// Takes what the microphone has heard since the last frame, with its DC removed, and keeps
// track of which capture frame each sample is.
void TakeRecorder::readMic() {
    if (!mic_) return;
    const CaptureTiming ct = mic_->timing();   // before reading: where the next sample sits
    if (micRead_.size() < 4096) micRead_.resize(4096);
    bool first = true;
    for (;;) {
        const uint32_t n = mic_->read(micRead_.data(), (uint32_t)micRead_.size());
        if (n == 0) break;
        if (first) {
            first = false;
            const int64_t have = micBase_ + (int64_t)micBuf_.size();
            const int64_t at = ct.known ? ct.nextFrame : (micAny_ ? have : 0);
            if (!micAny_) {
                micBase_ = at;
                micAny_ = true;
            } else if (at > have && at - have < kSampleRate) {
                micBuf_.insert(micBuf_.end(), (size_t)(at - have), 0.f);   // samples that went missing
            } else if (at != have) {
                micBuf_.clear();
                micBase_ = at;
            }
        }
        for (uint32_t i = 0; i < n; ++i) {
            const float x = micRead_[i];
            micDc_ = kDcCoef * micDc_ + (1.f - kDcCoef) * x;
            const float y = (x - micDc_) * micGain_;
            if (y >= 1.f || y <= -1.f) ++report_.micClipped;
            micBuf_.push_back(y);
        }
    }
}

// Settles which capture frame goes with which output frame (see the top of take_recorder.h).
void TakeRecorder::placeMic(const OutputTiming& out) {
    if (!mic_) return;
    const CaptureTiming ct = mic_->timing();
    if (ct.known && out.timed) {
        micOffset_ = (int64_t)std::llround(ct.framesAtZero - out.framesAtZero) + tripFrames_;
        micTimed_ = true;
    } else if (micAny_ && newestOut_ > 0) {
        // A guess: the newest sample in hand was heard about now, and what is heard now left
        // the engine one output buffer ago.
        micOffset_ = micBase_ + (int64_t)micBuf_.size() - (newestOut_ - out.latencyFrames);
        micTimed_ = false;
    } else {
        return;   // nothing to go by yet
    }
    placed_ = true;
    micRestarts_ = ct.restarts;
    outRestarts_ = out.restarts;
    if (log) {
        if (micTimed_)
            std::printf("namireel: record: the microphone is placed by the sound card's clocks: the capture stream's frame count runs "
                        "%+.1f frames from the output's, and %d frames (%.1f ms) are taken for the card's own round trip; the output "
                        "plays %d frames (%.1f ms) behind the engine\n",
                        ct.framesAtZero - out.framesAtZero, tripFrames_, (double)tripFrames_ * 1000.0 / kSampleRate, out.latencyFrames,
                        (double)out.latencyFrames * 1000.0 / kSampleRate);
        else
            std::printf("namireel: record: the microphone is placed by a guess (the platform does not time its streams): what is "
                        "heard now is taken to have left the engine %d frames (%.1f ms) ago\n",
                        out.latencyFrames, (double)out.latencyFrames * 1000.0 / kSampleRate);
    }
}

bool TakeRecorder::micReady(const TapBlock& tb) const {
    return tb.outFrame + kBlock + micOffset_ <= micBase_ + (int64_t)micBuf_.size();
}

// One engine block into the pass under way. At a wrap the pass ends and the next begins.
void TakeRecorder::process(Studio& s, const TapBlock& tb, bool micShort) {
    const Renderer::TapeBlock& t = tb.tape;
    if (t.jumped) writer_.gap();
    for (int k = 0; k < t.nseg && k < 2; ++k) {
        if (k == 1) endPass(s, false);   // the tape went round inside this block
        const double from = (double)(firstPass_ ? firstFrom_ : rangeFrom_);
        const double to = (double)rangeTo_;   // a take that ran past the stop is cut there when it is laid down
        for (int j = 0; j < t.count[k]; ++j) {
            const double pos = t.start[k] + (double)j * t.rate;
            if (pos < from || pos >= to) continue;
            const int i = t.first[k] + j;
            float l = 0.f, r = 0.f;
            if (source_ == Source::Track) {
                if (tb.hasAudio) {
                    l = tb.l[i];
                    r = tb.r[i];
                }
            } else {
                const int64_t at = tb.outFrame + i + micOffset_ - micBase_;
                if (at >= 0 && at < (int64_t)micBuf_.size()) l = r = micBuf_[(size_t)at];
                else if (micShort) ++report_.micMissing;
            }
            writer_.feed(pos, t.rate, l, r);
        }
    }
    if (t.wrapped && t.nseg < 2) endPass(s, false);   // ... or exactly at its end
    if (source_ == Source::Mic) {
        // What lies well behind this block will not be asked for again.
        const int64_t keepFrom = tb.outFrame + micOffset_ - 1024;
        if (keepFrom - micBase_ > 32768) {
            micBuf_.erase(micBuf_.begin(), micBuf_.begin() + (std::ptrdiff_t)(keepFrom - micBase_));
            micBase_ = keepFrom;
        }
    }
}

void TakeRecorder::drain(Studio& s) {
    TapBlock tb;
    while (s.engine.pollTap(tb)) {
        if (tb.tap != tapId_) continue;   // left over from a tap set earlier
        if (state_ == State::Finishing) continue;   // played after the recording was stopped
        if (tb.seq != nextSeq_) {
            // The queue was full for a while: what is missing is silence in the take.
            report_.lostBlocks += tb.seq - nextSeq_;
            tb.tape.jumped = true;
        }
        nextSeq_ = tb.seq + 1;
        sawBlock_ = true;
        newestOut_ = tb.outFrame + kBlock;
        const int last = tb.tape.nseg > 0 ? tb.tape.nseg - 1 : 0;
        lastPos_ = tb.tape.start[last] + (double)tb.tape.count[last] * tb.tape.rate;
        if (source_ == Source::Track) process(s, tb, false);
        else pending_.push_back(tb);
    }
}

// A loop pass's head: what has been recorded of it so far goes onto the tape a quarter of a
// second before the tape comes round, so that the pass is heard from its first frame.
void TakeRecorder::maybeLayHead(Studio& s) {
    if (!loop_ || headLaid_ || !writer_.opened()) return;
    if (loopOut_ - rangeFrom_ < 4 * kHeadLeadFrames) return;   // a loop under a second: it goes down at the wrap
    if (lastPos_ < (double)(loopOut_ - kHeadLeadFrames)) return;
    const int64_t n = writer_.frames();
    if (n < kMinPassFrames) return;
    const int64_t from = writer_.from();
    std::vector<int16_t> head(writer_.pcm().begin(), writer_.pcm().begin() + (std::ptrdiff_t)(n * 2));
    const ArrangementPtr base = s.doc.project().arrangement;
    mixOld(s, *base, from, head);
    const TakeId id = s.doc.takes().add(std::move(head));
    const ArrangementPtr next = layAudioTake(*base, track_, id, from, n, source_ == Source::Track, s.doc);
    if (!s.doc.commit("record", next)) {
        s.doc.takes().drop(id);
        return;
    }
    headLaid_ = true;
    passBase_ = base;
    headResult_ = s.doc.project().arrangement;
    headTake_ = id;
}

// What was on the track before goes into the take where the take is to carry it on: all of
// it in overdub; in replace only what this recording's own earlier passes laid down (the
// passes of one recording stack, as its passes of notes do).
void TakeRecorder::mixOld(Studio& s, const Arrangement& base, int64_t from, std::vector<int16_t>& pcm) const {
    if (mode_ == RecordMode::Overdub) mixRegionsInto(base, s.doc.takes(), track_, from, pcm);
    else if (coveredTo_ > coveredFrom_) mixRegionsInto(base, s.doc.takes(), track_, from, pcm, coveredFrom_, coveredTo_);
}

// Lays the pass under way down as a take and, unless it was the last, starts the next.
void TakeRecorder::endPass(Studio& s, bool last) {
    writer_.finish();
    const int64_t from = writer_.from();
    int64_t frames = writer_.opened() ? writer_.frames() : 0;
    const int64_t limit = (last ? std::min(rangeTo_, stopAt_) : rangeTo_) - from;
    if (frames > limit) frames = limit;
    firstPass_ = false;
    if (frames >= kMinPassFrames) {
        std::vector<int16_t> pcm = std::move(writer_.pcm());
        pcm.resize((size_t)frames * 2);
        // The room reserved beyond the take is given back. On Linux reserved room that was
        // never written costs no memory, only address space, and giving it back means
        // copying the take: so a long take (over 16 MB, a minute and a half) keeps it.
#if defined(__linux__)
        if (pcm.size() <= (size_t)8 * 1024 * 1024) pcm.shrink_to_fit();
#else
        pcm.shrink_to_fit();
#endif
        const ArrangementPtr base = headLaid_ ? passBase_ : s.doc.project().arrangement;
        mixOld(s, *base, from, pcm);
        const TakeId id = s.doc.takes().add(std::move(pcm));
        const bool cutClips = source_ == Source::Track;
        bool laid = false;
        if (headLaid_ && s.doc.project().arrangement == headResult_ &&
            s.doc.amend(layAudioTake(*base, track_, id, from, frames, cutClips, s.doc))) {
            // The whole pass in its head's place: one undo step, and the head's take is not
            // on any tape any more.
            s.doc.takes().drop(headTake_);
            laid = true;
        } else {
            // No head, or the tape has been changed since it went down: onto the tape as it is.
            laid = s.doc.commit("record", layAudioTake(s.doc.arrangement(), track_, id, from, frames, cutClips, s.doc));
        }
        if (laid) {
            if (coveredTo_ <= coveredFrom_) {
                coveredFrom_ = from;
                coveredTo_ = from + frames;
            } else {
                coveredFrom_ = std::min(coveredFrom_, from);
                coveredTo_ = std::max(coveredTo_, from + frames);
            }
            ++report_.passes;
            report_.fromFrame = from;
            report_.frames = frames;
            report_.take = id;
            report_.micTimed = micTimed_;
            report_.micOffset = micOffset_;
            if (log) {
                std::printf("namireel: record: a take of %.2f s of %s laid on track %d at %.3f s (%s%s)", (double)frames / kSampleRate,
                            sourceText(source_), track_ + 1, (double)from / kSampleRate,
                            mode_ == RecordMode::Overdub ? "overdub" : "replace", loop_ ? ", a pass of the loop" : "");
                if (report_.lostBlocks > 0) std::printf("; %u engine blocks never arrived and are silence in it", report_.lostBlocks);
                if (report_.micMissing > 0)
                    std::printf("; %ld frames of the microphone had not arrived and are silence", (long)report_.micMissing);
                if (report_.micClipped > 0)
                    std::printf("; the microphone clipped on %ld samples at this gain", (long)report_.micClipped);
                std::printf("\n");
                std::fflush(stdout);
            }
            char buf[48];
            if (loop_ && !last) std::snprintf(buf, sizeof buf, "pass %d", report_.passes);
            else std::snprintf(buf, sizeof buf, report_.micClipped > 0 ? "take: %.1f s, clipped" : "take: %.1f s", (double)frames / kSampleRate);
            s.say(buf);
        } else {
            s.doc.takes().drop(id);
        }
    } else if (last && report_.passes == 0 && !headLaid_) {
        s.say("nothing recorded");
    }
    if (!last) beginPass(s);
}

void TakeRecorder::pump(Studio& s, const Recorder& rec, const OutputTiming& out) {
    if (state_ == State::Off) return;
    if (source_ == Source::Mic) readMic();
    drain(s);

    if (source_ == Source::Mic) {
        if (mic_) {
            // A stream that stopped and started again is somewhere else in time: settle the
            // offset anew, and do not smooth over the break.
            const CaptureTiming ct = mic_->timing();
            if (placed_ && micTimed_ && (ct.restarts != micRestarts_ || out.restarts != outRestarts_)) {
                placed_ = false;
                writer_.gap();
            }
            if (mic_->dropped() != micDropped_) {
                // The app fell so far behind that the capture ring overflowed.
                micDropped_ = mic_->dropped();
                if (log) std::printf("namireel: record: microphone samples were lost (the screen stood still too long)\n");
            }
        }
        if (!placed_ && !pending_.empty()) placeMic(out);
        while (placed_ && !pending_.empty() && micReady(pending_.front())) {
            const TapBlock tb = pending_.front();
            pending_.pop_front();
            process(s, tb, false);
        }
    }

    if (state_ == State::Recording) {
        maybeLayHead(s);
        if (!rec.on()) {
            if (rec.stops() == stops0_) {
                abort(s);   // called off (the count-in was stopped, the tape was replaced)
                return;
            }
            stopAt_ = rec.stopFrame();
            finishBy_ = s.time + kMicWaitSeconds;
            state_ = State::Finishing;
            s.engine.setTap(AudioEngine::kTapOff);
        }
    }
    if (state_ == State::Finishing) {
        // Every block up to the stop is in hand: the engine had played past it before the
        // stop was asked for. A microphone take waits a moment for the samples that go with
        // its last blocks; what has not come by then is silence.
        if (source_ == Source::Mic && !pending_.empty() && s.time < finishBy_) return;
        if (source_ == Source::Mic && !placed_) placeMic(out);
        while (!pending_.empty()) {
            const TapBlock tb = pending_.front();
            pending_.pop_front();
            process(s, tb, true);
        }
        endPass(s, true);
        close(s);
    }
}

}  // namespace nr
