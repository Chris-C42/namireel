#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds the NamiReel guide: a static site, and the printed card's page.

    python3 guide/build.py --shots DIR --out DIR [--url https://...]

--shots   the PNG screenshots the guide scripts took (scripts/guide/*.nrs; wsl-build.sh guide)
--out     where the site goes (dist/guide/site)
--url     the guide's own address, for the card and the footer (the QR code slot); optional
--data    the scripts' data folders, whose tapes the steps' `check` lines are checked against
          (default: data beside --shots, as wsl-build.sh guide leaves them)

Standard library only. Screenshots are made smaller with ImageMagick's `convert` when it is
there (the trimui-dev distro has it); without it they are copied as they are.

Content: guide/content/*.txt (recipes; the format is in guide/README.md), guide/maps.json (the
control maps), guide/brick.json (the drawn Brick). Every link is relative, nothing is fetched
from anywhere else, and every page reads without JavaScript.
"""

import argparse
import html
import json
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)
sys.path.insert(0, HERE)

import brick  # noqa: E402
import gull  # noqa: E402
import qr  # noqa: E402
import qr_check  # noqa: E402

SPEC = brick.load()
COLOURS = SPEC["colours"]
TASKS = [
    ("play", "Play", "Keys, pads, chords, and finding your way."),
    ("record", "Record", "Notes and sound onto the tape: live, a step at a time, or from the microphone."),
    ("beats", "Beats", "Drums and patterns."),
    ("sounds", "Sounds", "Instruments, patches, and effects."),
    ("tape", "Tape", "The tape itself: tempo, loops, copying, the machine."),
    ("finish", "Finish", "Mixing, space, and taking the song away."),
]


def esc(s):
    return html.escape(s, quote=True)


# ---------------------------------------------------------------------------------------
# Key chips: how the guide writes a button's name in running text. The five buttons the
# Brick prints no words on (Menu, Select, Start, F1, F2) always come with their shape.
# ---------------------------------------------------------------------------------------

def chip_icon(name):
    n = name.lower()
    ink = brick.INK
    if n == "select":
        return ('<svg viewBox="0 0 20 20" class="ki"><circle cx="10" cy="10" r="8.6" fill="#E9E5DE" stroke="%s" stroke-width="1.4"/>'
                '<rect x="6.6" y="6.6" width="6.8" height="6.8" rx="1.5" fill="none" stroke="%s" stroke-width="1.4"/></svg>') % (ink, ink)
    if n == "start":
        return ('<svg viewBox="0 0 20 20" class="ki"><circle cx="10" cy="10" r="8.6" fill="#E9E5DE" stroke="%s" stroke-width="1.4"/>'
                '<path d="M7.6 6 L 14 10 L 7.6 14 Z" fill="%s"/></svg>') % (ink, ink)
    if n == "menu":
        return ('<svg viewBox="0 0 20 20" class="ki"><circle cx="10" cy="10" r="8.6" fill="#E9E5DE" stroke="%s" stroke-width="1.4"/>'
                '<circle cx="10" cy="7.2" r="1.7" fill="%s"/><circle cx="7.4" cy="11.8" r="1.7" fill="%s"/><circle cx="12.6" cy="11.8" r="1.7" fill="%s"/></svg>') % (ink, ink, ink, ink)
    if n in ("f1", "f2"):
        lit = 0 if n == "f1" else 1
        out = '<svg viewBox="0 0 30 20" class="ki ki-wide">'
        for i in range(2):
            fill = ink if i == lit else "#E9E5DE"
            out += '<rect x="%s" y="7" width="12" height="6" rx="3" fill="%s" stroke="%s" stroke-width="1.3"/>' % (2 + i * 14, fill, ink)
        return out + "</svg>"
    if n in ("up", "down", "left", "right"):
        rects = {"up": (7, 1.5, 6, 7), "down": (7, 11.5, 6, 7), "left": (1.5, 7, 7, 6), "right": (11.5, 7, 7, 6)}
        x, y, w, h = rects[n]
        return ('<svg viewBox="0 0 20 20" class="ki"><path d="M7 1.5H13V7H18.5V13H13V18.5H7V13H1.5V7H7Z" fill="#E9E5DE" stroke="%s" stroke-width="1.3" stroke-linejoin="round"/>'
                '<rect x="%s" y="%s" width="%s" height="%s" fill="%s"/></svg>') % (ink, x, y, w, h, ink)
    return ""


def key_chip(name):
    """[A] -> a chip. Names: A B X Y, Up Down Left Right, L1 R1 L2 R2 L3 R3, Start Select Menu F1 F2."""
    n = name.strip()
    low = n.lower()
    icon = chip_icon(low)
    label = {"up": "Up", "down": "Down", "left": "Left", "right": "Right"}.get(low, n)
    cls = "key"
    if low in ("a", "b", "x", "y"):
        cls += " key-face"
    elif low in ("l1", "r1", "l2", "r2"):
        cls += " key-shoulder"
    elif low in ("l3", "r3"):
        cls += " key-click"
    if icon:
        cls += " key-icon"
        return '<span class="%s">%s<span>%s</span></span>' % (cls, icon, esc(label))
    return '<span class="%s">%s</span>' % (cls, esc(label))


def inline(text):
    """Running text: **bold**, [Key] chips, {colour:words} colour chips. Everything else escaped."""
    out = []
    pos = 0
    # A chip keeps the punctuation after it on its line ("[R1]:" never leaves the colon alone).
    pattern = re.compile(r"\*\*(.+?)\*\*|\[([A-Za-z0-9 ]{1,8})\]([.,:;)]?)|\{(blue|green|white|orange):([^}]+)\}")
    for m in pattern.finditer(text):
        out.append(esc(text[pos:m.start()]))
        if m.group(1) is not None:
            out.append("<strong>%s</strong>" % esc(m.group(1)))
        elif m.group(2) is not None:
            chip = key_chip(m.group(2))
            out.append('<span class="nb">%s%s</span>' % (chip, esc(m.group(3))) if m.group(3) else chip)
        else:
            out.append('<span class="cchip c-%s">%s</span>' % (m.group(4), esc(m.group(5))))
        pos = m.end()
    out.append(esc(text[pos:]))
    return "".join(out)


def plain(text):
    """The same text without markup, for search and titles."""
    text = re.sub(r"\*\*(.+?)\*\*", r"\1", text)
    text = re.sub(r"\[([A-Za-z0-9 ]{1,8})\]", r"\1", text)
    text = re.sub(r"\{(?:blue|green|white|orange):([^}]+)\}", r"\1", text)
    return text


# ---------------------------------------------------------------------------------------
# Recipes: guide/content/*.txt
# ---------------------------------------------------------------------------------------

def parse_content(path):
    """A content file: page settings, then recipes ("== id | title | task") with steps ("- ")."""
    page = {"id": os.path.splitext(os.path.basename(path))[0], "title": "", "lede": "", "recipes": []}
    recipe = None
    step = None
    with open(path, encoding="utf-8") as f:
        lines = f.read().split("\n")
    for raw in lines:
        if raw.startswith("#") or not raw.strip():
            continue
        if raw.startswith("== "):
            parts = [p.strip() for p in raw[3:].split("|")]
            recipe = {"id": parts[0], "title": parts[1], "task": parts[2] if len(parts) > 2 else "",
                      "intro": "", "steps": [], "after_title": "", "after": []}
            page["recipes"].append(recipe)
            step = None
            continue
        if raw.startswith("after ") and recipe is not None:
            # After the steps: a box of things done away from the Brick ("after On a computer"),
            # its lines "+ item" a numbered list.
            recipe["after_title"] = raw[6:].strip()
            step = None
            recipe["in_after"] = True
            continue
        if raw.startswith("+ ") and recipe is not None and recipe.get("in_after"):
            recipe["after"].append(raw[2:].strip())
            continue
        if raw.startswith("- "):
            step = {"shot": "", "press": "", "gesture": "", "do": "", "why": "", "check": []}
            recipe["steps"].append(step)
            raw = "  " + raw[2:]
        if raw.startswith("  ") and step is not None:
            key, _, value = raw.strip().partition(" ")
            if key == "check":
                step["check"].append(value.strip())
            elif key in step:
                step[key] = (step[key] + " " + value).strip() if step[key] and key in ("do", "why") else value
            else:
                raise SystemExit("%s: unknown step field %r" % (path, key))
            continue
        if recipe is None:
            key, _, value = raw.partition(" ")
            if key in ("page", "title", "lede"):
                page["id" if key == "page" else key] = value.strip()
                continue
        if recipe is not None and step is None:
            recipe["intro"] = (recipe["intro"] + " " + raw.strip()).strip()
            continue
        raise SystemExit("%s: cannot read the line %r" % (path, raw))
    for r in page["recipes"]:
        r["after_html"] = ("<ol>%s</ol>" % "".join("<li>%s</li>" % inline(t) for t in r["after"])) if r["after"] else ""
    return page


def parse_press(spec_text):
    """The step's press line -> the drawing's lit controls, stick arrows, slider, and gestures.

    Tokens: a control id (a, menu, l1, up ...), with ":held" (a layer held while pressing),
    ":hold" (a press held half a second or more), ":xN" (pressed N times), "=colour"; stick moves
    as ls:up, rs:left, ls:flick-up; the slider as slider:play or slider:edit.
    """
    lit, sticks, slider, counts = {}, {}, None, {}
    for tok in spec_text.split():
        colour = None
        if "=" in tok:
            tok, colour = tok.split("=", 1)
        name, _, mod = tok.partition(":")
        name = name.lower()
        if name in ("ls", "rs"):
            sticks.setdefault(name, [])
            if mod and mod not in sticks[name]:
                sticks[name].append(mod)
            continue
        if name == "slider":
            slider = mod or None
            lit["slider"] = {"colour": colour or "ink", "how": "tap"}
            continue
        if name not in SPEC["by_id"]:
            raise SystemExit("unknown control in a press line: %r" % name)
        st = lit.get(name, {"colour": colour or "ink", "how": "tap"})
        if mod in ("held", "hold"):
            st["how"] = mod
            st["word"] = "hold"
        elif mod.startswith("x") and mod[1:].isdigit():
            counts[name] = int(mod[1:])
        lit[name] = st
    return lit, sticks, slider, counts


def count_badges(counts):
    """A small "x6" by a control pressed several times."""
    out = []
    for cid, n in counts.items():
        c = SPEC["by_id"][cid]
        if c.get("view") == "shoulders":
            continue
        cx, cy, r = brick.control_centre(SPEC, c)
        x, y = cx + r + 1.2, cy - r - 0.6
        out.append('<g class="bk-count"><rect x="%s" y="%s" width="6.4" height="3.6" rx="1.8" fill="%s"/>'
                   '<text x="%s" y="%s" font-size="2.5" font-weight="600" text-anchor="middle" fill="%s">&#215;%d</text></g>' % (
                       brick.fmt(x), brick.fmt(y - 2.6), brick.INK, brick.fmt(x + 3.2), brick.fmt(y), brick.PAPER, n))
    return "".join(out)


def shoulder_counts(counts):
    out = []
    v = SPEC["shoulder_view"]
    for cid, n in counts.items():
        c = SPEC["by_id"][cid]
        if c.get("view") != "shoulders":
            continue
        top = -(v["depth"] + 7.0)
        x = c["x"] + c["w"] / 2
        out.append('<text x="%s" y="%s" font-size="2.8" font-weight="600" text-anchor="middle" fill="%s">&#215;%d</text>' % (
            brick.fmt(x), brick.fmt(top + v["depth"] - v["front_depth"] - 1.4), brick.INK, n))
    return "".join(out)


# ---------------------------------------------------------------------------------------
# Checks: each run ended where the words say
# ---------------------------------------------------------------------------------------
# The words name what to stop at ("press Down until crate dust is highlighted"); the script
# presses a fixed number of times. A step's `check` line says what the tape the script's run
# left must hold, so a patch, sample, or module added earlier in a list stops the build instead of
# quietly loading something else (guide/README.md, "A recipe"). Each module page's script is
# checked the same way: the tape it left must hold that module.

def load_tape(data, script):
    """The tape a guide script's run left open, and that run's data folder."""
    folder = os.path.join(data, script)
    try:
        with open(os.path.join(folder, "state.json"), encoding="utf-8") as f:
            name = json.load(f)["lastTape"]
        with open(os.path.join(folder, "tapes", name, "project.json"), encoding="utf-8") as f:
            return json.load(f), folder
    except (OSError, KeyError, ValueError) as e:
        raise SystemExit("guide: no tape left by the run of %s in %s (%s); run wsl-build.sh guide %s" % (script, data, e, script))


def sound_slots(sound):
    fx = (sound.get("fx") or []) + [{}, {}]
    return {"instrument": sound.get("instrument") or {}, "fx1": fx[0] or {}, "fx2": fx[1] or {},
            "mod-a": sound.get("mod") or {}, "mod-b": sound.get("modB") or {}}


def check_step(spec, project, folder, module_ids):
    """One check line against a tape: None if it holds, else what is wrong.

    track N patch NAME          the track's sound came from the patch NAME (or was renamed to it)
    track N SLOT MODULE         SLOT is instrument, fx1, fx2, mod-a, or mod-b; MODULE as the guide names it
    track N slot K NAME         the track's quick slot K holds the patch NAME
    track N sample NAME         Drift's sample, or a kit's pad 1; "recorded": one this run recorded
    machine MODULE              the tape's machine
    """
    w = spec.split()
    if len(w) >= 2 and w[0] == "machine":
        want = " ".join(w[1:])
        got = project["arrangement"].get("machine", "")
        return None if module_ids.get(want.lower()) == got else "the machine is %r, not %s" % (got, want)
    if len(w) < 4 or w[0] != "track" or not w[1].isdigit() or not 1 <= int(w[1]) <= len(project["sounds"]):
        raise SystemExit("guide: cannot read the check %r" % spec)
    n, what, want = int(w[1]), w[2], " ".join(w[3:])
    sound = project["sounds"][n - 1]
    if what == "patch":
        got = sound.get("name", "")
        return None if got == want else "track %d's sound is %r, not %r" % (n, got, want)
    if what == "slot":
        k, _, name = want.partition(" ")
        row = sound.get("quick") or []
        held = row[int(k) - 1] if k.isdigit() and 1 <= int(k) <= len(row) else None
        got = (held or {}).get("name", "")
        return None if got == name else "track %d's slot %s is %r, not %r" % (n, k, got, name)
    if what in ("instrument", "fx1", "fx2", "mod-a", "mod-b"):
        if want.lower() not in module_ids:
            raise SystemExit("guide: no module named %r (check %r)" % (want, spec))
        got = sound_slots(sound)[what].get("id", "")
        return None if got == module_ids[want.lower()] else "track %d's %s is %r, not %s" % (n, what, got, want)
    if what == "sample":
        ins = sound.get("instrument") or {}
        kit = ins.get("kit")
        got = kit["pads"][0].get("sample", "") if kit else ins.get("sample", "")
        if want == "recorded":
            ok = bool(got) and os.path.isfile(os.path.join(folder, "samples", got + ".wav"))
            return None if ok else "track %d's sample is %r, not one the run recorded" % (n, got)
        return None if got == want else "track %d's sample is %r, not %r" % (n, got, want)
    raise SystemExit("guide: cannot read the check %r" % spec)


def check_runs(pages, mdoc, data):
    """Every step's checks and every module page's tape; the build stops on any failure."""
    module_ids = {}
    for m in mdoc["modules"]:
        module_ids[m["name"].lower()] = m["module"]
        module_ids[m["module"]] = m["module"]
    failures, count = [], 0
    for page in pages:
        for r in page["recipes"]:
            for st in r["steps"]:
                if not st["check"]:
                    continue
                script = re.match(r"(.+?)-\d\d", st["shot"]).group(1)
                project, folder = load_tape(data, script)
                for spec in st["check"]:
                    count += 1
                    bad = check_step(spec, project, folder, module_ids)
                    if bad:
                        failures.append("%s, %s (%s): %s, but the step says: %s" % (page["id"], r["id"], st["shot"], bad, plain(st["do"])))
    for m in mdoc["modules"]:
        project, _ = load_tape(data, "mod-" + m["id"])
        held = {v.get("id") for v in sound_slots(project["sounds"][0]).values()} | {project["arrangement"].get("machine")}
        count += 1
        if m["module"] not in held:
            failures.append("sounds/%s.html: the run of mod-%s left no %s on track 1 or as the machine (it has %s)" % (
                m["id"], m["id"], m["module"], ", ".join(sorted(i for i in held if i))))
    return failures, count


# ---------------------------------------------------------------------------------------
# Pictures
# ---------------------------------------------------------------------------------------

class Images:
    """Screenshots, made smaller once: a picture for the Brick's screen and a full-size one."""

    def __init__(self, shots, out):
        self.shots = shots
        self.out = out
        self.convert = shutil.which("convert")
        self.done = {}
        self.missing = []

    def get(self, name, rel):
        """(screen picture, full picture) as paths relative to a page at depth `rel`."""
        if not name:
            return None
        if name not in self.done:
            src = os.path.join(self.shots, name + ".png")
            if not os.path.exists(src):
                self.missing.append(name)
                self.done[name] = None
            else:
                os.makedirs(os.path.join(self.out, "img", "s"), exist_ok=True)
                os.makedirs(os.path.join(self.out, "img", "full"), exist_ok=True)
                if self.convert:
                    small = "img/s/%s.webp" % name
                    full = "img/full/%s.webp" % name
                    subprocess.run([self.convert, src, "-resize", "560x420", "-quality", "78", "-define", "webp:method=6",
                                    os.path.join(self.out, small)], check=True)
                    subprocess.run([self.convert, src, "-quality", "86", "-define", "webp:method=6",
                                    os.path.join(self.out, full)], check=True)
                else:
                    small = full = "img/full/%s.png" % name
                    shutil.copyfile(src, os.path.join(self.out, full))
                self.done[name] = (small, full)
        got = self.done[name]
        if not got:
            return None
        return rel + got[0], rel + got[1]


# ---------------------------------------------------------------------------------------
# The page shell
# ---------------------------------------------------------------------------------------

NAV = [("index.html", "Home", "home"), ("start.html", "Meet the Brick", "start"), ("quickstart.html", "Quick start", "quickstart"),
       ("recipes.html", "Recipes", "recipes"), ("sounds/index.html", "Sounds", "sounds"), ("maps/index.html", "Maps", "maps"),
       ("howto.html", "How do I...", "howto")]


def page_html(title, body, rel, active, url, extra_class="", description=""):
    nav = "".join('<a href="%s%s"%s>%s</a>' % (rel, href, ' class="on" aria-current="page"' if key == active else "", esc(name))
                  for href, name, key in NAV)
    code = ('<a class="qr-code" href="%s" title="This guide\'s address as a QR code">%s</a>' % (
        esc(url), qr.qr_svg(url, "M", title="QR code: this guide's address, " + url)) if url else "")
    address = ('<p class="addr">This guide lives at <a href="%s">%s</a></p>' % (esc(url), esc(url))) if url else \
        '<p class="addr">This guide\'s address goes here.</p>'
    return """<!DOCTYPE html>
<html lang="en"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>%(title)s</title>
<meta name="description" content="%(description)s">
<link rel="stylesheet" href="%(rel)scss/guide.css">
<link rel="icon" href="%(rel)simg/icon.svg" type="image/svg+xml">
<script>document.documentElement.className += " js";</script>
</head>
<body class="%(cls)s">
<a class="skip" href="#main">Skip to the page</a>
<header class="site">
  <a class="brand" href="%(rel)sindex.html">%(gull)s<span>NamiReel <em>guide</em></span></a>
  <nav class="site-nav">%(nav)s</nav>
  <form class="search-box" action="%(rel)ssearch.html" method="get" role="search">
    <input type="search" name="q" placeholder="Search the guide" aria-label="Search the guide">
  </form>
</header>
<main id="main">
%(body)s
</main>
<footer class="site">
  <svg class="wave" viewBox="0 0 400 12" preserveAspectRatio="none" aria-hidden="true"><path d="M0 6 Q 25 0 50 6 T 100 6 T 150 6 T 200 6 T 250 6 T 300 6 T 350 6 T 400 6" fill="none" stroke="#23212E" stroke-width="1.2"/></svg>
  <div class="foot">
    %(qr)s
    <div>
      <p><a href="%(rel)supdates.html">Updates</a> &#183; <a href="%(rel)swhatsnew.html">What is new</a> &#183; <a href="%(rel)ssearch.html">Search</a></p>
      <p>NamiReel is an original work, not affiliated with teenage engineering or TrimUI.</p>
      %(address)s
    </div>
  </div>
</footer>
<div id="zoom" class="zoom" hidden><img alt=""><p></p><button type="button" aria-label="Close">&#215;</button></div>
<script src="%(rel)sjs/guide.js"></script>
</body></html>
""" % {"title": esc(title), "rel": rel, "body": body, "nav": nav, "gull": gull.gull_svg("stand", cls="brand-gull"),
       "cls": extra_class, "qr": code, "address": address, "description": esc(description or title)}


def write(out, relpath, text):
    path = os.path.join(out, relpath)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


# ---------------------------------------------------------------------------------------
# Recipe pages
# ---------------------------------------------------------------------------------------

def step_figure(step, images, rel, label):
    lit, sticks, slider, counts = parse_press(step["press"])
    screen = images.get(step["shot"], rel)
    extra = count_badges(counts)
    if brick.needs_shoulders(SPEC, lit):
        extra += shoulder_counts(counts)
    gest = step.get("gesture") or ""
    svg = brick.brick_svg(SPEC, lit=lit, screen=screen, slider=slider, sticks=sticks, extra=extra,
                          title=label, cls="brick" + (" g-" + gest if gest else ""))
    return svg


def recipe_html(recipe, number, images, rel, index, page_url="quickstart.html", group="Quick start", head=True):
    """One recipe's numbered steps. page_url is where it lives (for the search index)."""
    rid = recipe["id"]
    parts = ['<section class="recipe" id="%s">' % esc(rid)]
    if head:
        parts.append('<header class="recipe-head"><span class="rnum">%d</span><div><h2>%s</h2><p class="intro">%s</p></div></header>' % (
            number, inline(recipe["title"]), inline(recipe["intro"])))
    parts.append('<ol class="steps">')
    anchor = "%s#" % page_url if group == "Quick start" else "%s#" % page_url
    for i, st in enumerate(recipe["steps"], 1):
        label = "Step %d: %s" % (i, plain(st["do"]))
        fig = step_figure(st, images, rel, label)
        why = ('<p class="why">%s<span>%s</span></p>' % (gull.gull_svg("stand", cls="why-gull"), inline(st["why"]))) if st["why"] else ""
        parts.append('<li class="step" id="%s-%d"><figure class="fig">%s</figure><div class="say"><p class="do"><span class="snum">%d</span>%s</p>%s</div></li>' % (
            esc(rid), i, fig, i, inline(st["do"]), why))
        index.append({"t": "%s: step %d" % (plain(recipe["title"]), i), "u": "%s%s-%d" % (anchor, rid, i),
                      "k": plain(st["do"] + " " + st["why"]), "g": group})
    parts.append("</ol></section>")
    index.append({"t": plain(recipe["title"]), "u": ("%s#%s" % (page_url, rid)) if group == "Quick start" else page_url,
                  "k": plain(recipe["intro"]), "g": "Recipe"})
    return "".join(parts)


def quickstart_page(page, images, url, index):
    rel = ""
    toc = "".join('<li><a href="#%s"><span>%d</span>%s</a></li>' % (esc(r["id"]), i, inline(r["title"]))
                  for i, r in enumerate(page["recipes"], 1))
    recipes = "".join(recipe_html(r, i, images, rel, index) for i, r in enumerate(page["recipes"], 1))
    body = """
<div class="page-head">
  <div><p class="kicker">Quick start</p><h1>Low Tide</h1><p class="lede">%(lede)s</p></div>
  %(gull)s
</div>
<nav class="toc" aria-label="The recipes"><ol>%(toc)s</ol></nav>
<p class="hint-line">Every picture is the real screen after that step. Tap one to see it large.</p>
<p class="hint-line">%(fresh)s <a href="index.html#tapes">About the demo tapes</a></p>
<div class="recipes-wrap">
  <div class="stage" aria-hidden="true"><div class="stage-fig"></div><p class="stage-cap"></p></div>
  <div class="recipes">%(recipes)s</div>
</div>
""" % {"lede": inline(page["lede"]), "toc": toc, "recipes": recipes, "gull": gull.gull_svg("point", cls="head-gull"),
       "fresh": inline("Start on a new, empty tape: NamiReel opens one the first time it starts. Been listening to a demo tape? "
                       "Tap [Menu], go down to **tapes**, press [A], then [X].")}
    return page_html("Quick start: Low Tide - NamiReel guide", body, rel, "quickstart", url, "page-steps",
                     "Make a small lo-fi song on NamiReel, step by step.")


TASK_NAME = {k: n for k, n, _ in TASKS}


def recipe_page(recipe, prev, nxt, images, url, index):
    """A recipe of its own: recipes/ID.html, its steps as in the quick start."""
    rel = "../"
    page_url = "recipes/%s.html" % recipe["id"]
    steps = recipe_html(recipe, 0, images, rel, index, page_url, "Recipes", head=False)
    links = []
    if prev:
        links.append('<a class="btn ghost" href="%s.html">&#8592; %s</a>' % (prev["id"], inline(prev["title"])))
    links.append('<a class="btn ghost" href="../recipes.html">All recipes</a>')
    if nxt:
        links.append('<a class="btn ghost" href="%s.html">%s &#8594;</a>' % (nxt["id"], inline(nxt["title"])))
    after = ('<aside class="after"><h2>%s</h2>%s</aside>' % (inline(recipe["after_title"] or "Then"), recipe["after_html"])
             if recipe.get("after_html") else "")
    body = """
<div class="page-head">
  <div><p class="kicker"><a href="../recipes.html">Recipes</a> &#183; <a href="../recipes.html#%(task)s">%(taskname)s</a></p><h1>%(title)s</h1><p class="lede">%(intro)s</p></div>
  %(gull)s
</div>
<p class="hint-line">Every picture is the real screen after that step. Tap one to see it large.</p>
<div class="recipes-wrap">
  <div class="stage" aria-hidden="true"><div class="stage-fig"></div><p class="stage-cap"></p></div>
  <div class="recipes">%(steps)s%(after)s</div>
</div>
<nav class="pager">%(links)s</nav>
""" % {"task": esc(recipe["task"]), "taskname": esc(TASK_NAME.get(recipe["task"], "")), "title": inline(recipe["title"]),
       "intro": inline(recipe["intro"]), "gull": gull.gull_svg("stand", cls="head-gull"), "steps": steps, "after": after,
       "links": "".join(links)}
    return page_html("%s - NamiReel guide" % plain(recipe["title"]), body, rel, "recipes", url, "page-steps", plain(recipe["intro"]))


def recipes_page(qs, more, images, url):
    rel = ""
    blocks = []
    for key, name, about in TASKS:
        cards = []
        for r in more["recipes"]:
            if r["task"] != key:
                continue
            last = r["steps"][-1]["shot"] if r["steps"] else ""
            got = images.get(last, rel)
            img = '<img src="%s" width="560" height="420" alt="" loading="lazy">' % esc(got[0]) if got else ""
            cards.append('<a class="rcard" href="recipes/%s.html">%s<span><strong>%s</strong><em>%d steps</em></span></a>' % (
                esc(r["id"]), img, inline(r["title"]), len(r["steps"])))
        lis = "".join('<li><a href="quickstart.html#%s">%s</a> <span class="from">quick start %d</span></li>' % (
            esc(r["id"]), inline(r["title"]), i) for i, r in enumerate(qs["recipes"], 1) if r["task"] == key)
        qs_html = ('<p class="from-qs">In the quick start:</p><ul>%s</ul>' % lis) if lis else ""
        blocks.append('<section class="task" id="%s"><h2>%s</h2><p>%s</p><div class="rcards">%s</div>%s</section>' % (
            key, esc(name), esc(about), "".join(cards), qs_html))
    body = """
<div class="page-head"><div><p class="kicker">Recipes</p><h1>By task</h1>
<p class="lede">Short numbered recipes for one job each, every step pictured from the real app. They stand on their own: start anywhere. The quick start's twelve are listed with them.</p></div>%s</div>
<div class="tasks">%s</div>
""" % (gull.gull_svg("stand", cls="head-gull"), "".join(blocks))
    return page_html("Recipes - NamiReel guide", body, rel, "recipes", url)


# ---------------------------------------------------------------------------------------
# Updates, and What is new
# ---------------------------------------------------------------------------------------

def updates_page(page, images, url, index):
    rel = ""
    toc = "".join('<li><a href="#%s"><span>%d</span>%s</a></li>' % (esc(r["id"]), i, inline(r["title"]))
                  for i, r in enumerate(page["recipes"], 1))
    recipes = "".join(recipe_html(r, i, images, rel, index, "updates.html", "Updates") for i, r in enumerate(page["recipes"], 1))
    notes = """
<section class="notes2">
  <div class="note-box"><h2>Wi-Fi</h2>
  <p>Wi-Fi is switched on in the Brick's own settings, not in NamiReel: from the Brick's main menu, before you start NamiReel, open its settings, find Wi-Fi, switch it on, and choose your network. That is all NamiReel needs.</p>
  <p>No card at start? Check that Wi-Fi is on and connected, then use <strong>check now</strong> on the updates card. Without Wi-Fi, NamiReel works just the same; it simply hears no news.</p></div>
  <div class="note-box"><h2>Nothing personal is sent</h2>
  <p>To look for news, NamiReel asks the guide's own web address for one small file, and fetches the new version only when you press %(a)s. The request names only the app and its version. It sends nothing about you, your tapes, or your Brick; as with any web page, the server sees the address of your network.</p>
  <p>Installing never touches your tapes, samples, patches, exports, or settings.</p></div>
</section>""" % {"a": key_chip("A")}
    body = """
<div class="page-head">
  <div><p class="kicker">Updates</p><h1>New versions over Wi-Fi</h1><p class="lede">%(lede)s</p></div>
  %(gull)s
</div>
<nav class="toc" aria-label="On this page"><ol>%(toc)s</ol></nav>
%(notes)s
<p class="hint-line">Every picture is the real screen, from a test run whose versions are made up. <a href="whatsnew.html">What is new</a> lists each version's changes.</p>
<div class="recipes-wrap">
  <div class="stage" aria-hidden="true"><div class="stage-fig"></div><p class="stage-cap"></p></div>
  <div class="recipes">%(recipes)s</div>
</div>
""" % {"lede": inline(page["lede"]), "toc": toc, "recipes": recipes, "notes": notes, "gull": gull.gull_svg("fly", cls="head-gull")}
    index.append({"t": "Updates", "u": "updates.html", "k": "update new version wifi wi-fi install go back check now offer card privacy " + plain(page["lede"]), "g": "Updates"})
    return page_html("Updates - NamiReel guide", body, rel, "updates", url, "page-steps", plain(page["lede"]))


def load_whatsnew():
    out = []
    with open(os.path.join(HERE, "content", "whatsnew.txt"), encoding="utf-8") as f:
        for raw in f:
            line = raw.rstrip("\n")
            if not line.strip() or line.startswith("#"):
                continue
            if line.startswith("== "):
                v, when, title = [x.strip() for x in (line[3:].split("|") + ["", ""])[:3]]
                out.append({"version": v, "when": when, "title": title, "items": []})
            elif line.startswith("- "):
                out[-1]["items"].append({"text": line[2:].strip(), "links": []})
            elif line.startswith("> "):
                href, _, name = line[2:].partition("|")
                out[-1]["items"][-1]["links"].append((href.strip(), name.strip()))
            else:
                raise SystemExit("whatsnew.txt: cannot read the line %r" % line)
    return out


def whatsnew_page(url, index):
    rel = ""
    blocks = []
    for v in load_whatsnew():
        lis = []
        for it in v["items"]:
            links = "".join(' <a class="wn-link" href="%s">%s &#8594;</a>' % (esc(h), esc(n)) for h, n in it["links"])
            lis.append("<li>%s%s</li>" % (inline(it["text"]), links))
            index.append({"t": "New in %s" % v["version"], "u": "whatsnew.html#v%s" % v["version"], "k": plain(it["text"]), "g": "What is new"})
        blocks.append('<section class="wn" id="v%s"><h2><span class="wn-v">%s</span> %s</h2><p class="wn-when">%s</p><ul>%s</ul></section>' % (
            esc(v["version"]), esc(v["version"]), esc(v["title"]), esc(v["when"]), "".join(lis)))
    body = """
<div class="page-head"><div><p class="kicker">Updates</p><h1>What is new</h1>
<p class="lede">Each version's changes, the newest first. How a new version reaches your Brick is on <a href="updates.html">the Updates page</a>.</p></div>%s</div>
%s
""" % (gull.gull_svg("point", cls="head-gull"), "".join(blocks))
    return page_html("What is new - NamiReel guide", body, rel, "whatsnew", url)


# ---------------------------------------------------------------------------------------
# Maps
# ---------------------------------------------------------------------------------------

def load_maps():
    with open(os.path.join(HERE, "maps.json"), encoding="utf-8") as f:
        return json.load(f)


AXIS_ARROW = {"x": "↔", "y": "↕"}


def map_labels(layer):
    """Labels for the drawing: one per control, two lines for a stick (its two axes)."""
    labels, shoulder, colours = {}, {}, {}
    sticks = {}
    for e in layer["entries"]:
        c = e["control"]
        if c in ("ls-x", "ls-y", "rs-x", "rs-y"):
            sid, axis = c.split("-")
            sticks.setdefault(sid, {})[axis] = e
            continue
        if c in ("ls", "rs"):
            sticks.setdefault(c, {})["both"] = e
            continue
        if c not in SPEC["by_id"]:
            continue
        ctl = SPEC["by_id"][c]
        if ctl.get("view") == "shoulders":
            shoulder[c] = (e["label"], "")
        elif c in ("l3", "r3"):
            sid = "ls" if c == "l3" else "rs"
            sticks.setdefault(sid, {})["click"] = e
        else:
            labels[c] = e["label"]
    for sid, d in sticks.items():
        ctl = SPEC["by_id"][sid]
        lines = []
        if "x" in d:
            lines.append((ctl["axes"]["x"], "\u2194 " + d["x"]["label"]))
        if "y" in d:
            lines.append((ctl["axes"]["y"], "\u2195 " + d["y"]["label"]))
        if "both" in d:
            lines.append((None, d["both"]["label"]))
        if "click" in d:
            lines.append((None, "press: " + d["click"]["label"]))
        labels[sid] = lines
        colours[sid] = ctl["axes"]
    return labels, shoulder, colours


def map_figure(layer, images, rel, title):
    labels, shoulder, colours = map_labels(layer)
    lit = {}
    for h in layer.get("held", []):
        lit[h] = {"colour": "ink", "how": "held", "word": "held"}
    slider = layer.get("slider") if layer.get("slider") in ("play", "edit") else None
    screen = images.get(layer.get("shot", ""), rel)
    shoulders = bool(shoulder) or brick.needs_shoulders(SPEC, lit)
    layer_svg = brick.label_layer(SPEC, labels, left_x=-5.0, font=3.3, min_gap=4.6, sub_font=2.6)
    extra = ""
    if shoulders:
        top = -(SPEC["shoulder_view"]["depth"] + 7.0)
        extra = brick.shoulder_labels(SPEC, shoulder, top - 3.0, font=3.2)
    return brick.brick_svg(SPEC, lit=lit, screen=screen, slider=slider, shoulders=shoulders,
                           margin=(39, 42, 17 if shoulders else 6, 12), label_layer=layer_svg, extra=extra,
                           title=title, cls="brick brick-map")


def control_name(cid):
    names = {"ls-x": "left stick ↔", "ls-y": "left stick ↕", "rs-x": "right stick ↔", "rs-y": "right stick ↕",
             "ls": "left stick", "rs": "right stick", "dpad": "D-pad", "face": "A B X Y", "any": "any button"}
    if cid in names:
        return names[cid]
    c = SPEC["by_id"].get(cid)
    if not c:
        return cid
    if c["group"] == "D-pad":
        return c["name"]
    return c["name"]


def control_chip(cid):
    """The chip for a control in a map's list."""
    axis_colour = {"ls-x": "blue", "ls-y": "green", "rs-x": "white", "rs-y": "orange"}
    if cid in axis_colour:
        stick = "left" if cid.startswith("l") else "right"
        arrow = "↔" if cid.endswith("x") else "↕"
        return '<span class="cchip c-%s">%s stick %s</span>' % (axis_colour[cid], stick, arrow)
    if cid in ("ls", "rs"):
        return '<span class="key">%s stick</span>' % ("left" if cid == "ls" else "right")
    if cid == "slider":
        return '<span class="key">slider</span>'
    c = SPEC["by_id"].get(cid)
    if c:
        return key_chip(c["name"] if c["group"] != "D-pad" else c["name"])
    return '<span class="key">%s</span>' % esc(cid)


def map_layer_html(m, layer, images, rel, index, page_url):
    lid = "%s-%s" % (m["id"], layer["id"])
    rows = []
    for e in layer["entries"]:
        combo = "".join(key_chip(SPEC["by_id"][h]["name"]) + '<span class="plus">+</span>' for h in layer.get("held", []))
        how = e.get("how", "")
        how_html = ' <span class="how">%s</span>' % esc(how) if how else ""
        rows.append('<tr class="%s"><th>%s%s%s</th><td><strong>%s</strong> %s</td></tr>' % (
            "ess" if e.get("essential") else "", combo, control_chip(e["control"]), how_html, esc(e["label"]), inline(e["text"])))
        index.append({"t": "%s: %s" % (m["name"], e["label"]), "u": "%s#%s" % (page_url, lid),
                      "k": "%s %s %s %s" % (plain(layer["title"]), control_name(e["control"]), e["label"], plain(e["text"])), "g": "Map"})
    fig = map_figure(layer, images, rel, "%s, %s" % (m["name"], layer["title"]))
    note = '<p class="layer-note">%s</p>' % inline(layer["note"]) if layer.get("note") else ""
    return """<section class="layer" id="%(lid)s">
<h2>%(title)s</h2>%(note)s
<div class="layer-body"><figure class="map-fig">%(fig)s</figure>
<p class="swipe">&#8592; swipe for every label &#8594;</p>
<table class="map-list"><tbody>%(rows)s</tbody></table></div>
</section>""" % {"lid": lid, "title": inline(layer["title"]), "fig": fig, "rows": "".join(rows), "note": note}


def map_page(m, images, url, index):
    rel = "../"
    page_url = "maps/%s.html" % m["id"]
    layers = "".join(map_layer_html(m, l, images, rel, index, page_url) for l in m["layers"])
    tabs = "".join('<a href="#%s-%s">%s</a>' % (m["id"], l["id"], inline(l["tab"])) for l in m["layers"])
    body = """
<div class="page-head"><div><p class="kicker"><a href="index.html">Maps</a></p><h1>%(name)s</h1><p class="lede">%(about)s</p></div>%(gull)s</div>
<nav class="tabs" aria-label="Layers">%(tabs)s</nav>
<p class="hint-line">&#9733; marks the dozen to know first. A held button changes what the others do: each drawing is one of those layers.</p>
%(layers)s
""" % {"name": esc(m["name"]), "about": inline(m["about"]), "tabs": tabs, "layers": layers,
       "gull": gull.gull_svg("stand", cls="head-gull")}
    index.append({"t": "Map: " + m["name"], "u": page_url, "k": plain(m["about"]), "g": "Map"})
    return page_html("%s map - NamiReel guide" % m["name"], body, rel, "maps", url, "page-map")


def maps_index_page(maps, url):
    rel = "../"
    cards = "".join('<a class="card" href="%s.html"><h2>%s</h2><p>%s</p></a>' % (m["id"], esc(m["name"]), inline(m["about"]))
                    for m in maps["maps"])
    body = """
<div class="page-head"><div><p class="kicker">Maps</p><h1>Every button, room by room</h1>
<p class="lede">What each control does, drawn on the Brick: one map per room, one drawing per layer (a button held changes what the others do). The four colours are the four cells at the bottom of the screen and the two sticks' four directions.</p></div>%s</div>
<div class="cards">%s</div>
""" % (gull.gull_svg("fly", cls="head-gull"), cards)
    return page_html("Maps - NamiReel guide", body, rel, "maps", url)


# ---------------------------------------------------------------------------------------
# Sounds: a page for every module (guide/modules.json; pictures from scripts/guide/mod-*.nrs)
# ---------------------------------------------------------------------------------------

COLOUR_ORDER = ("blue", "green", "white", "orange")
COLOUR_STICK = {"blue": ("left stick", "↔", "Y"), "green": ("left stick", "↕", "X"),
                "white": ("right stick", "↔", "B"), "orange": ("right stick", "↕", "A")}
GROUPS = [
    ("instrument", "Instruments", "What a track plays: five synths and two drum kits."),
    ("effect", "Effects", "Two on every track (FX 1, FX 2), one on each send, one on the master."),
    ("source", "Modulation", "Things that move other things: two on every track, MOD A and MOD B."),
    ("machine", "Tape machines", "What the whole tape sounds like: one machine per tape."),
]
GROUP_WORD = {"instrument": "Instrument", "effect": "Effect", "source": "Modulation source", "machine": "Tape machine"}
WHERE = {
    "synth": "On the first page of **SOUND**, hold [Select]: the list of instruments comes up. With [Select] still held, "
             "[Up] and [Down] change the focused track's instrument (one undo step, so [F2] takes it back).",
    "drum": "On the first page of **SOUND**, hold [Select]: the list of instruments comes up. With [Select] still held, "
            "[Up] and [Down] change the focused track's instrument. The drum kits come after the synths.",
    "effect": "In **SOUND**, on the **FX 1** or **FX 2** page, hold [Select] and press [Up] or [Down]. In **MIX** it can also "
              "go on send A, send B, or the master, the same way on those pages.",
    "source": "In **SOUND**, on the **MOD A** or **MOD B** page, hold [Select] and press [Up] or [Down]. Then give it something "
              "to move: on an instrument or effect page, tap [L3] (for A) or [R3] (for B) and push a stick.",
    "machine": "Tap [Menu] for the system sheet. On the **machine** row, [Left] and [Right] choose; the **character** row "
               "under it sets how strongly the machine colours the tape (0 to 200 %).",
}
ROW_HOW = {"synth": "Tap [R2] for this row.", "drum": "Tap [R2] for this row.", "source": "Tap [R2] for this row.",
           "effect": "Tap [R2] for this row in SOUND (hold it in MIX)."}


def load_modules():
    with open(os.path.join(HERE, "modules.json"), encoding="utf-8") as f:
        doc = json.load(f)
    by_id = {m["id"]: m for m in doc["modules"]}
    return doc, by_id


def patches_by_module():
    """{module id: [(patch name, tags)]} from the shipped patches, so a page always lists them as they are."""
    out = {}
    folder = os.path.join(PROJECT, "assets", "patches")
    for fn in sorted(os.listdir(folder)):
        if not fn.endswith(".json"):
            continue
        with open(os.path.join(folder, fn), encoding="utf-8") as f:
            p = json.load(f)
        ids = [p.get("instrument", {}).get("id", "")]
        ids += [x.get("id", "") for x in p.get("fx", []) if isinstance(x, dict)]
        for key in ("mod", "mod_b"):
            v = p.get(key)
            if isinstance(v, dict):
                ids.append(v.get("id", ""))
        for mid in set(i for i in ids if i):
            out.setdefault(mid, []).append((p["name"], p.get("tags", [])))
    return out


def shot_name(m, page):
    if m["id"] == "amp":
        return "mod-tide-amp-%d" % page["row"]
    return "mod-%s-%s-%d" % (m["id"], page["page"], page["row"])


def module_shot(m):
    """The picture that stands for a module: its first page's main row, or a machine in TAPE."""
    if m["group"] == "machine":
        return "mod-%s-tape" % m["id"]
    first = next(p for p in m["pages"] if not p.get("shared"))
    return shot_name(m, first)


def page_title(page):
    return page["page"].upper()


def responsive_img(images, name, rel, alt, cls="shot-img"):
    got = images.get(name, rel)
    if not got:
        return ""
    small, full = got
    return ('<a class="shot" href="%s"><img class="%s" src="%s" srcset="%s 560w, %s 1024w" sizes="(min-width: 860px) 820px, 100vw" '
            'width="1024" height="768" alt="%s" loading="lazy"></a>') % (esc(full), cls, esc(small), esc(small), esc(full), esc(alt))


def cells_html(page, kind):
    lis = []
    for colour in COLOUR_ORDER:
        c = page.get("cells", {}).get(colour)
        if not c:
            lis.append('<li class="cell cell-none"><span class="tick"></span><div class="cbox cb-%s"><p class="cn">(nothing)</p></div></li>' % colour)
            continue
        stick, arrow, button = COLOUR_STICK[colour]
        fine = (" &#183; %s + D-pad steps" % key_chip(button)) if kind != "machine" else ""
        pic = ('<p class="cpic"><span>in the picture</span> %s</p>' % esc(c["picture"])) if c.get("picture") else ""
        lis.append(
            '<li class="cell"><span class="tick"></span><div class="cbox cb-%(col)s">'
            '<p class="cn"><span class="cdot c-%(col)s"></span><strong>%(name)s</strong></p>'
            '<p class="cstick">%(stick)s %(arrow)s%(fine)s</p>'
            '<p class="cdoes">%(does)s</p><p class="cvals">%(vals)s</p>%(pic)s</div></li>' % {
                "col": colour, "name": esc(c["name"]), "stick": stick, "arrow": arrow, "fine": fine,
                "does": inline(c["does"]), "vals": esc(c.get("values", "")), "pic": pic})
    return '<ol class="cells4">%s</ol>' % "".join(lis)


def module_brick(m, images, rel):
    """The Brick with the module's first page on its screen and its four parameters on the sticks."""
    first = next(p for p in m["pages"] if not p.get("shared"))
    cells = first.get("cells", {})
    name = lambda col: cells[col]["name"] if col in cells else "-"
    ls = [("blue", "↔ " + name("blue")), ("green", "↕ " + name("green"))]
    rs = [("white", "↔ " + name("white")), ("orange", "↕ " + name("orange"))]
    if m["kind"] == "source":
        ls.append((None, "press: depth A"))
        rs.append((None, "press: depth B"))
    labels = {"ls": ls, "rs": rs, "select": ("Select", "hold: pick another"), "up": ("D-pad", "nudge the last touched")}
    layer = brick.label_layer(SPEC, labels, left_x=-5.0, font=3.7, min_gap=5.2, sub_font=2.7)
    top = -(SPEC["shoulder_view"]["depth"] + 7.0)
    two_rows = any(p["row"] == 2 for p in m["pages"] if not p.get("shared"))
    sh = brick.shoulder_labels(SPEC, {"l1": ("L1", "page back"), "r1": ("R1", "page on"),
                                      "r2": ("R2", "tap: row 2" if two_rows else ""), "l2": ("L2", "hold: play")},
                               top - 3.0, font=3.0)
    return brick.brick_svg(SPEC, screen=images.get(shot_name(m, first), rel), slider="edit", shoulders=True,
                           margin=(39, 44, 17, 12), label_layer=layer, extra=sh,
                           title="%s's controls on the Brick" % m["name"], cls="brick brick-map")


def module_page(m, images, url, index, patches, amp_link=True):
    rel = "../"
    mid = m["id"]
    page_url = "sounds/%s.html" % mid
    kind = m.get("kind", "synth")
    sections, tabs = [], []
    if m["group"] == "machine":
        for which, title, text in (("tape", "In the TAPE room", m.get("picture", "")),
                                   ("sheet", "On the system sheet", "The machine row, and the character row under it.")):
            img = responsive_img(images, "mod-%s-%s" % (mid, which), rel, "%s: %s" % (m["name"], title))
            sections.append('<section class="mpage" id="%s"><h2>%s</h2><div class="shotcells">%s</div><p class="mnote">%s</p></section>' % (
                which, esc(title), img, inline(text)))
            tabs.append('<a href="#%s">%s</a>' % (which, esc(title)))
        facts = ('<h2>What it does to the sound</h2><p>%s</p><h2>Character</h2><p>%s</p>' % (
            inline(m.get("sound", "")), inline(m.get("character", ""))))
    else:
        shared_done = False
        for p in m["pages"]:
            if p.get("shared"):
                if shared_done or not amp_link:
                    continue
                shared_done = True
                sections.append(
                    '<section class="mpage mpage-shared" id="amp"><h2>AMP <span class="rowtag">page 2, the same on every synth</span></h2>'
                    '<p class="mnote">The volume envelope (attack, decay, sustain, release) and, on row 2, poly or mono, glide, velocity, '
                    'and volume. It is the same page on every synth: <a href="amp.html">the AMP page</a> has it in full.</p></section>')
                tabs.append('<a href="#amp">AMP</a>')
                continue
            sid = "%s-%d" % (p["page"].replace(" ", "-"), p["row"])
            row_tag = "main row" if p["row"] == 1 else "row 2"
            how = ('<p class="mnote">%s</p>' % inline(ROW_HOW.get(kind, ROW_HOW["synth"]))) if p["row"] == 2 else ""
            img = responsive_img(images, shot_name(m, p), rel, "%s, %s, %s" % (m["name"], page_title(p), row_tag))
            sections.append('<section class="mpage" id="%s"><h2>%s <span class="rowtag">%s</span></h2>%s<div class="shotcells">%s%s</div></section>' % (
                sid, esc(page_title(p)), row_tag, how, img, cells_html(p, kind)))
            tabs.append('<a href="#%s">%s%s</a>' % (sid, esc(page_title(p)), " 2" if p["row"] == 2 else ""))
            for colour, c in p.get("cells", {}).items():
                index.append({"t": "%s: %s" % (m["name"], c["name"]), "u": "%s#%s" % (page_url, sid),
                              "k": "%s %s %s" % (page_title(p), plain(c["does"]), c.get("picture", "")), "g": "Sounds"})
        facts = ""
    if mid == "amp":
        plist = ""
    else:
        found = sorted(patches.get(m.get("module", ""), []))
        if m["group"] == "machine":
            plist = ""
        elif found:
            plist = '<h2>Starter patches</h2><p class="patch-list">%s</p><p class="small">On the last page of SOUND (PATCH): highlight one, press %s. <a href="../quickstart.html#drums">How</a>.</p>' % (
                "".join('<span class="pchip">%s<em>%s</em></span>' % (esc(n), esc(", ".join(t))) for n, t in found), key_chip("A"))
        else:
            plist = '<h2>Starter patches</h2><p class="small">No shipped patch uses it yet: it is all yours.</p>'
    where = WHERE.get(kind, "") if mid != "amp" else "Page 2 of every synth: from the first page of **SOUND**, press [R1] once."
    sticks = ""
    if m["group"] != "machine":
        first = next(p for p in m["pages"] if not p.get("shared"))
        cells = first.get("cells", {})
        def one(col):
            return '<span class="cchip c-%s">%s</span>' % (col, esc(cells[col]["name"])) if col in cells else "nothing"
        sticks = ('<h2>The sticks</h2><p class="sticks">Left stick: &#8596; %s, &#8597; %s.<br>Right stick: &#8596; %s, &#8597; %s.</p>'
                  '<p class="small">On the %s page; every page has its own four. Push further to move faster; let go and the value stays.</p>' % (
                      one("blue"), one("green"), one("white"), one("orange"), esc(page_title(first))))
    blurb = ('<p class="blurb">In the app\'s own words: &#8220;%s&#8221;</p>' % esc(m["blurb"])) if m.get("blurb") else ""
    picture = ('<h2>The picture</h2><p>%s</p>' % inline(m["picture"])) if m.get("picture") and m["group"] != "machine" else ""
    if m["group"] == "machine":
        fig = ""
    else:
        fig = '<div><figure class="map-fig">%s</figure><p class="swipe">&#8592; swipe for every label &#8594;</p></div>' % module_brick(m, images, rel)
    body = """
<div class="page-head"><div><p class="kicker"><a href="index.html">Sounds</a> &#183; %(word)s</p><h1>%(name)s</h1><p class="lede">%(about)s</p></div>%(gullhead)s</div>
<div class="mod-intro%(mcls)s">
  %(fig)s
  <div class="mod-facts">
    <p class="gull-says">%(gull)s<span>%(gline)s</span></p>
    %(blurb)s
    <h2>Where it lives</h2><p>%(where)s</p>
    %(sticks)s%(facts)s%(picture)s%(plist)s
  </div>
</div>
<nav class="tabs" aria-label="Pages">%(tabs)s</nav>
%(sections)s
<p class="hint-line">Every picture is the real screen, with the tape playing. Tap one to see it large.</p>
""" % {"word": GROUP_WORD[m["group"]], "name": esc(m["name"]), "about": inline(m["about"]), "gullhead": gull.gull_svg("stand", cls="head-gull"),
       "gull": gull.gull_svg("stand", cls="why-gull"), "gline": inline(m.get("gull", "")), "blurb": blurb, "where": inline(where),
       "facts": facts, "sticks": sticks, "picture": picture, "plist": plist, "tabs": "".join(tabs), "sections": "".join(sections), "fig": fig,
       "mcls": " mod-intro-machine" if m["group"] == "machine" else ""}
    index.append({"t": "%s (%s)" % (m["name"], GROUP_WORD[m["group"]].lower()), "u": page_url,
                  "k": "%s %s %s" % (plain(m["about"]), m.get("picture", ""), m.get("sound", "")), "g": "Sounds"})
    return page_html("%s - NamiReel guide" % m["name"], body, rel, "sounds", url, "page-sound", plain(m["about"]))


def sounds_index_page(doc, images, url):
    rel = "../"
    blocks = []
    for gid, title, about in GROUPS:
        cards = []
        mods = [m for m in doc["modules"] if m["group"] == gid]
        if gid == "instrument":
            mods = mods[:5] + [doc["amp"]] + mods[5:]
        for m in mods:
            got = images.get(module_shot(m) if m["id"] != "amp" else "mod-tide-amp-1", rel)
            img = '<img src="%s" width="560" height="420" alt="" loading="lazy">' % esc(got[0]) if got else ""
            first = m.get("short") or plain(m["about"]).split(". ")[0].rstrip(".") + "."
            cards.append('<a class="mod-card" href="%s.html">%s<h3>%s</h3><p>%s</p></a>' % (m["id"], img, esc(m["name"]), esc(first)))
        blocks.append('<section class="mod-group" id="%s"><h2>%s</h2><p class="lede">%s</p><div class="mod-grid">%s</div></section>' % (
            gid, esc(title), esc(about), "".join(cards)))
    body = """
<div class="page-head"><div><p class="kicker">Sounds</p><h1>Every instrument, effect, and machine</h1>
<p class="lede">A page each: what it is, its picture page by page with the four colours called out, where its controls are, and the starter patches that use it.</p></div>%s</div>
<p class="hint-line">The four colours are always the same two sticks: %s left stick &#8596;, %s left stick &#8597;, %s right stick &#8596;, %s right stick &#8597;.</p>
%s
""" % (gull.gull_svg("fly", cls="head-gull"), '<span class="cchip c-blue">blue</span>', '<span class="cchip c-green">green</span>',
       '<span class="cchip c-white">white</span>', '<span class="cchip c-orange">orange</span>', "".join(blocks))
    return page_html("Sounds - NamiReel guide", body, rel, "sounds", url, "page-sounds")


# ---------------------------------------------------------------------------------------
# Home, Meet the Brick, How do I, search
# ---------------------------------------------------------------------------------------

def home_page(qs, images, url, index):
    rel = ""
    fig = brick.brick_svg(SPEC, screen=("img/s/quickstart-12-end.webp", "img/full/quickstart-12-end.webp"),
                          slider="edit", title="The Brick Pro with NamiReel", cls="brick brick-home")
    chapters = [
        ("start.html", "Meet the Brick", "The buttons, the slider, the four colours, the four rooms. Five minutes."),
        ("quickstart.html", "Quick start: Low Tide", "Twelve recipes, one small lo-fi song, from an empty tape to a WAV file."),
        ("recipes.html", "Recipes", "One job each, sorted by task: play, record, beats, sounds, tape, finish."),
        ("sounds/index.html", "Sounds", "Every instrument, effect, tape machine, and modulator: a page each, picture by picture."),
        ("maps/index.html", "Maps", "Every control in every room, drawn on the Brick, layer by layer."),
        ("howto.html", "How do I...", "Questions, each with the answer's address."),
        ("updates.html", "Updates", "New versions over Wi-Fi: how they arrive, and how to go back."),
        ("whatsnew.html", "What is new", "Each version's changes, the newest first."),
    ]
    cards = "".join('<a class="card" href="%s"><span class="cn">%d</span><h2>%s</h2><p>%s</p></a>' % (h, i, esc(t), esc(d))
                    for i, (h, t, d) in enumerate(chapters, 1))
    # The demo tapes that come on a Brick given with NamiReel on it (a download has none). Words
    # only: the tapes themselves are not in the guide's runs, so the picture is the browser's.
    gift_steps = [
        "Tap [Menu], go down to **tapes**, and press [A]: the tape browser.",
        "Highlight **driftwood radio** or **pier arcade** with [Up] and [Down], and press [A] to open it.",
        "Press [Start] to hear it ([L3] in **TAPE** goes back to the start). Look round: hold [Menu] and press a direction "
        "for each room; [Menu] + [L1] or [R1] steps through the tracks.",
        "Ready for the quick start? A new tape: [Menu], **tapes**, [A], then [X]. A new, empty tape opens.",
    ]
    browser = images.get("r-tapes-01-browser", rel)
    browser_fig = ('<figure class="gift-fig"><a class="shot" href="%s"><img src="%s" width="560" height="420" alt="The tape browser" loading="lazy"></a>'
                   '<figcaption>The tape browser, here with a test run\'s tapes.</figcaption></figure>' % (esc(browser[1]), esc(browser[0]))) if browser else ""
    gift = """<section class="after gift" id="tapes">
  <h2>Did your Brick come with tapes?</h2>
  <p>A Brick that came with NamiReel on it may have brought two demo tapes as well: <strong>driftwood radio</strong>, a lo-fi tune, and <strong>pier arcade</strong>, a chip tune. NamiReel opens a new, empty tape the first time it starts; the demo tapes wait in the tape browser.</p>
  <div class="gift-body"><ol>%s</ol>%s</div>
  <p class="why">%s<span>The tape saves itself as you go, changes and all. To take a demo apart and keep the original, copy it first: %s in the tape browser.</span></p>
</section>""" % ("".join("<li>%s</li>" % inline(s) for s in gift_steps), browser_fig, gull.gull_svg("stand", cls="why-gull"), key_chip("Y"))
    index.append({"t": "Demo tapes that came with your Brick", "u": "index.html#tapes",
                  "k": "demo tapes driftwood radio pier arcade open listen tape browser new tape copy " + " ".join(plain(s) for s in gift_steps), "g": "Start"})
    body = """
<section class="hero">
  <div class="hero-text">
    <p class="kicker">A pocket tape studio for the Brick Pro</p>
    <h1>NamiReel</h1>
    <p class="lede">Eight tracks of tape, little drawn instruments, chords under your thumbs, and a cassette machine that has seen some summers. This guide shows you round: one picture per step, the real screen in every picture.</p>
    <p><a class="btn" href="start.html">Start here</a> <a class="btn ghost" href="quickstart.html">Make a song</a></p>
    <p class="gull-says">%(gull)s<span>Hold the Brick in one hand and this page in the other. Or put the phone down. I will wait.</span></p>
  </div>
  <figure class="hero-fig">%(fig)s%(perched)s</figure>
</section>
%(gift)s
<div class="cards chapters">%(cards)s</div>
""" % {"fig": fig, "cards": cards, "gull": gull.gull_svg("stand", cls="why-gull"), "perched": gull.gull_svg("stand", cls="perched"),
       "gift": gift}
    return page_html("NamiReel guide", body, rel, "home", url, "page-home", "How to use NamiReel, the tape studio for the TrimUI Brick Pro.")


def start_page(images, url, index):
    rel = ""
    labels = {
        "f1": ("F1", "record"), "f2": ("F2", "undo"), "menu": ("Menu", "rooms, the sheet"),
        "select": ("Select", "the shift key"), "start": ("Start", "play / stop"),
        "slider": ("slider", "PLAY up, EDIT down"), "ls": ("left stick", "blue ↔  green ↕"),
        "rs": ("right stick", "white ↔  orange ↕"),
        "up": ("D-pad", ""), "x": ("X", ""), "a": ("A", ""), "y": ("Y", ""), "b": ("B", ""),
    }
    layer = brick.label_layer(SPEC, labels, left_x=-5.0, font=2.8, min_gap=4.6, sub_font=2.2)
    top = -(SPEC["shoulder_view"]["depth"] + 7.0)
    sh = brick.shoulder_labels(SPEC, {"l1": ("L1", ""), "l2": ("L2", ""), "r2": ("R2", ""), "r1": ("R1", "")}, top - 3.0, font=2.8)
    fig = brick.brick_svg(SPEC, screen=images.get("quickstart-00-start", rel), slider="edit", shoulders=True,
                          margin=(36, 40, 14, 12), label_layer=layer, extra=sh, title="The Brick Pro's controls", cls="brick brick-map")
    five = [("Menu", "The left of the three small round buttons at the bottom, with the maker's logo. Tap it for the system sheet; hold it and press a direction to change rooms."),
            ("Select", "The middle one, with a square. The shift key: hold it and other buttons do something else."),
            ("Start", "The right one, with a triangle. Play and stop."),
            ("F1", "The left of the two grey bars under the screen. Record."),
            ("F2", "The right grey bar. Undo; with Select held, redo.")]
    five_html = "".join('<li>%s<span class="desc">%s</span></li>' % (key_chip(n), esc(t)) for n, t in five)
    rooms = [("SOUND", "up", "The focused track's instrument, its two effects, two modulators, and its patch."),
             ("TAPE", "right", "The eight tracks on tape: the loop, the playhead, cutting and copying."),
             ("MIX", "down", "Levels, pans, two effect sends, and the master."),
             ("NOTES", "left", "The notes of the focused track: a piano roll, or a step pattern.")]
    rooms_html = "".join('<li><strong>%s</strong> %s <span class="plus">+</span> %s<span class="desc">%s</span></li>' % (n, key_chip("Menu"), key_chip(d), esc(t)) for n, d, t in rooms)
    colours = [("blue", "left stick ↔", "Y"), ("green", "left stick ↕", "X"), ("white", "right stick ↔", "B"), ("orange", "right stick ↕", "A")]
    col_html = "".join('<li><span class="cchip c-%s">%s</span> %s. One step at a time (in SOUND and MIX): hold %s and press the D-pad.</li>' % (
        c, c, esc(s), key_chip(b)) for c, s, b in colours)
    body = """
<div class="page-head"><div><p class="kicker">Start here</p><h1>Meet the Brick</h1>
<p class="lede">Every button has a job in NamiReel. Five of them have no words printed on them, so here they are with their shapes, the way this guide always draws them.</p></div>%(gull)s</div>
<div class="meet">
  <div><figure class="map-fig">%(fig)s</figure><p class="swipe">&#8592; swipe for every label &#8594;</p></div>
  <div class="meet-text">
    <h2>The five unlabelled buttons</h2>
    <ul class="five">%(five)s</ul>
    <h2>The slider</h2>
    <p>The small switch on the right edge, above the power key. <strong>Up is PLAY</strong>: the D-pad and the face buttons play notes. <strong>Down is EDIT</strong>: they move, pick, and change things. Holding %(l2)s in EDIT borrows PLAY; holding %(r2)s in PLAY borrows EDIT.</p>
    <h2>The four colours</h2>
    <p>Every page in the app has four cells along the bottom of the screen: blue, green, white, orange. Each colour is one stick direction:</p>
    <ul class="colours">%(colours)s</ul>
    <p>A stick sets how fast a value moves, not where it is: push further to change faster, let go and it stays put.</p>
    <h2>The four rooms</h2>
    <ul class="rooms">%(rooms)s</ul>
    <h2>Always</h2>
    <p>%(start)s plays and stops. %(f1)s records. %(f2)s undoes. Holding %(select)s and %(start)s together for a second leaves the app.</p>
  </div>
</div>
""" % {"fig": fig, "five": five_html, "colours": col_html, "rooms": rooms_html, "l2": key_chip("L2"), "r2": key_chip("R2"),
       "start": key_chip("Start"), "f1": key_chip("F1"), "f2": key_chip("F2"), "select": key_chip("Select"),
       "gull": gull.gull_svg("point", cls="head-gull")}
    index.append({"t": "Meet the Brick", "u": "start.html", "k": "buttons Menu Select Start F1 F2 slider PLAY EDIT colours blue green white orange rooms SOUND TAPE MIX NOTES", "g": "Start"})
    return page_html("Meet the Brick - NamiReel guide", body, rel, "start", url)


def load_howto():
    items = []
    group = None
    with open(os.path.join(HERE, "content", "howto.txt"), encoding="utf-8") as f:
        for raw in f:
            line = raw.rstrip("\n")
            if not line.strip() or line.startswith("#"):
                continue
            if line.startswith("== "):
                group = line[3:].strip()
                items.append({"group": group, "q": []})
                continue
            q, _, rest = line.partition("|")
            ans, _, link = rest.partition("|")
            items[-1]["q"].append((q.strip(), ans.strip(), link.strip()))
    return items


def howto_page(url, index):
    rel = ""
    groups = load_howto()
    blocks = []
    for g in groups:
        lis = []
        for q, a, link in g["q"]:
            lis.append('<li><a href="%s"><strong>%s</strong></a> <span class="ans">%s</span></li>' % (esc(link), inline(q), inline(a)))
            index.append({"t": plain(q), "u": link, "k": plain(a), "g": "How do I"})
        blocks.append('<section class="howto-group"><h2>%s</h2><ul>%s</ul></section>' % (esc(g["group"]), "".join(lis)))
    body = """
<div class="page-head"><div><p class="kicker">Index</p><h1>How do I...</h1>
<p class="lede">The short answer, and where the long one lives. Or search: the box at the top of every page.</p></div>%s</div>
<div class="howto">%s</div>
""" % (gull.gull_svg("stand", cls="head-gull"), "".join(blocks))
    return page_html("How do I... - NamiReel guide", body, rel, "howto", url)


def search_page(url):
    rel = ""
    body = """
<div class="page-head"><div><p class="kicker">Search</p><h1>Search the guide</h1></div>%s</div>
<form class="search-big" action="search.html" method="get" role="search">
  <input type="search" name="q" id="q" placeholder="loop, undo, chords, export..." aria-label="Search the guide">
  <button type="submit">Search</button>
</form>
<div id="results" class="results" aria-live="polite"></div>
<noscript><p>Searching needs JavaScript. Without it, the <a href="howto.html">How do I...</a> page and the <a href="maps/index.html">maps</a> list everything.</p></noscript>
<script src="js/search-index.js"></script>
""" % gull.gull_svg("fly", cls="head-gull")
    return page_html("Search - NamiReel guide", body, rel, "search", url, "page-search")


# ---------------------------------------------------------------------------------------
# The printed card
# ---------------------------------------------------------------------------------------

def card_page(qs, maps, images, url):
    """Two Letter pages: the control map, and the quick-start song. Rendered to PDF by render.sh."""
    rel = "../"
    # The drawing prints at about 0.9 of these millimetres (card.css fits it to 6.6 in high), so the
    # labels come out near 8 pt and their second lines near 6.6 pt, darkened in card.css so a
    # black-and-white printer keeps them. The four colours are swatches as well as words, for the
    # same printer.
    labels = {
        "f1": ("F1", "record"), "f2": ("F2", "undo · Select+F2: redo"), "menu": ("Menu", "tap: sheet · hold: rooms"),
        "select": ("Select", "shift"), "start": ("Start", "play / stop"),
        "slider": ("slider", "up PLAY, down EDIT"),
        "ls": [(None, "left stick"), ("blue", "↔ blue"), ("green", "↕ green")],
        "rs": [(None, "right stick"), ("white", "↔ white"), ("orange", "↕ orange")],
        "up": ("D-pad", "move, or play"), "x": [(None, "X"), ("green", "green's button")], "y": [(None, "Y"), ("blue", "blue's button")],
        "a": [(None, "A"), ("orange", "orange's button")], "b": [(None, "B"), ("white", "white's button")],
    }
    layer = brick.label_layer(SPEC, labels, left_x=-5.0, font=3.1, min_gap=4.9, sub_font=2.6)
    top = -(SPEC["shoulder_view"]["depth"] + 7.0)
    sh = brick.shoulder_labels(SPEC, {"l1": ("L1", "page / bar / octave"), "l2": ("L2", "hold: borrow PLAY"), "r2": ("R2", "row 2"),
                                      "r1": ("R1", "page / bar / octave")}, top - 3.0, font=3.0)
    # Paper has no links, so the screen is the picture alone. With the link to the full-size
    # picture, the PDF also carried the address of the file it was printed from.
    shot = images.get("quickstart-07-fmaj7", rel)
    fig = brick.brick_svg(SPEC, screen=shot[0] if shot else None, slider="edit", shoulders=True,
                          margin=(38, 44, 15, 11), label_layer=layer, extra=sh, title="The Brick Pro's controls", cls="brick")
    rooms_fig = ('<div class="compass"><span class="c-n">&#8593; SOUND</span><span class="c-w">NOTES &#8592;</span>'
                 '<span class="c-m">hold %s<br>+ D-pad</span><span class="c-e">&#8594; TAPE</span><span class="c-s">&#8595; MIX</span></div>' % key_chip("Menu"))
    steps = []
    for i, r in enumerate(qs["recipes"], 1):
        lines = "".join("<li>%s</li>" % inline(st["do"]) for st in r["steps"])
        steps.append('<section class="cr"><h3><span>%d</span>%s</h3><ol>%s</ol></section>' % (i, inline(r["title"]), lines))
    code = ('<div class="qr-code big">%s</div>' % qr.qr_svg(url, "M", title="QR code: the guide's address, " + url)) if url else ""
    addr = esc(url) if url else "the guide's address goes here"
    return """<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><title>NamiReel card</title>
<link rel="stylesheet" href="%(rel)scss/card.css"></head>
<body>
<script>var m = /side=([ab])/.exec(location.search); if (m) document.body.className = "only-" + m[1];</script>
<section class="sheet side-a">
  <header><div><h1>NamiReel</h1><p>the controls</p></div>%(gull)s</header>
  <div class="map">%(fig)s</div>
  <div class="row">
    <div class="box"><h2>Change room</h2>%(rooms)s<p>Hold %(menu)s, press a direction. %(menu)s + %(l1)s / %(r1)s: the track.</p></div>
    <div class="box"><h2>Layers</h2><p>Hold %(select)s or %(r2)s and the other buttons change jobs. The hint bar at the bottom of the screen always says what each does now.</p>
    <p>Anything that removes work from the tape wants a <strong>hold</strong>: a ring fills, let go early to call it off.</p></div>
  </div>
  <div class="box wide"><h2>The four colours</h2>
  <p>The four cells along the bottom of the screen, one per stick direction: %(blue)s left &#8596;, %(green)s left &#8597;, %(white)s right &#8596;, %(orange)s right &#8597;. Push further to go faster. In SOUND and MIX, hold a cell's button (%(y)s %(x)s %(b)s %(a)s) and press the D-pad for one step.
  <strong>To leave</strong>, hold %(select)s and %(start)s together for a second: the tape saves itself.</p></div>
  <p class="fold" aria-hidden="true"></p>
</section>
<section class="sheet side-b">
  <header><div><h1>Low Tide</h1><p>a small lo-fi song in twelve recipes, from an empty tape</p></div>%(gull2)s</header>
  <div class="song">%(steps)s</div>
  <footer><div><p><strong>The guide</strong>, with a picture for every step:</p><p class="addr">%(addr)s</p></div>%(qr)s</footer>
</section>
</body></html>
""" % {"rel": rel, "fig": fig, "rooms": rooms_fig, "steps": "".join(steps), "qr": code, "addr": addr,
       "menu": key_chip("Menu"), "l1": key_chip("L1"), "r1": key_chip("R1"), "select": key_chip("Select"), "r2": key_chip("R2"),
       "start": key_chip("Start"), "a": key_chip("A"), "b": key_chip("B"), "x": key_chip("X"), "y": key_chip("Y"),
       "blue": '<span class="cchip c-blue">blue</span>', "green": '<span class="cchip c-green">green</span>',
       "white": '<span class="cchip c-white">white</span>', "orange": '<span class="cchip c-orange">orange</span>',
       "gull": gull.gull_svg("point", cls="card-gull"), "gull2": gull.gull_svg("stand", cls="card-gull")}


# ---------------------------------------------------------------------------------------

def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--shots", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--url", default="")
    ap.add_argument("--data", default="", help="the runs' data folders, one per script (default: data beside --shots)")
    args = ap.parse_args()
    out = args.out
    data = args.data or os.path.join(os.path.dirname(os.path.abspath(args.shots)), "data")
    if args.url:
        # The code every page and the card carry: checked here (finders, timing, format bits, the
        # drawing) so a broken one never ships. Decoded with two decoders when it was set up (NOTES.md).
        qr_check.check(args.url, "M")
    os.makedirs(out, exist_ok=True)
    images = Images(args.shots, out)
    index = []

    # Static files.
    for sub in ("css", "js", "img"):
        src = os.path.join(HERE, "site", sub)
        if os.path.isdir(src):
            shutil.copytree(src, os.path.join(out, sub), dirs_exist_ok=True)
    os.makedirs(os.path.join(out, "fonts"), exist_ok=True)
    for font in ("Barlow-Regular.ttf", "Barlow-SemiBold.ttf", "OFL.txt"):
        shutil.copyfile(os.path.join(PROJECT, "assets", "fonts", font), os.path.join(out, "fonts", font))
    write(out, "img/icon.svg", gull.gull_svg("stand"))

    qs = parse_content(os.path.join(HERE, "content", "quickstart.txt"))
    maps = load_maps()
    write(out, "index.html", home_page(qs, images, args.url, index))
    write(out, "start.html", start_page(images, args.url, index))
    write(out, "quickstart.html", quickstart_page(qs, images, args.url, index))
    more = parse_content(os.path.join(HERE, "content", "recipes.txt"))
    write(out, "recipes.html", recipes_page(qs, more, images, args.url))
    for i, r in enumerate(more["recipes"]):
        prev = more["recipes"][i - 1] if i > 0 else None
        nxt = more["recipes"][i + 1] if i + 1 < len(more["recipes"]) else None
        write(out, "recipes/%s.html" % r["id"], recipe_page(r, prev, nxt, images, args.url, index))
    write(out, "maps/index.html", maps_index_page(maps, args.url))
    for m in maps["maps"]:
        write(out, "maps/%s.html" % m["id"], map_page(m, images, args.url, index))
    mdoc, _ = load_modules()
    patches = patches_by_module()
    amp = dict(mdoc["amp"], group="instrument", kind="synth")
    write(out, "sounds/index.html", sounds_index_page(mdoc, images, args.url))
    write(out, "sounds/amp.html", module_page(amp, images, args.url, index, patches))
    for m in mdoc["modules"]:
        write(out, "sounds/%s.html" % m["id"], module_page(m, images, args.url, index, patches))
    upd = parse_content(os.path.join(HERE, "content", "updates.txt"))
    write(out, "updates.html", updates_page(upd, images, args.url, index))
    write(out, "whatsnew.html", whatsnew_page(args.url, index))
    write(out, "howto.html", howto_page(args.url, index))
    write(out, "search.html", search_page(args.url))
    write(out, "card/card.html", card_page(qs, maps, images, args.url))
    write(out, "js/search-index.js", "window.NR_INDEX = %s;\n" % json.dumps(index, ensure_ascii=False, separators=(",", ":")))

    if images.missing:
        print("guide: no screenshot for: " + ", ".join(sorted(set(images.missing))), file=sys.stderr)
        sys.exit(1)
    failures, checks = check_runs([qs, more, upd], mdoc, data)
    if failures:
        print("guide: a script did not end where the words say (fix the script's presses, or the words):", file=sys.stderr)
        for f in failures:
            print("  " + f, file=sys.stderr)
        sys.exit(1)
    print("guide: %d checks of the runs' tapes hold" % checks)
    pages = sum(1 for _, _, files in os.walk(out) for f in files if f.endswith(".html")) - 1
    print("guide: %d pages, %d pictures, %d search entries in %s" % (
        pages, len([v for v in images.done.values() if v]), len(index), out))


if __name__ == "__main__":
    main()
