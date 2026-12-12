// SPDX-License-Identifier: GPL-3.0-or-later
// AppCore's tape shelf: what the tape browser lists, and opening, copying, renaming, and
// deleting tapes.
//
// Anything that changes which tape is open, or moves the open tape's folder, first puts the
// open tape away exactly as "new tape" always did: its save goes to the worker, the tape is
// locked ("saving: one moment") until that has landed, and only then is the change made
// (completeTapeChange). In scripted runs and tests it all happens in the frame that asked.
#include <cstdio>
#include <memory>

#include "app/app_core.h"
#include "model/fs.h"
#include "model/names.h"
#include "model/project_io.h"

namespace nr {

namespace {

std::string projectFile(const TapeShelf& shelf, const std::string& name) {
    return fs::join(shelf.tapeDir(name), kProjectFileName);
}

}  // namespace

// ---- the list ----

// Lengths are read from each tape's project file on the worker: parsing a long tape takes a
// moment, and the list should come up at once. A length already known for a file that has not
// been written since is kept.
struct AppCore::ShelfScan {
    struct Item {
        std::string name, path;
        int64_t savedAt = 0;
        double seconds = 0.0;
    };
    std::vector<Item> items;
};

void AppCore::refreshTapes() {
    std::vector<TapeInfo> list;
    const std::shared_ptr<ShelfScan> scan = std::make_shared<ShelfScan>();
    for (const std::string& name : shelf_.list()) {
        TapeInfo t;
        t.name = name;
        t.open = shelf_.tapeDir(name) == tapeDir_;
        t.savedAt = fs::modifiedTime(projectFile(shelf_, name));
        if (t.open) {
            // The open tape as it is now, saved or not.
            t.seconds = double(contentEndFrames(doc_.arrangement())) / double(kSampleRate);
        } else {
            for (const TapeInfo& old : tapeList_)
                if (old.name == name && old.savedAt == t.savedAt && !old.open) t.seconds = old.seconds;
            if (t.seconds < 0.0) {
                ShelfScan::Item item;
                item.name = name;
                item.path = projectFile(shelf_, name);
                item.savedAt = t.savedAt;
                scan->items.push_back(item);
            }
        }
        list.push_back(t);
    }
    tapeList_.swap(list);
    ++tapesRevision_;
    if (scan->items.empty()) return;
    jobs_.start(
        [scan] {
            for (ShelfScan::Item& item : scan->items) {
                std::string text;
                Project p;
                if (fs::readFile(item.path, &text) && projectFromJson(text, &p) && p.arrangement)
                    item.seconds = double(contentEndFrames(*p.arrangement)) / double(kSampleRate);
            }
        },
        [this, scan] {
            for (const ShelfScan::Item& item : scan->items)
                for (TapeInfo& t : tapeList_)
                    if (t.name == item.name && t.savedAt == item.savedAt && !t.open) t.seconds = item.seconds;
            ++tapesRevision_;
        },
        jobsInPlace());
}

// ---- changing the open tape ----

void AppCore::requestTapeChange(TapeChange what, const std::string& name, const std::string& other) {
    Studio& s = *studio_;
    if (switching_ || printing_ || bouncing_) {
        s.say(printing_ ? "printing: one moment" : (bouncing_ ? "bouncing: one moment" : "saving: one moment"));
        return;
    }
    change_ = what;
    changeName_ = name;
    changeOther_ = other;
    if (jobsInPlace()) {
        // Scripted runs and tests: everything in this frame.
        jobs_.finish();
        if (dirty()) saveNow();
        completeTapeChange();
        return;
    }
    // Live: the open tape goes to the worker to be written, and is locked until that has
    // landed so that the written copy is the whole of it. update() then makes the change.
    switching_ = true;
    switchSaves_ = 0;
    s.tapeLocked = true;
    s.lockedFor = "saving";
}

void AppCore::completeTapeChange() {
    Studio& s = *studio_;
    const TapeChange what = change_;
    change_ = TapeChange::None;
    switch (what) {
    case TapeChange::New:
        startNewTape(shelf_.freeName());
        s.say("new tape " + tapeName_);
        break;
    case TapeChange::Open:
        // Reading the takes happens here, on this thread, as it does when the app starts.
        if (openTapeDir(shelf_.tapeDir(changeName_))) s.say("opened " + tapeName_);
        else s.say("could not open " + changeName_);
        break;
    case TapeChange::Rename: {
        const std::string from = tapeDir_, to = shelf_.tapeDir(changeOther_);
        if (!fs::renameDir(from, to)) {
            s.say("could not rename the tape");
            break;
        }
        doc_.takes().folderMoved(from, to);   // its files are where they were, under a new name
        tapeDir_ = to;
        tapeName_ = changeOther_;
        doc_.setName(tapeName_);
        state_.lastTape = tapeName_;
        shelf_.writeState(state_);
        startSave(false, jobsInPlace());      // the project file carries the name too
        s.say("renamed to " + tapeName_);
        break;
    }
    case TapeChange::Duplicate:
        startCopy(tapeName_);
        break;
    default: break;
    }
    refreshTapes();
}

void AppCore::newTape() { requestTapeChange(TapeChange::New, std::string(), std::string()); }

void AppCore::openTape(const std::string& name) {
    Studio& s = *studio_;
    if (shelf_.tapeDir(name) == tapeDir_) {
        s.say(name + " is open");
        return;
    }
    if (!fs::isFile(projectFile(shelf_, name))) {
        s.say("no tape called " + name);
        refreshTapes();
        return;
    }
    requestTapeChange(TapeChange::Open, name, std::string());
}

// ---- copies ----

void AppCore::startCopy(const std::string& name) {
    const std::string to = shelf_.copyName(name);
    const std::shared_ptr<bool> ok = std::make_shared<bool>(false);
    studio_->say("copying " + name);
    jobs_.start([this, name, to, ok] { *ok = shelf_.copyTape(name, to); },
                [this, name, to, ok] {
                    studio_->say(*ok ? "copied as " + to : "could not copy " + name);
                    refreshTapes();
                },
                jobsInPlace());
}

void AppCore::duplicateTape(const std::string& name) {
    Studio& s = *studio_;
    if (!fs::isFile(projectFile(shelf_, name))) {
        s.say("no tape called " + name);
        refreshTapes();
        return;
    }
    // The open tape is written first, so the copy is of the tape as it is now.
    if (shelf_.tapeDir(name) == tapeDir_) requestTapeChange(TapeChange::Duplicate, name, std::string());
    else startCopy(name);
}

// ---- names ----

bool AppCore::renameTape(const std::string& name, const std::string& newName) {
    Studio& s = *studio_;
    const std::string tidy = tidyName(newName);
    if (tidy.empty()) {
        s.say("a name needs a letter or a number");
        return false;
    }
    if (tidy == name) return true;   // nothing to do, and nothing wrong
    if (shelf_.taken(tidy)) {
        s.say("there is a tape called " + tidy);
        return false;
    }
    if (!fs::isFile(projectFile(shelf_, name))) {
        s.say("no tape called " + name);
        refreshTapes();
        return false;
    }
    if (shelf_.tapeDir(name) == tapeDir_) {
        if (switching_ || printing_ || bouncing_) {
            s.say("one moment");
            return false;
        }
        requestTapeChange(TapeChange::Rename, name, tidy);
        return true;
    }
    if (!fs::renameDir(shelf_.tapeDir(name), shelf_.tapeDir(tidy))) {
        s.say("could not rename the tape");
        return false;
    }
    s.say("renamed to " + tidy);
    refreshTapes();
    return true;
}

bool AppCore::deleteTape(const std::string& name) {
    Studio& s = *studio_;
    if (shelf_.tapeDir(name) == tapeDir_) {
        // The open tape holds work that may not be on storage yet, and something has to be
        // open afterwards: the player opens another first.
        s.say("this tape is open: open another first");
        return false;
    }
    if (!shelf_.moveToTrash(name)) {
        s.say("could not delete " + name);
        refreshTapes();
        return false;
    }
    s.say("deleted " + name + ": it is in trash");
    refreshTapes();
    return true;
}

}  // namespace nr
