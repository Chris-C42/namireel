#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Makes the folder for the SD card of a Brick you give to someone: NamiReel, its demo tapes, and a
welcome by name. It writes only into its own new output folder. Copying that folder's contents to
the card is done by hand, in Explorer (docs/gift-card.md); the tool never touches an SD card.

  python -I tools/gift_card.py --out FOLDER [--name NAME] [--note LINE]... [--note-file FILE]

The output folder, which must be new or empty:

  HOW TO COPY.txt        for whoever copies it: what goes where, and what happens next
  Apps/NamiReel/         the app, from a release archive, checked file by file against the
                         version's MANIFEST as the app's updater checks an update
  NamiReel/              the player's data folder (/mnt/SDCARD/NamiReel/ on the Brick):
    tapes/<name>/        each demo tape (packaging/demo-tapes/<name>/)
    welcome.txt          with --name only: the name on the first line, the note under it

and nothing else: no state.json (so the welcome shows and the first-day tips start fresh), no
lane.txt (so the Brick is on the stable lane), no args.txt, no logs.

Where the app comes from (one of):
  (default)              the newest dist/release/namireel-<version>-brick.tar.gz, which must match
                         its .sha256 beside it
  --archive FILE         another release archive: FILE.sha256 beside it, or --sha256 HEX
  --dist FOLDER          a staged app folder (dist/brick/NamiReel, made by "wsl-build.sh device")

The welcome: --name NAME is the first line of welcome.txt. --note LINE (once per line; --note ""
for a blank line between paragraphs) or --note-file FILE (UTF-8 text) is the note. The tool reads
the text as the app does (src/ui/help/welcome.cpp) and refuses, before writing anything, what the
card would cut short or could not draw: a name longer than 40 characters or too wide for the card,
a note longer than the card's six lines, control characters, and characters the app's font does
not have. Without --name it writes no welcome.txt, and the welcome says "Ahoy there."

  --tapes FOLDER         the demo tapes from another folder; --no-tapes for none
  --check                check everything and say what would be made, writing nothing
