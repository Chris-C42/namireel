// SPDX-License-Identifier: GPL-3.0-or-later
// One turn of a stick as one undo step: a value stepped through several places is worked out each
// time from the tape as it was when the turn began, so what it passed over on the way comes back
// when it turns back, and undo takes the whole turn away. The NOTES room's gestures do the same for
// notes; this is the small version for the chord lane, a clip's follow settings, and the clock face.
#pragma once

#include <cstdint>

#include "ui/rooms/studio.h"

namespace nr {

class EditRun {
public:
    // The arrangement to work from: the one the run began with while it is still the same turn of
    // the same thing (`what`) and nothing else has changed the tape, otherwise the tape as it is.
    // A new run is told by fresh().
    const Arrangement& base(Studio& s, int64_t what) {
        const bool ours = base_ && what == what_ &&
                          (committed_ ? s.doc.arrangementRevision() == revision_ : s.doc.project().arrangement == base_);
        fresh_ = !ours;
        if (!ours) {
            base_ = s.doc.project().arrangement;
            what_ = what;
            committed_ = false;
        }
        return *base_;
    }
    bool fresh() const { return fresh_; }
    // The run's state from here on. False when nothing changed.
    bool put(Studio& s, const char* label, ArrangementPtr next) {
        if (!base_ || s.refusedWhileLocked()) return false;
        bool ok = false;
        if (committed_) {
            ok = s.doc.amend(next);
            // Back where it began: amend() has dropped the step.
            if (s.doc.project().arrangement == base_) committed_ = false;
        } else {
            ok = committed_ = s.doc.commit(label, next);
        }
        revision_ = s.doc.arrangementRevision();
        return ok;
    }
    void end() {
        base_.reset();
        committed_ = false;
    }

private:
    ArrangementPtr base_;
    int64_t what_ = 0;
    uint64_t revision_ = 0;
    bool committed_ = false, fresh_ = true;
};

}  // namespace nr
