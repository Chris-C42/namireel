#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for tools/gift_card.py, the folder for a given Brick's card. Standard library only; run
by ctest ("gift_card") and by hand:

    python3 -I tests/tools/test_gift_card.py

Each case makes a staged app folder with stand-in programs (and the app's real fonts, which the
welcome is checked against), packs it with tools/release.py's own archive code, and runs the
tool as the owner would, in a temporary folder:

  the layout made (the app, the tapes, welcome.txt, the sheet, and nothing else); the archive's
  SHA-256 and MANIFEST checks; archives that climb out, hold links, or have Windows line ends; a
  staged folder's lane.txt and args.txt left out; the newest archive chosen; the welcome's rules
  (lengths, width on the card, control characters, characters the font lacks, accents written
  as marks, a note file's encodings and line ends, a note without a name); the demo tapes' rules
  (names, project.json, format, modules the program lacks, missing takes, samples not shipped);
  refusals of a full or unsafe output folder; --check writing nothing; and the tool's copies of
  the app's limits against the app's source.
"""

import importlib.util
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(os.path.dirname(HERE))
TOOL = os.path.join(PROJECT, "tools", "gift_card.py")
FONTS = os.path.join(PROJECT, "assets", "fonts")


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


gift = load("gift_card", TOOL)
release = load("release", os.path.join(PROJECT, "tools", "release.py"))


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data if isinstance(data, bytes) else data.encode("utf-8"))


def read(path):
    with open(path, "rb") as f:
        return f.read()


def files_under(root):
    out = set()
    for dirpath, _, filenames in os.walk(root):
        for f in filenames:
            out.add(os.path.relpath(os.path.join(dirpath, f), root).replace(os.sep, "/"))
    return out


def write_manifest(slot):
    lines = []
    for rel in sorted(files_under(slot)):
        if rel != "MANIFEST":
            lines.append("%s  %s\n" % (release.sha256_file(os.path.join(slot, rel)), rel))
    write(os.path.join(slot, "MANIFEST"), "".join(lines))


class Case(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="nr-gift-")
        self.out = os.path.join(self.tmp, "card")

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    # A staged app folder, as packaging/stage.sh makes it, with a stand-in program that names the
    # modules the tapes below use, and the player's lane.txt and args.txt beside it.
    def dist(self, version="0.8.1", ids=(b"nami.tide", b"nami.pocket", b"nami.cove"), tamper=None):
        d = os.path.join(self.tmp, "dist-" + version, "NamiReel")
        s = os.path.join(d, "v" + version)
        write(os.path.join(d, "launch.sh"), "#!/bin/sh\necho launcher\n")
        write(os.path.join(d, "config.json"), '{"label": "NamiReel", "launch": "launch.sh"}\n')
        write(os.path.join(d, "icon.png"), b"\x89PNG icon")
        write(os.path.join(d, "README.txt"), "readme\n")
        write(os.path.join(d, "args-example.txt"), "#--audio-period 128\n")
        write(os.path.join(d, "update", "current"), version + "\n")
        write(os.path.join(d, "lane.txt"), "test\n")
        write(os.path.join(d, "args.txt"), "--audio-period 128\n")
        write(os.path.join(s, "namireel"), b"\x7fELF stand-in\0" + b"\0".join(ids) + b"\0")
        write(os.path.join(s, "run.sh"), "#!/bin/sh\nexec ./namireel\n")
        write(os.path.join(s, "build.txt"), "version=%s\nupdate_url=https://example.invalid/update\n" % version)
        write(os.path.join(s, "cacert.pem"), "certificates\n")
        write(os.path.join(s, "licenses", "NamiReel-GPL-3.0.txt"), "licence\n")
        write(os.path.join(s, "assets", "samples", "01-tine.wav"), b"RIFF tine")
        for f in ("Barlow-Light.ttf", "Barlow-Regular.ttf"):
            write(os.path.join(s, "assets", "fonts", f), read(os.path.join(FONTS, f)))
        write_manifest(s)
        if tamper:
            tamper(s)
        return d

    # The release archive of a staged folder, made by tools/release.py's own code, with its .sha256.
    def archive(self, d, version="0.8.1", where=None):
        where = where or os.path.join(self.tmp, "release")
        os.makedirs(where, exist_ok=True)
        path = os.path.join(where, "namireel-%s-brick.tar.gz" % version)
        release.make_archive(release.archive_entries(d, version), version, path)
        write(path + ".sha256", "%s  %s\n" % (release.sha256_file(path), os.path.basename(path)))
        return path

    # An archive made by hand: (name, bytes, or None for a folder, or ("link", target)).
    def raw_archive(self, entries, name="namireel-0.8.1-brick.tar.gz"):
        path = os.path.join(self.tmp, "raw", name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with tarfile.open(path, "w:gz") as t:
            for n, data in entries:
                info = tarfile.TarInfo(n)
                if data is None:
                    info.type = tarfile.DIRTYPE
                    t.addfile(info)
                elif isinstance(data, tuple):
                    info.type = tarfile.SYMTYPE
                    info.linkname = data[1]
                    t.addfile(info)
                else:
                    info.size = len(data)
                    t.addfile(info, io.BytesIO(data))
        write(path + ".sha256", "%s  %s\n" % (release.sha256_file(path), name))
        return path

    def entries_of(self, d):
        out = []
        for name, full in release.archive_entries(d, "0.8.1"):
            out.append((name, None if full is None else read(full)))
        return out

    def tape(self, name, project=None, takes=(), root=None, extra=None):
        root = root or os.path.join(self.tmp, "tapes")
        t = os.path.join(root, name)
        if project is None:
            project = {"format": 2, "app": "NamiReel", "name": name, "arrangement": {"machine": "nami.pocket", "tracks": [
                {"regions": [{"id": 1, "take": n, "start": 0}]} for n in takes]},
                "sounds": [{"instrument": {"id": "nami.tide"}, "fx": [{"id": "nami.cove"}]}]}
        write(os.path.join(t, "project.json"), json.dumps(project, indent=1))
        for n in takes:
            write(os.path.join(t, "takes", "%06d.wav" % n), b"RIFF take %d" % n)
        for rel, data in (extra or {}).items():
            write(os.path.join(t, rel), data)
        return root

    def run_tool(self, *args):
        env = dict(os.environ, PYTHONIOENCODING="utf-8")
        p = subprocess.run([sys.executable, "-I", TOOL] + list(args), stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           env=env)
        return p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")

    def ok(self, *args):
        rc, out, err = self.run_tool(*args)
        self.assertEqual(rc, 0, "the tool refused:\n" + out + err)
        return out

    def refused(self, *args, says=""):
        rc, out, err = self.run_tool(*args)
        self.assertEqual(rc, 1, "the tool did not refuse:\n" + out + err)
        self.assertIn("refused", err)
        if says:
            self.assertIn(says, err)
        return err


class Layout(Case):
    def test_the_folder_holds_the_app_the_tapes_the_welcome_and_the_sheet_and_nothing_else(self):
        a = self.archive(self.dist())
        tapes = self.tape("driftwood radio", takes=(1, 2), extra={"Thumbs.db": b"junk", "takes/000003.wav.tmp": b"x"})
        self.tape("pier arcade", root=tapes)
        write(os.path.join(tapes, "README.md"), "notes\n")
        out = self.ok("--archive", a, "--tapes", tapes, "--out", self.out, "--name", "Robin",
                      "--note", "Happy days!", "--note", "", "--note", "From all of us.")
        app = ["Apps/NamiReel/" + p for p in ("launch.sh", "config.json", "icon.png", "README.txt",
                                              "args-example.txt", "update/current")]
        slot = ["Apps/NamiReel/v0.8.1/" + p for p in ("namireel", "run.sh", "build.txt", "cacert.pem", "MANIFEST",
                                                     "licenses/NamiReel-GPL-3.0.txt", "assets/samples/01-tine.wav",
                                                     "assets/fonts/Barlow-Light.ttf", "assets/fonts/Barlow-Regular.ttf")]
        data = ["NamiReel/tapes/driftwood radio/project.json", "NamiReel/tapes/driftwood radio/takes/000001.wav",
                "NamiReel/tapes/driftwood radio/takes/000002.wav", "NamiReel/tapes/pier arcade/project.json",
                "NamiReel/welcome.txt"]
        self.assertEqual(files_under(self.out), set(app + slot + data + ["HOW TO COPY.txt"]))
        self.assertEqual(read(os.path.join(self.out, "NamiReel", "welcome.txt")),
                         b"Robin\nHappy days!\n\nFrom all of us.\n")
        # Byte for byte what the archive holds, and the tapes as they were.
        self.assertEqual(read(os.path.join(self.out, "Apps", "NamiReel", "v0.8.1", "namireel")),
                         read(os.path.join(self.tmp, "dist-0.8.1", "NamiReel", "v0.8.1", "namireel")))
        self.assertEqual(read(os.path.join(self.out, "NamiReel", "tapes", "driftwood radio", "takes", "000002.wav")),
                         b"RIFF take 2")
        sheet = read(os.path.join(self.out, "HOW TO COPY.txt")).decode("utf-8")
        self.assertIn("\r\n", sheet)
        for words in ("Apps and NamiReel", "merge", "only after a restart", "Wi-Fi", "welcome.txt", "state.json"):
            self.assertIn(words, sheet)
        self.assertNotIn("Robin", sheet)   # the name is in welcome.txt only
        self.assertIn("left out of driftwood radio: Thumbs.db", out)
        self.assertIn("README.md (not a tape's folder)", out)
        self.assertIn("Ahoy, Robin.", out)
        self.assertIn("/stable.json", out)

    def test_no_name_no_welcome_and_says_how_to_add_one(self):
        a = self.archive(self.dist())
        out = self.ok("--archive", a, "--no-tapes", "--out", self.out)
        self.assertFalse(os.path.exists(os.path.join(self.out, "NamiReel", "welcome.txt")))
        self.assertTrue(os.path.isdir(os.path.join(self.out, "NamiReel")))
        self.assertIn("--name NAME", out)
        self.assertIn("Ahoy there.", out)
        self.assertIn("Ahoy there.", read(os.path.join(self.out, "HOW TO COPY.txt")).decode("utf-8"))

    def test_no_demo_tapes_is_said_plainly_and_the_card_is_still_made(self):
        a = self.archive(self.dist())
        empty = os.path.join(self.tmp, "empty-tapes")
        os.makedirs(empty)
        out = self.ok("--archive", a, "--tapes", empty, "--out", self.out)
        self.assertIn("NO DEMO TAPES", out)
        notes = []
        app = gift.App()
        app.version = "0.8.1"
        self.assertEqual(gift.read_tapes(os.path.join(self.tmp, "not-there"), False, app, notes), [])
        self.assertIn("NO DEMO TAPES", notes[0])
        # A folder named by hand that is not there is a mistake, not "none".
        self.refused("--archive", a, "--tapes", os.path.join(self.tmp, "not-there"), "--out",
                     os.path.join(self.tmp, "card2"), says="does not exist")

    def test_a_staged_folder_leaves_out_the_players_lane_and_args(self):
        d = self.dist()
        out = self.ok("--dist", d, "--no-tapes", "--out", self.out)
        made = files_under(self.out)
        self.assertNotIn("Apps/NamiReel/lane.txt", made)
        self.assertNotIn("Apps/NamiReel/args.txt", made)
        self.assertIn("left out of the app folder: lane.txt", out)

    def test_an_archive_with_lane_txt_or_other_state_in_it_has_them_left_out(self):
        d = self.dist()
        entries = self.entries_of(d) + [("NamiReel/lane.txt", b"test\n"), ("NamiReel/update/skip", b"0.8.2\n"),
                                        ("NamiReel/v0.7.0", None), ("NamiReel/v0.7.0/namireel", b"old")]
        a = self.raw_archive(entries)
        self.ok("--archive", a, "--no-tapes", "--out", self.out)
        made = files_under(self.out)
        self.assertNotIn("Apps/NamiReel/lane.txt", made)
        self.assertNotIn("Apps/NamiReel/update/skip", made)
        self.assertNotIn("Apps/NamiReel/v0.7.0/namireel", made)

    def test_the_newest_archive_is_the_default(self):
        rel = os.path.join(self.tmp, "release")
        for v in ("0.8.1", "0.8.10", "0.8.9"):
            self.archive(self.dist(v), v, rel)
        out = self.ok("--release-dir", rel, "--no-tapes", "--out", self.out)
        self.assertIn("NamiReel 0.8.10 from", out)
        self.assertEqual(read(os.path.join(self.out, "Apps", "NamiReel", "update", "current")), b"0.8.10\n")

    def test_check_writes_nothing(self):
        a = self.archive(self.dist())
        out = self.ok("--archive", a, "--no-tapes", "--check", "--name", "Robin", "--out", self.out)
        self.assertIn("nothing written", out)
        self.assertFalse(os.path.exists(self.out))

    def test_an_empty_output_folder_that_exists_is_used(self):
        a = self.archive(self.dist())
        os.makedirs(self.out)
        self.ok("--archive", a, "--no-tapes", "--out", self.out)
        self.assertIn("Apps", os.listdir(self.out))


class Refusals(Case):
    def test_an_output_folder_that_is_not_empty(self):
        a = self.archive(self.dist())
        write(os.path.join(self.out, "mine.txt"), "keep me")
        self.refused("--archive", a, "--out", self.out, says="not empty")
        self.assertEqual(os.listdir(self.out), ["mine.txt"])
        self.assertEqual(read(os.path.join(self.out, "mine.txt")), b"keep me")

    def test_an_output_folder_in_the_repository_or_at_a_drive_root(self):
        a = self.archive(self.dist())
        inside = os.path.join(PROJECT, "packaging", "gift-test-never-made")
        self.refused("--archive", a, "--out", inside, says="inside the repository")
        self.assertFalse(os.path.exists(inside))
        self.assertTrue(gift.removable_or_root(os.path.abspath(os.sep)))
        self.assertFalse(gift.removable_or_root(self.out))

    def test_an_archive_that_does_not_match_its_sha256(self):
        a = self.archive(self.dist())
        write(a + ".sha256", "%s  x\n" % ("0" * 64))
        self.refused("--archive", a, "--out", self.out, says="not the file its .sha256 names")
        self.assertFalse(os.path.exists(self.out))

    def test_an_archive_without_a_sha256_unless_one_is_given(self):
        a = self.archive(self.dist())
        sha = read(a + ".sha256").split()[0].decode()
        os.remove(a + ".sha256")
        self.refused("--archive", a, "--out", self.out, says="--sha256")
        self.refused("--archive", a, "--sha256", "f" * 64, "--out", self.out, says="damaged or different")
        self.ok("--archive", a, "--sha256", sha, "--no-tapes", "--out", self.out)

    def test_a_file_that_does_not_match_the_manifest(self):
        def change(s):
            write(os.path.join(s, "cacert.pem"), "other certificates\n")
        self.refused("--archive", self.archive(self.dist(tamper=change)), "--out", self.out,
                     says="not what its MANIFEST says: cacert.pem")

    def test_a_file_the_manifest_does_not_list(self):
        def add(s):
            write(os.path.join(s, "assets", "extra.txt"), "extra\n")
        self.refused("--archive", self.archive(self.dist(tamper=add)), "--out", self.out,
                     says="does not list: assets/extra.txt")

    def test_a_file_the_manifest_lists_that_is_missing(self):
        def drop(s):
            os.remove(os.path.join(s, "licenses", "NamiReel-GPL-3.0.txt"))
        self.refused("--archive", self.archive(self.dist(tamper=drop)), "--out", self.out,
                     says="missing files its MANIFEST lists")

    def test_a_manifest_without_the_program(self):
        def strip(s):
            m = read(os.path.join(s, "MANIFEST")).decode()
            write(os.path.join(s, "MANIFEST"), "".join(l + "\n" for l in m.splitlines() if not l.endswith("  namireel")))
        self.refused("--archive", self.archive(self.dist(tamper=strip)), "--out", self.out, says="run.sh and namireel")

    def test_archives_that_climb_out_or_hold_links(self):
        base = self.entries_of(self.dist())
        a = self.raw_archive(base + [("NamiReel/../../NamiReel/state.json", b"{}")])
        self.refused("--archive", a, "--out", self.out, says="outside NamiReel/")
        a = self.raw_archive(base + [("Other/file", b"x")])
        self.refused("--archive", a, "--out", self.out, says="outside NamiReel/")
        a = self.raw_archive(base + [("NamiReel/v0.8.1/assets/link", ("link", "/etc/passwd"))])
        self.refused("--archive", a, "--out", self.out, says="neither a file nor a folder")
        self.assertFalse(os.path.exists(self.out))

    def test_a_launcher_with_windows_line_ends(self):
        entries = [(n, b"#!/bin/sh\r\necho launcher\r\n" if n == "NamiReel/launch.sh" else d)
                   for n, d in self.entries_of(self.dist())]
        self.refused("--archive", self.raw_archive(entries), "--out", self.out, says="Windows line ends")

    def test_an_archive_named_for_another_version(self):
        a = self.raw_archive(self.entries_of(self.dist()), name="namireel-0.8.2-brick.tar.gz")
        self.refused("--archive", a, "--out", self.out, says="holds version 0.8.1, not 0.8.2")


class Welcome(Case):
    def setUp(self):
        super().setUp()
        self.a = self.archive(self.dist())

    def welcome(self, *args):
        self.ok("--archive", self.a, "--no-tapes", "--out", self.out, *args)
        return read(os.path.join(self.out, "NamiReel", "welcome.txt"))

    def bad(self, says, *args):
        err = self.refused("--archive", self.a, "--no-tapes", "--out", self.out, *args, says=says)
        self.assertFalse(os.path.exists(self.out))
        return err

    def test_names_up_to_forty_characters(self):
        self.assertEqual(self.welcome("--name", "  Robin  "), b"Robin\n")
        shutil.rmtree(self.out)
        name = "Robin Ashley-Harbourmaster of the Seas II"[:40]
        self.assertEqual(self.welcome("--name", name), name.encode() + b"\n")
        shutil.rmtree(self.out)
        self.bad("41 characters", "--name", "R" + "obin" * 10)

    def test_a_name_too_wide_for_the_card(self):
        self.bad("too wide for the card", "--name", "W" * 40)

    def test_accents_are_fine_and_marks_are_composed(self):
        self.assertEqual(self.welcome("--name", "Zoë"), "Zoë\n".encode("utf-8"))
        shutil.rmtree(self.out)
        out = self.ok("--archive", self.a, "--no-tapes", "--out", self.out, "--name", "Zoë")
        self.assertEqual(read(os.path.join(self.out, "NamiReel", "welcome.txt")), "Zoë\n".encode("utf-8"))
        self.assertIn("one character", out)
        shutil.rmtree(self.out)
        self.bad("draws letters one by one", "--name", "Robíx́")

    def test_characters_the_font_has_not_or_the_app_drops(self):
        self.bad("does not have", "--name", "Robin \U0001F600")
        self.bad("does not have", "--name", "ロビン")
        self.bad("control character", "--name", "Rob\x07in")
        self.bad("invisible", "--name", "Rob​in")
        self.bad("more than one line", "--name", "Robin\nHappy days")
        self.bad("is empty", "--name", "   ")

    def test_a_note_needs_a_name_and_fits_six_lines(self):
        self.bad("needs a name", "--note", "Happy days")
        six = ["Happy days, and a good year!"] * 6
        self.assertEqual(self.welcome("--name", "Robin", *sum((["--note", l] for l in six), [])),
                         ("Robin\n" + "".join(l + "\n" for l in six)).encode())
        shutil.rmtree(self.out)
        err = self.bad("takes 7 lines", "--name", "Robin", *sum((["--note", l] for l in six + ["one more"]), []))
        self.assertIn("Cut about", err)
        # Blank lines between paragraphs count; a run of them counts as one.
        self.bad("takes 7 lines", "--name", "Robin", "--note", "a", "--note", "", "--note", "b", "--note", "",
                 "--note", "", "--note", "c", "--note", "", "--note", "d")
        # A long paragraph wraps.
        self.bad("takes", "--name", "Robin", "--note", " ".join(["harbour"] * 80))

    def test_a_note_file_utf8_with_or_without_a_mark_any_line_ends(self):
        nf = os.path.join(self.tmp, "note.txt")
        write(nf, b"\xef\xbb\xbf\r\nHappy  days!\r\n\r\n\r\n\tFrom   all of us.\r\n\r\n")
        out = self.ok("--archive", self.a, "--no-tapes", "--out", self.out, "--name", "Robin", "--note-file", nf)
        self.assertEqual(read(os.path.join(self.out, "NamiReel", "welcome.txt")),
                         b"Robin\nHappy days!\n\nFrom all of us.\n")
        self.assertIn("tab", out)
        shutil.rmtree(self.out)
        write(nf, "Happy days!".encode("utf-16"))
        self.bad("UTF-16", "--name", "Robin", "--note-file", nf)
        write(nf, b"Happy d\xe4ys!")   # Latin-1, not UTF-8
        self.bad("not UTF-8", "--name", "Robin", "--note-file", nf)
        self.bad("not both", "--name", "Robin", "--note-file", nf, "--note", "x")

    def test_what_is_written_reads_back_as_the_app_reads_it(self):
        data = b"Robin\nline one\n\nline two\n"
        self.assertEqual(gift.parse_welcome(data), ("Robin", ["line one", "", "line two"]))
        self.assertEqual(gift.parse_welcome(b"\xef\xbb\xbf\r\n\r\nRobin \r\n\r\n\r\nx\r\n\r\n"), ("Robin", ["x"]))
        self.assertEqual(gift.parse_welcome(b""), ("", []))

    def test_the_font_is_read(self):
        f = gift.Font(read(os.path.join(FONTS, "Barlow-Regular.ttf")), "Barlow-Regular.ttf")
        for ch in "aZ09.,!?'éëßñåł€":
            self.assertTrue(f.has(ch), ch)
        self.assertFalse(f.has("\U0001F600"))
        self.assertGreater(f.width("WWW", 23), f.width("iii", 23))
        self.assertGreater(f.width("Ahoy, Robin.", 56), 200)
        self.assertLess(f.width("Ahoy, Robin.", 56), 400)


class Tapes(Case):
    def setUp(self):
        super().setUp()
        self.a = self.archive(self.dist())

    def test_tape_names_the_app_would_give(self):
        err = self.refused("--archive", self.a, "--tapes", self.tape("Driftwood Radio"), "--out", self.out,
                           says="rename it to 'driftwood radio'")
        self.assertFalse(os.path.exists(self.out))
        self.assertTrue(err)

    def test_a_folder_without_project_json(self):
        root = os.path.join(self.tmp, "tapes")
        write(os.path.join(root, "pier arcade", "notes.txt"), "x")
        self.refused("--archive", self.a, "--tapes", root, "--out", self.out, says="no project.json")

    def test_a_newer_format_a_module_the_program_lacks_a_missing_take(self):
        self.refused("--archive", self.a, "--tapes", self.tape("pier arcade", project={"format": 4}), "--out",
                     self.out, says="project format 4")
        shutil.rmtree(os.path.join(self.tmp, "tapes"))
        self.refused("--archive", self.a, "--tapes", self.tape("pier arcade", project={
            "format": 3, "sounds": [{"instrument": {"id": "nami.lantern"}}]}), "--out", self.out, says="nami.lantern")
        shutil.rmtree(os.path.join(self.tmp, "tapes"))
        root = self.tape("pier arcade", takes=(1, 2))
        os.remove(os.path.join(root, "pier arcade", "takes", "000002.wav"))
        self.refused("--archive", self.a, "--tapes", root, "--out", self.out, says="plays take 2")

    def test_a_sample_the_app_does_not_ship_is_a_warning(self):
        root = self.tape("pier arcade", project={"format": 3, "sounds": [
            {"instrument": {"id": "nami.tide", "sample": "01-tine"}}, {"instrument": {"id": "nami.tide", "sample": "my voice"}}]})
        out = self.ok("--archive", self.a, "--tapes", root, "--out", self.out)
        self.assertIn("WARNING", out)
        self.assertIn("'my voice'", out)
        self.assertNotIn("'01-tine'", out)


class InStep(unittest.TestCase):
    """The tool's copies of the app's limits, against the app's source."""

    def source(self, rel):
        with open(os.path.join(PROJECT, rel), encoding="utf-8") as f:
            return f.read()

    def number(self, text, name):
        m = re.search(r"\b%s\s*=\s*([0-9.]+)f?\s*[;,]" % re.escape(name), text)
        self.assertIsNotNone(m, name)
        return float(m.group(1))

    def test_limits(self):
        wt = self.source("src/ui/help/welcome_text.h")
        self.assertEqual(self.number(wt, "kWelcomeFileBytes"), gift.WELCOME_FILE_BYTES)
        self.assertEqual(self.number(wt, "kWelcomeNameChars"), gift.NAME_CHARS)
        self.assertEqual(self.number(wt, "kWelcomeNoteChars"), gift.NOTE_CHARS)
        self.assertEqual(self.number(wt, "kWelcomeNoteLines"), gift.NOTE_ENTRIES)
        wc = self.source("src/ui/help/welcome.cpp")
        self.assertEqual(self.number(wc, "kWelcomeRight") - self.number(wc, "kWelcomeX"), gift.COLUMN_PX)
        self.assertIn("fitText(c, x, 150.f, hello_, Font::Light, %d.f, w" % gift.GREETING_PX, wc)
        self.assertIn("noteLines(c, text_, w, %d.f, %d)" % (gift.NOTE_PX, gift.NOTE_LINES), wc)
        self.assertIn('"Ahoy, " + text_.name', wc)
        draw = self.source("src/ui/kit/draw.cpp")
        self.assertIn("for (int i = 0; i < 8; ++i)", draw)
        self.assertIn("sz <= size * 0.55f", draw)
        self.assertIn("sz *= 0.92f", draw)
        canvas = self.source("src/platform/gl_canvas.cpp")
        self.assertIn('"Barlow-Light.ttf", "Barlow-Regular.ttf"', canvas)
        self.assertEqual(self.number(self.source("src/model/project_io.h"), "kProjectFormat"), gift.PROJECT_FORMAT)
        self.assertIn("int maxLength = %d" % gift.TAPE_NAME_CHARS, self.source("src/model/names.h"))
        self.assertIn('keep_top = {"launch.sh", "config.json", "icon.png", "README.txt", "args-example.txt"}',
                      self.source("tools/release.py"))


if __name__ == "__main__":
    unittest.main(verbosity=2)
