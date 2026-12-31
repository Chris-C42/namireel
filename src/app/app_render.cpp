// SPDX-License-Identifier: GPL-3.0-or-later
// AppCore's offline renders besides print: the bounce and the export.
//
// A bounce, like a print, renders on the worker from a copy of the project, with the tape
// locked until the take is on it. An export writes files and puts nothing on the tape, so it
// locks nothing and runs on a thread of its own (see app_core.h).
#include <algorithm>
#include <cstdio>

#include "app/app_core.h"
#include "audio/tape_render.h"
#include "model/fs.h"
#include "model/lane_part.h"

namespace nr {

// What a bounce needs, copied on the UI thread so the worker never touches the document.
struct AppCore::BounceJob {
    Project project;           // as it was when the bounce was asked for
    int track = 0;
    int64_t from = 0, to = 0;  // tape frames
    uint32_t sources = 0;      // a bit for each track it mixes down, and mutes afterwards
    TakeId take = 0;
};

void AppCore::bounce(int toTrack, int64_t frameFrom, int64_t frameTo) {
    Studio& s = *studio_;
    if (printing_ || bouncing_) {
        s.say(printing_ ? "still printing" : "still bouncing");
        return;
    }
    if (recorder_.on()) {
        s.say("stop recording to bounce");
        return;
    }
    if (s.refusedWhileLocked()) return;   // a tape being put away is not bounced
    toTrack = clamp(toTrack, 0, kTracks - 1);
    frameFrom = clamp<int64_t>(frameFrom, 0, kTapeFrames);
    frameTo = clamp<int64_t>(frameTo, 0, kTapeFrames);
    if (frameTo <= frameFrom) {
        s.say("nothing to bounce");
        return;
    }
    const std::shared_ptr<BounceJob> job = std::make_shared<BounceJob>();
    job->project = doc_.project();
    job->track = toTrack;
    job->from = frameFrom;
    job->to = frameTo;
    job->sources = bounceSources(job->project, toTrack, frameFrom, frameTo);
    if (job->sources == 0) {
        s.say("nothing to bounce on the other tracks");
        return;
    }
    // The take would cover audio that is not in it (the track's own is left out of the mix).
    // Nothing is thrown away to make room: the player lifts it first, or picks another track.
    for (const Region& r : doc_.arrangement().tracks[size_t(toTrack)]->regions) {
        if (r.start < frameTo && r.start + r.length > frameFrom) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "track %d has audio there: lift it first", toTrack + 1);
            s.say(buf);
            return;
        }
    }

    bouncing_ = true;
    s.tapeLocked = true;   // until the take is on the tape, as for a print
    s.lockedFor = "bouncing";
    s.busy = "bouncing";
    jobs_.start(
        [this, job] {
            // Worker thread: the copy, the registry (never changed while the app runs), and
            // the take store.
            job->take = bounceRange(job->project, doc_.takes(), registry_, job->track, job->from, job->to, doc_.takes());
        },
        [this, job] {
            Studio& st = *studio_;
            bouncing_ = false;
            st.tapeLocked = false;
            st.lockedFor = "printing";
            if (job->take == 0) {
                st.say("nothing to bounce: it was silent");
                return;
            }
            if (doc_.project().arrangement != job->project.arrangement) {
                st.say("bounce dropped: the tape changed");
                return;
            }
            const TakePtr data = doc_.takes().get(job->take);
            if (!data) return;
            Region r;
            r.take = job->take;
            r.start = job->from;
            r.offset = 0;
            r.length = data->frames();
            // One step: the take lands and what it was mixed from goes quiet. Undo takes the
            // take away and lets the tracks be heard again.
            if (!doc_.commitWithMutes("bounce", insertRegion(doc_.arrangement(), job->track, r, doc_), job->sources,
                                      job->sources))
                return;
            int n = 0;
            for (int t = 0; t < kTracks; ++t) n += (job->sources >> t) & 1u;
            char buf[64];
            std::snprintf(buf, sizeof buf, "bounce: %d %s muted", n, n == 1 ? "track" : "tracks");
            st.say(buf);
            st.tapeSel = TapeSelection();   // what was selected is one piece of tape now
        },
        jobsInPlace());
}

// ---- export ----

void AppCore::exportTape(bool tracksToo) {
    Studio& s = *studio_;
    if (export_) {
        s.say("still exporting");
        return;
    }
    const Arrangement& a = doc_.arrangement();
    TapeExport::Plan plan;
    if (a.loop && a.loopOut > a.loopIn) {
        // The loop, exactly: the file goes round as the tape does.
        plan.from = s.frameAtTick(a.loopIn);
        plan.to = s.frameAtTick(a.loopOut);
        plan.tail = false;
    } else {
        plan.from = 0;
        plan.to = std::max(contentEndFrames(a), s.frameAtTick(laneEndTicks(doc_.project())));
        plan.tail = true;
    }
    if (plan.to <= plan.from) {
        s.say("nothing on the tape to export");
        return;
    }
    plan.folder = shelf_.exportsDir();
    if (!fs::makeDirs(plan.folder)) {
        s.say("could not make the exports folder");
        return;
    }
    // Never over an earlier export: "reef wave", then "reef wave 2", ...
    plan.name = tapeName_;
    for (int n = 2; fs::exists(fs::join(plan.folder, plan.name + ".wav")) && n < 10000; ++n)
        plan.name = tapeName_ + " " + std::to_string(n);
    plan.tracksToo = tracksToo;
    // The song is rendered straight through, whatever the loop is doing on the tape.
    plan.project = doc_.project();
    auto straight = std::make_shared<Arrangement>(a);
    straight->loop = false;
    plan.project.arrangement = straight;

    export_ = std::make_shared<TapeExport>(plan, doc_.takes(), registry_);
    exportInPlace_ = jobsInPlace();
    if (!exportInPlace_) {
        const std::shared_ptr<TapeExport> job = export_;
        exportThread_ = std::thread([job] {
            while (job->step(kSampleRate)) {
            }
        });
    }
    s.say("exporting " + plan.name);
}

// Once a frame: moves an export along where it is stepped on this thread, and says how it
// ended when it has.
void AppCore::pollExport() {
    if (!export_) return;
    if (exportInPlace_) {
        if (export_->step(kExportFramesPerFrame)) return;
    } else if (!export_->finished()) {
        return;
    }
    if (exportThread_.joinable()) exportThread_.join();
    Studio& s = *studio_;
    if (export_->ok()) {
        exported_ = export_->files();
        const int tracks = int(exported_.size()) - 1;
        char buf[32] = "";
        if (tracks > 0) std::snprintf(buf, sizeof buf, " and %d %s", tracks, tracks == 1 ? "track" : "tracks");
        s.say("exported " + export_->name() + buf, 3.0);
    } else {
        std::fprintf(stderr, "namireel: export: %s\n", export_->error().c_str());
        s.say("could not export: " + export_->error(), 3.0);
    }
    export_.reset();
}

void AppCore::stopExport() {
    if (!export_) return;
    export_->cancel();
    if (exportThread_.joinable()) exportThread_.join();
    else export_->step(1);   // stepped on this thread: let it put its file away
    export_.reset();
}

}  // namespace nr
