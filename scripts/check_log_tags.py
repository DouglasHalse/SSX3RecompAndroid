#!/usr/bin/env python3
"""Check that every raw "[TAG]" stderr line has a grade in src/log.c k_tags.

Raw fprintf(stderr, "[TAG] ...") lines are graded by the log pump from the
k_tags table in src/log.c; a tag with no entry falls through to DEBUG and is
hidden at the default INFO level. Scan the C sources for those literals,
compare with the table, print the missing tags and exit non-zero.

    python scripts/check_log_tags.py            # the port's src/
    python scripts/check_log_tags.py --toolkit  # also third_party/xboxrecomp/src

Tags that stay DEBUG on purpose are listed in SKIP (opt-in RECOMP_*_TRACE /
*_STATS / *_DIAG diagnostics and other internal traces); they are printed so
the list stays visible.
"""
import argparse
import os
import re
import sys

# Graded DEBUG by the "[TAG]" fallback on purpose: opt-in diagnostics and
# internal traces (shown at RECOMP_LOG_LEVEL=debug/trace, never at INFO).
SKIP = set("""
[TRACE] [KERNEL] [CS] [PATH] [FILE] [HEAP] [BRIDGE] [OHCI] [OHCI0] [USB]
[DPC] [STATE] [DRAWDIST] [BLOCK-RESCUE] [VKTRACE] [KTRACE] [PROF]
[ACTION] [AUTONAV] [BANK] [BLOCK] [CEND-RACE] [CHUNK] [CLEARLOG] [CONSTS]
[DL] [DRAWLIST] [DYN] [EAOVERLAP] [EAREAD] [FEPROBE] [FOG] [FRAMETIMER]
[GLITCH] [GUESTCPU-STATS] [GUEST] [HFCHECK] [HFJUMPC] [HFJUMP] [HFPS]
[HFTIME] [HUD-FLICKER] [HUD] [INGAMESCREEN] [JOBS] [JOB] [MBLUR-PROGS]
[MBLUR-RIDERS] [MBLUR-TEST] [MBLUR2] [MBLUR] [MX] [OVL] [PAD] [PAGE] [POOL]
[PRIMLOG] [PROJ] [RING] [ROW] [SCAN] [SELFTEST] [SM] [SPIKE] [STATION]
[STREAM-OVERLAP] [STREAMDUMP] [STREAM] [STRMEV] [STRMRING] [STRMTRACE] [STRM]
[UI2] [UI] [VK-STAGES] [VKRSTAT] [VKRTRACE] [WEB] [WGR]
""".split())

# A tag at the start of the first literal of fprintf(stderr, ...) is what
# k_tags sees; an indented literal is a continuation line (it takes the
# level of the line above) and a tag inside the message matches nothing.
CALL = re.compile(r'\bfprintf\s*\(\s*stderr\s*,\s*')
FIRST_LIT = re.compile(r'"((?:[^"\\]|\\.)*)"')
FPUTS = re.compile(r'\bfputs\s*\(\s*"((?:[^"\\]|\\.)*)"\s*,\s*stderr\s*\)')
TAG = re.compile(r'^\[([A-Z][A-Z0-9_-]{1,15})\]')
KTAG = re.compile(r'\{\s*"((?:[^"\\]|\\.)*)"\s*,\s*LOG_[A-Z]+\s*\}')


def strip_comments(text):
    """Blank out C comments, keeping string literals and line numbers."""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == '"' or c == "'":
            j = i + 1
            while j < n:
                if text[j] == "\\":
                    j += 2
                    continue
                if text[j] == c:
                    break
                j += 1
            out.append(text[i:j + 1])
            i = j + 1
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append("\n" * text.count("\n", i, j))
            i = j
        elif text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def scan_file(path, found):
    try:
        text = strip_comments(open(path, encoding="utf-8", errors="replace").read())
    except OSError:
        return
    for m in CALL.finditer(text):
        lm = FIRST_LIT.match(text, m.end())
        if not lm:
            continue
        tm = TAG.match(lm.group(1))
        if tm:
            found.setdefault("[" + tm.group(1) + "]", set()).add(path)
    for m in FPUTS.finditer(text):
        tm = TAG.match(m.group(1))
        if tm:
            found.setdefault("[" + tm.group(1) + "]", set()).add(path)


def scan_tree(root, found):
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = sorted(d for d in dirnames if d not in (".git", "build", "build-android"))
        for name in sorted(filenames):
            if name.endswith(".c"):
                scan_file(os.path.join(dirpath, name), found)


def k_tags_of(log_c):
    text = open(log_c, encoding="utf-8", errors="replace").read()
    m = re.search(r'k_tags\[\]\s*=\s*\{(.*?)\n\}\s*;', text, re.S)
    if not m:
        return set()
    tags = set()
    for km in KTAG.finditer(strip_comments(m.group(1))):
        for tm in re.finditer(r'\[([A-Z][A-Z0-9_-]{0,32})\]', km.group(1)):
            tags.add("[" + tm.group(1) + "]")
    return tags


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--toolkit", action="store_true", help="also scan third_party/xboxrecomp/src")
    ap.add_argument("--root", default=os.path.dirname(here))
    args = ap.parse_args()

    root = os.path.abspath(args.root)
    known = {t.upper() for t in k_tags_of(os.path.join(root, "src", "log.c"))}
    found = {}
    scan_tree(os.path.join(root, "src"), found)
    if args.toolkit:
        tk = os.path.join(root, "third_party", "xboxrecomp", "src")
        if os.path.isdir(tk):
            scan_tree(tk, found)
    skip = {t.upper() for t in SKIP}

    missing, skipped = [], []
    for tag in sorted(found):
        if tag.upper() in known:
            continue
        (skipped if tag.upper() in skip else missing).append(tag)

    print("k_tags entries: %d" % len(known))
    print("raw tags found: %d" % len(found))
    if skipped:
        print("skip list (%d, DEBUG on purpose): %s" % (len(skipped), " ".join(skipped)))
    if missing:
        print("MISSING from src/log.c k_tags (%d):" % len(missing))
        for tag in missing:
            files = sorted(os.path.relpath(p, root).replace("\\", "/") for p in found[tag])
            more = " ..." if len(files) > 3 else ""
            print("  %-18s %s%s" % (tag, ", ".join(files[:3]), more))
        return 1
    print("0 missing")
    return 0


if __name__ == "__main__":
    sys.exit(main())