"""

import argparse
import datetime
import hashlib
import io
import json
import os
import re
import struct
import sys
import tarfile
import unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)
DEFAULT_RELEASE_DIR = os.path.join(PROJECT, "dist", "release")
DEFAULT_TAPES = os.path.join(PROJECT, "packaging", "demo-tapes")
SHEET_NAME = "HOW TO COPY.txt"

VERSION_RE = re.compile(r"^[0-9]{1,5}(\.[0-9]{1,5}){0,3}$")
ARCHIVE_RE = re.compile(r"^namireel-([0-9.]+)-brick\.tar\.gz$")

# ---- What the app accepts. Each value names the file it must stay in step with. ----

# src/ui/help/welcome_text.h
WELCOME_FILE_BYTES = 4096
NAME_CHARS = 40
NOTE_CHARS = 600
NOTE_ENTRIES = 12
# src/ui/help/welcome.cpp: the text column of the card (kWelcomeX to kWelcomeRight), the greeting
# "Ahoy, <name>." in Font::Light at 56 px (shrunk by kit::fitText, src/ui/kit/draw.cpp, by 0.92 a
# step, at most 8 steps, never once it is 0.55 of the size or less), and the note in Font::Regular
# at 23 px, at most 6 lines with blank ones between paragraphs.
COLUMN_PX = 990.0 - 372.0
GREETING_PX = 56.0
GREETING_FONT = "Barlow-Light.ttf"
NOTE_PX = 23.0
NOTE_FONT = "Barlow-Regular.ttf"
NOTE_LINES = 6
# Widths are measured from the font's advances without kerning, which only narrows Barlow's
# pairs. A line is taken to be this much wider than measured, so the tool never says a text fits
# when the card would cut it.
WIDTH_MARGIN = 1.02
# src/model/names.h (tidyName): a tape's folder name.
TAPE_NAME_CHARS = 24
# src/model/project_io.h (kProjectFormat): the newest project.json this app reads.
PROJECT_FORMAT = 3
# tools/release.py (archive_entries): the app folder's own files. args.txt and lane.txt are the
# player's, and update/ holds only "current" in a fresh folder.
APP_TOP_FILES = ("launch.sh", "config.json", "icon.png", "README.txt", "args-example.txt")
# FAT32 holds no file of 4 GiB or more.
FAT32_MAX_FILE = (4 << 30) - 1
# Explorer copies a path of up to 259 characters.
WINDOWS_MAX_PATH = 259


class Refused(Exception):
    pass


def human_bytes(n):
    if n >= 10 << 20:
        return "%.0f MB" % (n / 1048576.0)
    if n >= 1 << 20:
        return "%.1f MB" % (n / 1048576.0)
    if n >= 1 << 10:
        return "%.0f KB" % (n / 1024.0)
    return "%d bytes" % n


def sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def version_key(v):
    parts = [int(p) for p in v.split(".")]
    return parts + [0] * (4 - len(parts))


def char_name(ch):
    return "%r (U+%04X%s)" % (ch, ord(ch), ", " + unicodedata.name(ch) if unicodedata.name(ch, "") else "")


# ---- The app's font: which characters it has, and how wide they are ----

class Font:
    """Barlow, as the app ships it: the character map (cmap formats 4 and 12) and the advance
    widths (hmtx). Standard library only."""

    def __init__(self, data, label):
        self.label = label
        try:
            self._parse(data)
        except (struct.error, IndexError, KeyError, ValueError):
            raise Refused("%s is not a TrueType font the tool can read" % label)

    def _parse(self, d):
        num = struct.unpack_from(">H", d, 4)[0]
        tables = {}
        for i in range(num):
            tag, _, off, length = struct.unpack_from(">4sIII", d, 12 + 16 * i)
            tables[tag.decode("latin-1")] = (off, length)
        head = tables["head"][0]
        self.units = struct.unpack_from(">H", d, head + 18)[0]
        hhea = tables["hhea"][0]
        n_metrics = struct.unpack_from(">H", d, hhea + 34)[0]
        hmtx = tables["hmtx"][0]
        self.advances = [struct.unpack_from(">H", d, hmtx + 4 * i)[0] for i in range(n_metrics)]
        if not self.units or not self.advances:
            raise ValueError("empty font")
        self.cmap = {}
        cmap = tables["cmap"][0]
        n_sub = struct.unpack_from(">H", d, cmap + 2)[0]
        subs = {}
        for i in range(n_sub):
            plat, enc, off = struct.unpack_from(">HHI", d, cmap + 4 + 8 * i)
            subs[(plat, enc)] = cmap + off
        for key in ((3, 10), (0, 4), (3, 1), (0, 3), (0, 1), (0, 0)):
            if key not in subs:
                continue
            at = subs[key]
            fmt = struct.unpack_from(">H", d, at)[0]
            if fmt == 12:
                groups = struct.unpack_from(">I", d, at + 12)[0]
                for g in range(groups):
                    start, end, glyph = struct.unpack_from(">III", d, at + 16 + 12 * g)
                    for cp in range(start, min(end, 0x10FFFF) + 1):
                        self.cmap[cp] = glyph + cp - start
                break
            if fmt == 4:
                seg = struct.unpack_from(">H", d, at + 6)[0] // 2
                ends = at + 14
                starts = ends + 2 * seg + 2
                deltas = starts + 2 * seg
                ranges = deltas + 2 * seg
                for s in range(seg):
                    end = struct.unpack_from(">H", d, ends + 2 * s)[0]
                    start = struct.unpack_from(">H", d, starts + 2 * s)[0]
                    delta = struct.unpack_from(">h", d, deltas + 2 * s)[0]
                    roff = struct.unpack_from(">H", d, ranges + 2 * s)[0]
                    for cp in range(start, end + 1):
                        if cp == 0xFFFF:
                            continue
                        if roff == 0:
                            glyph = (cp + delta) & 0xFFFF
                        else:
                            ga = ranges + 2 * s + roff + 2 * (cp - start)
                            glyph = struct.unpack_from(">H", d, ga)[0]
                            if glyph:
                                glyph = (glyph + delta) & 0xFFFF
                        if glyph:
                            self.cmap[cp] = glyph
                break
        if not self.cmap:
            raise ValueError("no character map")

    def has(self, ch):
        return ord(ch) in self.cmap

    def advance(self, ch):
        g = self.cmap.get(ord(ch), 0)
        return self.advances[min(g, len(self.advances) - 1)]

    def width(self, text, px):
        return sum(self.advance(ch) for ch in text) * px / self.units * WIDTH_MARGIN


# ---- welcome.txt ----

def parse_welcome(data):
    """src/ui/help/welcome.cpp parseWelcome(), for what this tool writes (valid UTF-8 without
    control characters): (name, note entries). The tool checks that its file reads back so."""
    text = data[:WELCOME_FILE_BYTES].decode("utf-8", "ignore")
    text = text.replace("﻿", "").replace("\t", " ")
    lines = [ln.strip(" ") for ln in re.split(r"\r\n|\r|\n", text)]
    at = 0
    while at < len(lines) and not lines[at]:
        at += 1
    if at == len(lines):
        return "", []
    name = lines[at]
    note = []
    for ln in lines[at + 1:]:
        if not ln:
            if note and note[-1]:
                note.append("")
            continue
        note.append(ln)
    while note and not note[-1]:
        note.pop()
    return name, note


def wrap(font, text, px, width):
    """src/ui/help/welcome.cpp wrapText(): by words, a word too long for a line by characters."""
    lines = []
    line = ""
    for word in text.split(" "):
        if not word:
            continue
        attempt = word if not line else line + " " + word
        if font.width(attempt, px) <= width:
            line = attempt
            continue
        if line:
            lines.append(line)
            line = ""
        while word and font.width(word, px) > width:
            take = len(word)
            while take > 1 and font.width(word[:take], px) > width:
                take -= 1
            lines.append(word[:take])
            word = word[take:]
        line = word
    if line:
        lines.append(line)
    return lines


def greeting_size(font, greeting):
    """The size kit::fitText draws the greeting at, and whether it then fits the column."""
    size = GREETING_PX
    for _ in range(8):
        if font.width(greeting, size) <= COLUMN_PX or size <= GREETING_PX * 0.55:
            break
        size *= 0.92
    return size, font.width(greeting, size) <= COLUMN_PX


def check_characters(text, font, what):
    """Problems with the characters of one line: what the app would drop, or could not draw."""
    problems = []
    seen = set()
    for ch in text:
        if ch in seen:
            continue
        seen.add(ch)
        cat = unicodedata.category(ch)
        if cat == "Cc":
            problems.append("%s holds a control character, %s, which the Brick leaves out" % (what, char_name(ch)))
        elif cat in ("Cf", "Cs", "Co", "Cn", "Zl", "Zp"):
            problems.append("%s holds an invisible or unusual character, %s, which the Brick cannot show"
                            % (what, char_name(ch)))
        elif cat.startswith("M"):
            problems.append("%s holds a mark, %s, that does not combine with the letter before it into one "
                            "letter; the Brick draws letters one by one. Type the letter with its accent "
                            "as one character" % (what, char_name(ch)))
        elif not font.has(ch):
            problems.append("%s holds %s, which the Brick's font (%s) does not have: it would show as a gap"
                            % (what, char_name(ch), font.label))
    return problems


def tidy_line(raw, warnings, what):
    """NFC, tabs as spaces (as the app does), runs of spaces as one, no space at the ends."""
    s = unicodedata.normalize("NFC", raw)
    if s != raw:
        warnings.append("%s was written with accents as separate marks; it is written with each accented "
                        "letter as one character" % what)
    if "\t" in s:
        warnings.append("%s holds a tab, written as a space (the Brick shows a space)" % what)
        s = s.replace("\t", " ")
    return re.sub(" {2,}", " ", s).strip(" ")


def build_welcome(name, note_lines, fonts):
    """welcome.txt's bytes for a name and note, after every check. Returns (data, report lines,
    warnings) or raises Refused with every problem found."""
    problems = []
    warnings = []
    if name is None:
        if note_lines:
            raise Refused("a note needs a name (--name): the first line of welcome.txt is always the name")
        return None, [], []
    light, regular = fonts[GREETING_FONT], fonts[NOTE_FONT]
    if "\n" in name or "\r" in name:
        problems.append("the name is more than one line; give the note with --note or --note-file")
        name = name.replace("\r", " ").replace("\n", " ")
    name = tidy_line(name, warnings, "the name")
    if not name:
        raise Refused("the name is empty")
    problems += check_characters(name, light, "the name")
    if len(name) > NAME_CHARS:
        problems.append("the name has %d characters; the card shows %d at most and cuts the rest to \"...\""
                        % (len(name), NAME_CHARS))
    greeting = "Ahoy, " + name
    if greeting[-1] not in ".!?":
        greeting += "."
    size, fits = greeting_size(light, greeting)
    if not fits:
        problems.append("\"%s\" is too wide for the card, even drawn at its smallest (%.0f px): it would run "
                        "off the right edge. Shorten the name" % (greeting, size))

    # The note: lines, blank runs as one blank line between paragraphs, none at the ends.
    note = []
    for i, raw in enumerate(note_lines or []):
        line = tidy_line(raw, warnings, "note line %d" % (i + 1))
        if not line:
            if note and note[-1]:
                note.append("")
            continue
        problems += check_characters(line, regular, "note line %d" % (i + 1))
        note.append(line)
    while note and not note[-1]:
        note.pop()
    chars = sum(len(n) for n in note)
    if len(note) > NOTE_ENTRIES:
        problems.append("the note has %d lines and blank lines; the Brick reads %d" % (len(note), NOTE_ENTRIES))
    if chars > NOTE_CHARS:
        problems.append("the note has %d characters; the Brick reads %d" % (chars, NOTE_CHARS))
    shown = []
    for para in note:
        if not para:
            if shown:
                shown.append("")
            continue
        shown += wrap(regular, para, NOTE_PX, COLUMN_PX)
    if len(shown) > NOTE_LINES:
        over = shown[NOTE_LINES:]
        problems.append("the note takes %d lines on the card (counting a blank line between paragraphs); it "
                        "shows %d and ends the last with \"...\". Cut about %d words. It would stop after: \"%s\""
                        % (len(shown), NOTE_LINES, max(1, sum(len(l.split()) for l in over)), shown[NOTE_LINES - 1]))
    if problems:
        raise Refused("the welcome:\n  - " + "\n  - ".join(problems))

    data = (name + "\n" + "".join(n + "\n" for n in note)).encode("utf-8")
    if len(data) > WELCOME_FILE_BYTES:
        raise Refused("welcome.txt would be %d bytes; the Brick reads %d" % (len(data), WELCOME_FILE_BYTES))
    if parse_welcome(data) != (name, note):
        raise Refused("welcome.txt would not read back as written (a fault in this tool)")
    report = ["the welcome will say \"%s\"%s" % (greeting, "" if size == GREETING_PX else
                                                  " (drawn smaller to fit: %.0f px of %.0f)" % (size, GREETING_PX))]
    if note:
        report.append("and the note, in %d of the card's %d lines:" % (len(shown), NOTE_LINES))
        report += ["    | " + l for l in shown]
    else:
        report.append("with no note under it")
    return data, report, warnings


def read_note_file(path):
    try:
        with open(path, "rb") as f:
            raw = f.read(1 << 20)
    except OSError as e:
        raise Refused("cannot read the note file: %s" % e)
    if raw[:2] in (b"\xff\xfe", b"\xfe\xff"):
        raise Refused("%s is UTF-16; save it as UTF-8 (in Notepad: Save as, Encoding: UTF-8)" % path)
    try:
        text = raw.decode("utf-8-sig")
    except UnicodeDecodeError as e:
        raise Refused("%s is not UTF-8 text (byte %d); save it as UTF-8 (in Notepad: Save as, Encoding: UTF-8)"
                      % (path, e.start))
    return re.split(r"\r\n|\r|\n", text)


# ---- Names that suit FAT32 and Explorer ----

RESERVED = {"CON", "PRN", "AUX", "NUL"} | {"COM%d" % i for i in range(1, 10)} | {"LPT%d" % i for i in range(1, 10)}


def name_problem(part):
    if not part or part in (".", ".."):
        return "an empty name or a dot"
    bad = [c for c in part if c in '<>:"/\\|?*' or ord(c) < 0x20]
    if bad:
        return "the character %r, which FAT32 and Windows do not allow" % bad[0]
    if part[-1] in ". ":
        return "a dot or a space at its end, which Windows drops"
    if part.split(".")[0].upper().rstrip(" ") in RESERVED:
        return "a name Windows keeps for a device"
    if len(part.encode("utf-16-le")) // 2 > 255:
        return "more than 255 characters"
    return None


def check_layout(paths):
    """Every planned path (relative, '/' between parts): legal names, no two that differ only in
    case in one folder (FAT32 does not tell them apart)."""
    seen = {}
    for p in paths:
        parts = p.split("/")
        for i, part in enumerate(parts):
            why = name_problem(part)
            if why:
                raise Refused("%s: %s" % (p, why))
            parent = "/".join(parts[:i]).casefold()
            key = (parent, part.casefold())
            full = "/".join(parts[:i + 1])
            if key in seen and seen[key] != full:
                raise Refused("%s and %s differ only in case: FAT32 cannot hold both" % (seen[key], full))
            seen[key] = full


# ---- The app: from a release archive or a staged folder ----

def safe_relative(p):
    """src/update/package.cpp safeRelative()."""
    if not p or p[0] == "/" or "\\" in p:
        return False
    parts = p.split("/")
    for i, part in enumerate(parts):
        if part == ".." or (part == "" and i != len(parts) - 1):
            return False
    return True


def verify_manifest(slot):
    """src/update/package.cpp verifyManifest(), over {path in the version's folder: bytes}: every
    file matches its line, every line has its file, run.sh and namireel are listed. Returns the
    number of files checked."""
    if "MANIFEST" not in slot:
        raise Refused("the version has no MANIFEST")
    try:
        text = slot["MANIFEST"].decode("utf-8")
    except UnicodeDecodeError:
        raise Refused("the version's MANIFEST is not UTF-8")
    listed = {}
    for line in text.split("\n"):
        if line.endswith("\r"):
            line = line[:-1]
        if not line:
            continue
        if len(line) < 67 or line[64] != " " or line[65] not in " *":
            raise Refused("the version's MANIFEST has a line that is not \"<sha256>  <path>\": %r" % line)
        path = line[66:]
        if path.startswith("./"):
            path = path[2:]
        if not safe_relative(path) or path == "MANIFEST":
            raise Refused("the version's MANIFEST names a path it may not: %s" % path)
        listed[path] = line[:64].lower()
    if "run.sh" not in listed or "namireel" not in listed:
        raise Refused("the version's MANIFEST does not list run.sh and namireel")
    checked = 0
    for path in sorted(slot):
        if path == "MANIFEST":
            continue
        if path not in listed:
            raise Refused("the version holds a file its MANIFEST does not list: %s" % path)
        if sha256_bytes(slot[path]) != listed[path]:
            raise Refused("a file of the version is not what its MANIFEST says: %s" % path)
        checked += 1
    if checked != len(listed):
        missing = sorted(set(listed) - set(slot))
        raise Refused("the version is missing files its MANIFEST lists: %s" % ", ".join(missing[:5]))
    return checked


class App:
    """The app folder to copy: {path under NamiReel/: bytes}, its version, and where it came from."""

    def __init__(self):
        self.files = {}
        self.version = None
        self.source = ""
        self.source_note = ""
        self.left_out = []
        self.checked = 0
        self.update_url = ""

    def slot(self):
        prefix = "v%s/" % self.version
        return {p[len(prefix):]: b for p, b in self.files.items() if p.startswith(prefix)}


def select_app(found, app, label):
    """Keeps what a fresh app folder holds, as tools/release.py packs it, and checks it."""
    cur = found.get("update/current")
    if cur is None:
        raise Refused("%s has no update/current: it is not a NamiReel app folder" % label)
    version = cur.decode("utf-8", "replace").split("\n")[0].strip()
    if not VERSION_RE.match(version):
        raise Refused("%s: update/current holds %r, not a version" % (label, version))
    app.version = version
    prefix = "v%s/" % version
    for path in sorted(found):
        if path in APP_TOP_FILES or path == "update/current" or path.startswith(prefix):
            app.files[path] = found[path]
        else:
            app.left_out.append(path)
    for must in ("launch.sh", "config.json", prefix + "namireel", prefix + "run.sh", prefix + "MANIFEST"):
        if must not in app.files:
            raise Refused("%s lacks %s" % (label, must))
    for script in ("launch.sh", prefix + "run.sh"):
        if b"\r" in app.files[script]:
            raise Refused("%s: %s has Windows line ends; the Brick's shell cannot run it" % (label, script))
    build = {}
    for line in app.files.get(prefix + "build.txt", b"").decode("utf-8", "replace").splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            build[k.strip()] = v.strip()
    if build.get("version", version) != version:
        raise Refused("%s: %sbuild.txt says version %r" % (label, prefix, build.get("version")))
    app.update_url = build.get("update_url", "")
    app.checked = verify_manifest(app.slot())


def newest_archive(release_dir):
    best = None
    try:
        names = os.listdir(release_dir)
    except OSError:
        names = []
    for n in names:
        m = ARCHIVE_RE.match(n)
        if m and VERSION_RE.match(m.group(1)):
            if best is None or version_key(m.group(1)) > version_key(best[0]):
                best = (m.group(1), n)
    if best is None:
        raise Refused("no release archive (namireel-<version>-brick.tar.gz) in %s; make one with "
                      "\"python -I tools/release.py cut\", or name one with --archive" % release_dir)
    return os.path.join(release_dir, best[1])


def read_archive(path, sha_hex, app):
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError as e:
        raise Refused("cannot read %s: %s" % (path, e))
    sha = sha256_bytes(data)
    if sha_hex is None:
        side = path + ".sha256"
        try:
            with open(side, encoding="utf-8") as f:
                sha_hex = f.read().split()[0]
        except (OSError, IndexError, UnicodeDecodeError):
            raise Refused("%s has no .sha256 beside it to check it against; give --sha256 HEX "
                          "(the SHA-256 from the release page)" % path)
        how = "its .sha256"
    else:
        how = "--sha256"
    if not re.match(r"^[0-9a-fA-F]{64}$", sha_hex or ""):
        raise Refused("%s is not a SHA-256 (64 hex digits)" % how)
    if sha != sha_hex.lower():
        raise Refused("%s is not the file %s names (SHA-256 %s, not %s): a damaged or different download"
                      % (path, how, sha, sha_hex.lower()))
    found = {}
    names = []
    try:
        with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as tar:
            for m in tar.getmembers():
                n = m.name[2:] if m.name.startswith("./") else m.name
                n = n.rstrip("/") if len(n) > 1 else n
                # src/update/package.cpp checkArchiveNames(): under NamiReel/, relative, no "..",
                # files and folders only.
                if not safe_relative(n) or (n != "NamiReel" and not n.startswith("NamiReel/")):
                    raise Refused("the archive holds a path outside NamiReel/: %s" % m.name)
                if not (m.isreg() or m.isdir()):
                    raise Refused("the archive holds something that is neither a file nor a folder: %s" % m.name)
                if n in names:
                    raise Refused("the archive holds %s twice" % n)
                names.append(n)
                if m.isreg():
                    if m.size > FAT32_MAX_FILE:
                        raise Refused("%s is too large for FAT32" % n)
                    found[n[len("NamiReel/"):]] = tar.extractfile(m).read()
    except (tarfile.TarError, OSError, EOFError) as e:
        raise Refused("%s is not a gzip'd tar archive that can be read: %s" % (path, e))
    select_app(found, app, os.path.basename(path))
    if "NamiReel/v" + app.version not in names and not any(n.startswith("NamiReel/v%s/" % app.version) for n in names):
        raise Refused("the archive does not hold NamiReel/v%s/" % app.version)
    m = ARCHIVE_RE.match(os.path.basename(path))
    if m and m.group(1) != app.version:
        raise Refused("%s holds version %s, not %s" % (os.path.basename(path), app.version, m.group(1)))
    app.source = path
    app.source_note = "SHA-256 %s, as %s says" % (sha, how)


def read_dist(folder, app):
    folder = os.path.abspath(folder)
    if not os.path.isdir(folder):
        raise Refused("%s is not a folder" % folder)
    found = {}
    for dirpath, dirnames, filenames in os.walk(folder):
        dirnames.sort()
        for d in dirnames:
            if os.path.islink(os.path.join(dirpath, d)):
                raise Refused("the staged folder holds a link: %s" % os.path.join(dirpath, d))
        for name in sorted(filenames):
            full = os.path.join(dirpath, name)
            if os.path.islink(full) or not os.path.isfile(full):
                raise Refused("the staged folder holds something that is not a file: %s" % full)
            rel = os.path.relpath(full, folder).replace(os.sep, "/")
            if os.path.getsize(full) > FAT32_MAX_FILE:
                raise Refused("%s is too large for FAT32" % rel)
            with open(full, "rb") as f:
                found[rel] = f.read()
    select_app(found, app, folder)
    app.source = folder
    app.source_note = "a staged folder (no SHA-256 to check it against)"


# ---- Demo tapes ----

def tidy_name(name):
    """src/model/names.cpp tidyName()."""
    out = ""
    gap = False
    for ch in name:
        c = ch.lower() if "A" <= ch <= "Z" else ch
        if ("a" <= c <= "z") or ("0" <= c <= "9") or c == "-":
            if gap and out:
                out += " "
            out += c
            gap = False
        else:
            gap = True
    return out[:TAPE_NAME_CHARS].rstrip(" ")


TAKE_RE = re.compile(r"^[0-9]{6,10}\.wav$")


def take_name_ok(name):
    """src/model/take_files.h parseTakeFileName()."""
    if not TAKE_RE.match(name):
        return False
    n = int(name[:-4])
    return 0 < n <= 0xFFFFFFFF and "%06d.wav" % n == name


def walk_json(j, visit):
    if isinstance(j, dict):
        for k, v in j.items():
            visit(k, v)
            walk_json(v, visit)
    elif isinstance(j, list):
        for v in j:
            walk_json(v, visit)


class Tape:
    def __init__(self, name):
        self.name = name
        self.files = {}   # path in the tape's folder: bytes
        self.left_out = []
        self.warnings = []


def read_tape(folder, name, app):
    tape = Tape(name)
    if tidy_name(name) != name:
        raise Refused("the demo tape folder %r is not a name the app gives a tape (lower case letters, digits, "
                      "single spaces and hyphens, at most %d characters): rename it to %r"
                      % (name, TAPE_NAME_CHARS, tidy_name(name) or "something"))
    for dirpath, dirnames, filenames in os.walk(folder):
        dirnames.sort()
        for d in dirnames:
            if os.path.islink(os.path.join(dirpath, d)):
                raise Refused("the demo tape %r holds a link: %s" % (name, d))
        for f in sorted(filenames):
            full = os.path.join(dirpath, f)
            rel = os.path.relpath(full, folder).replace(os.sep, "/")
            if os.path.islink(full) or not os.path.isfile(full):
                raise Refused("the demo tape %r holds something that is not a file: %s" % (name, rel))
            # What the app copies of a tape (src/app/storage.cpp copyTape): project.json and its takes.
            if rel == "project.json" or (rel.startswith("takes/") and take_name_ok(rel[6:])):
                if os.path.getsize(full) > FAT32_MAX_FILE:
                    raise Refused("%s/%s is too large for FAT32" % (name, rel))
                with open(full, "rb") as fh:
                    tape.files[rel] = fh.read()
            else:
                tape.left_out.append(rel)
    if "project.json" not in tape.files:
        raise Refused("the demo tape folder %r has no project.json: it is not a tape" % name)
    try:
        j = json.loads(tape.files["project.json"].decode("utf-8"))
    except (UnicodeDecodeError, ValueError):
        raise Refused("the demo tape %r: project.json is not JSON" % name)
    if not isinstance(j, dict):
        raise Refused("the demo tape %r: project.json is not a JSON object" % name)
    fmt = j.get("format", PROJECT_FORMAT)
    if isinstance(fmt, (int, float)) and not isinstance(fmt, bool) and fmt > PROJECT_FORMAT:
        raise Refused("the demo tape %r is in project format %s; NamiReel %s reads up to %d and would refuse it. "
                      "Make the card with a newer version" % (name, fmt, app.version, PROJECT_FORMAT))
    takes = set()
    samples = set()
    ids = set()

    def visit(k, v):
        if k == "take" and isinstance(v, int) and not isinstance(v, bool) and v > 0:
            takes.add(v)
        elif k == "sample" and isinstance(v, str) and v:
            samples.add(v)
        if isinstance(v, str) and re.match(r"^nami\.[a-z0-9._-]+$", v):
            ids.add(v)

    walk_json(j, visit)
    for t in sorted(takes):
        if "takes/%06d.wav" % t not in tape.files:
            raise Refused("the demo tape %r plays take %d, whose file (takes/%06d.wav) is not there" % (name, t, t))
    program = app.files.get("v%s/namireel" % app.version, b"")
    unknown = sorted(i for i in ids if (i.encode("ascii") + b"\0") not in program)
    if unknown:
        raise Refused("the demo tape %r uses %s, which NamiReel %s does not have (was it made with a newer "
                      "build?)" % (name, ", ".join(unknown), app.version))
    shipped = set()
    prefix = "v%s/assets/samples/" % app.version
    for p in app.files:
        if p.startswith(prefix) and p.lower().endswith(".wav"):
            rest = p[len(prefix):-4]
            if rest.count("/") <= 1:
                shipped.add(rest)
    for s in sorted(samples - shipped):
        tape.warnings.append("the demo tape %r plays the sample %r, which NamiReel %s does not ship: a Brick has "
                             "it only if it is in NamiReel/samples/" % (name, s, app.version))
    return tape


def read_tapes(folder, explicit, app, notes):
    if not os.path.isdir(folder):
        if explicit:
            raise Refused("the demo tapes folder %s does not exist" % folder)
        notes.append("NO DEMO TAPES: %s does not exist, so the card gets none. (--tapes FOLDER names "
                     "another folder; --no-tapes says none are wanted.)" % folder)
        return []
    tapes = []
    for entry in sorted(os.listdir(folder)):
        full = os.path.join(folder, entry)
        if os.path.isdir(full) and not os.path.islink(full):
            tapes.append(read_tape(full, entry, app))
        else:
            notes.append("left out of the demo tapes: %s (not a tape's folder)" % entry)
    if not tapes:
        notes.append("NO DEMO TAPES: %s holds no tape folders, so the card gets none." % folder)
    return tapes


# ---- The output folder ----

def removable_or_root(path):
    """True for the root of a drive, or a folder on a removable drive (an SD card in a reader)."""
    drive, rest = os.path.splitdrive(path)
    if rest.strip("\\/") == "":
        return "the root of a drive"
    if os.name == "nt" and drive:
        try:
            import ctypes
            kind = ctypes.windll.kernel32.GetDriveTypeW(drive + "\\")
        except (ImportError, AttributeError, OSError):
            kind = 0
        if kind == 2:
            return "on a removable drive (an SD card?)"
    return None


def check_out(out):
    out = os.path.abspath(out)
    if os.path.exists(out):
        if not os.path.isdir(out):
            raise Refused("%s exists and is not a folder" % out)
        if os.listdir(out):
            raise Refused("%s is not empty; give a new or empty folder (the tool never writes over anything)" % out)
    why = removable_or_root(out)
    if why:
        raise Refused("%s is %s. The tool never writes to an SD card: make the folder on the PC, then "
                      "copy it to the card in Explorer" % (out, why))
    # The welcome is private: never where git could take it in (dist/ is ignored).
    root = os.path.abspath(PROJECT)
    d = root
    while os.path.dirname(d) != d:
        if os.path.exists(os.path.join(d, ".git")):
            root = d
            break
        d = os.path.dirname(d)
    root = os.path.normcase(root)
    o = os.path.normcase(out)
    dist = os.path.normcase(os.path.join(os.path.abspath(PROJECT), "dist"))
    if (o == root or o.startswith(root + os.sep)) and not o.startswith(dist + os.sep):
        raise Refused("%s is inside the repository, and the welcome is private. Make it outside the repository "
                      "(or under the project's dist/)" % out)
    return out


def sheet_text(app, tapes, welcome, made_on):
    tape_lines = ["      tapes\\%s" % t.name for t in tapes] or ["      (no demo tapes)"]
    lines = [
        "NamiReel for a Brick you give to someone",
        "========================================",
        "",
        "NamiReel %s, made %s by tools/gift_card.py." % (app.version, made_on),
        "",
        "WHAT TO COPY",
        "",
        "Copy the two folders in here, Apps and NamiReel, to the top (the root) of the",
        "Brick's SD card, in Windows Explorer: select both, Copy, open the card's drive,",
        "Paste. This sheet need not go on the card.",
        "",
        "- The card already has an Apps folder (the stock firmware's). Windows asks",
        "  whether to merge the folders: say yes. NamiReel goes in beside the other",
        "  apps; nothing of theirs is replaced.",
        "- Apps\\NamiReel is the app. Copy it whole; leave out nothing.",
        "- NamiReel (at the top of the card) is the player's own folder: tapes,",
        "  samples, and songs go there. It holds:",
    ] + tape_lines + [
        "      welcome.txt   (the name and note the welcome shows)" if welcome else
        "      (no welcome.txt: the welcome says \"Ahoy there.\")",
        "",
        "AFTER COPYING",
        "",
        "1. Eject the card in Windows, put it in the Brick, and switch the Brick on.",
        "2. The stock menu lists a new app only after a restart: switch the Brick off",
        "   and on again once. NamiReel is then in the Apps menu.",
        "3. Do not start NamiReel yet if you want the welcome kept for the new owner:",
        "   it shows only at the first start (see the end of this sheet).",
        "",
        "THE FIRST START",
        "",
        "The welcome comes first%s; A begins. A new, empty tape opens; the demo"
        % (", by name, with the note under it" if welcome else ""),
        "tapes are in Menu (the system sheet), \"tapes\". During the first five starts",
        "the gull offers a short tip now and then.",
        "",
        "WI-FI AND UPDATES",
        "",
        "Wi-Fi is set up in the Brick's own settings, in the stock menu (not in",
        "NamiReel). Once the Brick is on Wi-Fi, NamiReel looks for a newer version each",
        "time it starts and offers it on a card: A installs it, B leaves it for later.",
        "Nothing else needs doing on the card, now or later.",
        "",
        "CHANGING THE NAME OR THE NOTE",
        "",
        "welcome.txt, in the NamiReel folder at the top of the card, is plain text:",
        "the first line is the name, the lines under it the note (a blank line starts",
        "a new paragraph). Edit it in Notepad and save it as UTF-8. Keep the name to",
        "40 characters and the note to what fits six lines on the card; running",
        "tools/gift_card.py again with --name and --note checks that, and makes a",
        "new welcome.txt to copy over the old one. To greet no one by name, delete it.",
        "",
        "The welcome shows only at the first start. If NamiReel has been started on",
        "this card already, delete NamiReel\\state.json as well, and the welcome shows",
        "at the next start. (That also starts the tips again and forgets the",
        "settings changed in the system sheet; tapes are not touched.)",
        "",
    ]
    return "\r\n".join(lines)


def plan(args):
    """Everything checked, nothing written: the app, the tapes, welcome.txt, and the paths."""
    notes = []
    app = App()
    if args.dist:
        read_dist(args.dist, app)
    else:
        archive = args.archive or newest_archive(args.release_dir)
        if args.sha256 and not args.archive:
            raise Refused("--sha256 goes with --archive")
        read_archive(os.path.abspath(archive), args.sha256, app)
    fonts = {}
    for name in (GREETING_FONT, NOTE_FONT):
        data = app.files.get("v%s/assets/fonts/%s" % (app.version, name))
        if data is None:
            raise Refused("NamiReel %s has no assets/fonts/%s to check the welcome against" % (app.version, name))
        fonts[name] = Font(data, name)
    note_lines = None
    if args.note is not None and args.note_file:
        raise Refused("give the note with --note or --note-file, not both")
    if args.note is not None:
        note_lines = args.note
    elif args.note_file:
        note_lines = read_note_file(args.note_file)
    welcome, welcome_report, warnings = build_welcome(args.name, note_lines, fonts)
    tapes = []
    if not args.no_tapes:
        tapes = read_tapes(os.path.abspath(args.tapes or DEFAULT_TAPES), bool(args.tapes), app, notes)
    paths = ["Apps/NamiReel/" + p for p in app.files]
    for t in tapes:
        paths += ["NamiReel/tapes/%s/%s" % (t.name, p) for p in t.files]
        warnings += t.warnings
    if welcome is not None:
        paths.append("NamiReel/welcome.txt")
    paths.append(SHEET_NAME)
    check_layout(paths)
    return app, tapes, welcome, welcome_report, warnings, notes


def write_out(out, app, tapes, welcome):
    """Writes every file, each new (never over another); on any failure removes what it made."""
    made_files = []
    made_dirs = []
    created_out = not os.path.exists(out)

    def mkdirs(d):
        todo = []
        while not os.path.isdir(d):
            todo.append(d)
            d = os.path.dirname(d)
        for x in reversed(todo):
            os.mkdir(x)
            made_dirs.append(x)

    def put(rel, data):
        full = os.path.join(out, *rel.split("/"))
        mkdirs(os.path.dirname(full))
        with open(full, "xb") as f:
            made_files.append(full)
            f.write(data)
        return full

    written = {}
    for p in sorted(app.files):
        written["Apps/NamiReel/" + p] = app.files[p]
    for t in tapes:
        for p in sorted(t.files):
            written["NamiReel/tapes/%s/%s" % (t.name, p)] = t.files[p]
    if welcome is not None:
        written["NamiReel/welcome.txt"] = welcome
    written[SHEET_NAME] = sheet_text(app, tapes, welcome is not None,
                                     datetime.date.today().isoformat()).encode("utf-8")
    longest = max(written, key=len)
    full = os.path.join(out, *longest.split("/"))
    if len(full) > WINDOWS_MAX_PATH:
        raise Refused("%s would be %d characters long; Explorer copies at most %d. Choose a shorter "
                      "output folder" % (full, len(full), WINDOWS_MAX_PATH))
    try:
        mkdirs(out)
        mkdirs(os.path.join(out, "NamiReel"))
        for rel in sorted(written):
            put(rel, written[rel])
        verify_out(out, app, written)
    except BaseException:
        for f in reversed(made_files):
            try:
                os.remove(f)
            except OSError:
                pass
        for d in reversed(made_dirs):
            if d == out and not created_out:
                continue
            try:
                os.rmdir(d)
            except OSError:
                pass
        raise
    return written


def verify_out(out, app, written):
    """Reads back what was written: every file as planned, nothing else, and the version's folder
    against its MANIFEST on the disk, as the updater checks it."""
    on_disk = {}
    for dirpath, dirnames, filenames in os.walk(out):
        for d in dirnames:
            if os.path.islink(os.path.join(dirpath, d)):
                raise Refused("a link appeared in the output: %s" % d)
        for f in filenames:
            full = os.path.join(dirpath, f)
            rel = os.path.relpath(full, out).replace(os.sep, "/")
            if os.path.islink(full):
                raise Refused("a link appeared in the output: %s" % rel)
            with open(full, "rb") as fh:
                on_disk[rel] = fh.read()
    if set(on_disk) != set(written):
        extra = sorted(set(on_disk) ^ set(written))
        raise Refused("the output folder does not hold what was planned: %s" % ", ".join(extra[:5]))
    for rel, data in written.items():
        if on_disk[rel] != data:
            raise Refused("%s did not read back as written" % rel)
    for never in ("NamiReel/state.json", "Apps/NamiReel/lane.txt", "Apps/NamiReel/args.txt"):
        if never in on_disk:
            raise Refused("%s is in the output, and must not be" % never)
    if any(r.startswith("NamiReel/logs/") for r in on_disk):
        raise Refused("logs are in the output, and must not be")
    prefix = "Apps/NamiReel/v%s/" % app.version
    verify_manifest({r[len(prefix):]: b for r, b in on_disk.items() if r.startswith(prefix)})


def main(argv):
    # A name with accents must not stop the tool: a console shows them; a pipe or a file gets UTF-8.
    for stream in (sys.stdout, sys.stderr):
        try:
            if stream.isatty():
                stream.reconfigure(errors="backslashreplace")
            else:
                stream.reconfigure(encoding="utf-8", errors="backslashreplace")
        except (AttributeError, ValueError, OSError):
            pass
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--out", help="the folder to make (new or empty), on the PC")
    p.add_argument("--name", help="the name the welcome greets (the first line of welcome.txt)")
    p.add_argument("--note", action="append", help="a line of the note under the name (repeat for more lines; "
                   "--note \"\" for a blank line between paragraphs)")
    p.add_argument("--note-file", help="the note from a UTF-8 text file")
    src = p.add_mutually_exclusive_group()
    src.add_argument("--archive", help="a release archive (default: the newest in dist/release)")
    src.add_argument("--dist", help="a staged app folder instead of an archive (dist/brick/NamiReel)")
    p.add_argument("--sha256", help="the archive's SHA-256, when no .sha256 file is beside it")
    p.add_argument("--release-dir", default=DEFAULT_RELEASE_DIR, help=argparse.SUPPRESS)
    tp = p.add_mutually_exclusive_group()
    tp.add_argument("--tapes", help="the demo tapes' folder (default: packaging/demo-tapes)")
    tp.add_argument("--no-tapes", action="store_true", help="no demo tapes")
    p.add_argument("--check", action="store_true", help="check everything, write nothing")
    args = p.parse_args(argv)
    if not args.out and not args.check:
        p.error("--out FOLDER is needed (or --check)")
    try:
        out = check_out(args.out) if args.out else None
        app, tapes, welcome, welcome_report, warnings, notes = plan(args)
        print("NamiReel %s from %s" % (app.version, app.source))
        print("  %s; the version's %d files match its MANIFEST" % (app.source_note, app.checked))
        for n in app.left_out:
            print("  left out of the app folder: %s (not part of a fresh app folder)" % n)
        if app.update_url:
            print("  updates: a Brick with this build looks for %s/stable.json at each start" % app.update_url.rstrip("/"))
        else:
            print("  WARNING: this build has no update address: a Brick with it never looks for updates")
        if welcome is None:
            print("welcome.txt: none (no --name). The welcome will say \"Ahoy there.\" To greet by name, run")
            print("  again with --name NAME [--note LINE]..., or add welcome.txt later (see %s)." % SHEET_NAME)
        else:
            print("welcome.txt: " + welcome_report[0])
            for line in welcome_report[1:]:
                print("  " + line)
        print("demo tapes: %s" % (", ".join(t.name for t in tapes) if tapes else "none"))
        for t in tapes:
            for rel in t.left_out:
                print("  left out of %s: %s (not part of a tape)" % (t.name, rel))
        for n in notes:
            print(n)
        for w in warnings:
            print("WARNING: " + w)
        if args.check or out is None:
            print("checked; nothing written (--check)")
            return 0
        written = write_out(out, app, tapes, welcome)
    except Refused as e:
        print("gift_card.py: refused: %s" % e, file=sys.stderr)
        return 1
    except OSError as e:
        print("gift_card.py: %s" % e, file=sys.stderr)
        return 1
    total = sum(len(b) for b in written.values())
    app_files = [r for r in written if r.startswith("Apps/")]
    print()
    print("made %s:" % out)
    print("  %s" % SHEET_NAME)
    print("  Apps%sNamiReel%s   %d files, %s" % (os.sep, os.sep, len(app_files), human_bytes(sum(len(written[r]) for r in app_files))))
    data_files = sorted(r for r in written if r.startswith("NamiReel/"))
    print("  NamiReel%s%s" % (os.sep, "" if data_files else "   (empty)"))
    width = max([len(r) for r in data_files] + [0])
    for r in data_files:
        print("    %-*s  %s" % (width - len("NamiReel/"), r[len("NamiReel/"):].replace("/", os.sep), human_bytes(len(written[r]))))
    print("  total: %d files, %s (%d bytes)" % (len(written), human_bytes(total), total))
    print("No state.json, lane.txt, args.txt, or logs: the welcome shows, the tips start, the Brick is on the")
    print("stable lane. Next: read %s, then copy Apps and NamiReel to the root of the card." % SHEET_NAME)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
