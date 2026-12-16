#!/usr/bin/env python3
"""Host-side performance benchmarks for SSX 3 (Android) static recompilation.

One command builds and runs the whole suite from a checkout:

    python3 bench/run.py

What it measures (all production code from this tree, on generated inputs, so
no disc rip, phone or submodule is needed):

    xiso_probe     launcher IMPORTER: identify and fingerprint a picked disc image
    xiso_extract   launcher IMPORTER: extract the disc tree (large-input case)
    hdtex_hash     HD texture path: fingerprint each newly decoded texture
    hdtex_preload  HD texture path: background preload of a whole texture pack
    ui_text        in-game OPTIONS overlay: text rasterisation per 1440p frame
    perf_flip      per-presented-frame [PERF] accounting (src/perf.c)

Every workload runs in its own process and reports wall-clock time and peak
working set (RSS). Each one is run --runs times (default 5) after --warmup
unreported runs (default 1); the summary gives the median and the range so
noise is visible. The JSON results land in build/perf-bench/results.json.

Inputs live in build/perf-bench/work/ and are generated once, then reused:
  xiso_large.iso   synthetic XDVDFS image, 774 files, 235 MiB
  hdtex_pack/      256 synthetic BC7 DDS files (512x512, 64 MiB) and a map

Only the C compiler (MSVC on Windows, cc on Linux/macOS) and Python's standard
library are needed.
"""
import argparse
import json
import os
import platform
import re
import shutil
import statistics
import struct
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BENCH_DIR = ROOT / "bench"
BUILD_DIR = ROOT / "build" / "perf-bench"
WORK_DIR = BUILD_DIR / "work"
EXE = BUILD_DIR / ("bench_suite.exe" if os.name == "nt" else "bench_suite")

SOURCES = [
    "bench/bench_main.c",
    "bench/bench_common.c",
    "bench/bench_stubs.c",
    "bench/bench_xiso.c",
    "bench/bench_hdtex.c",
    "bench/bench_ui.c",
    "bench/bench_perf.c",
    "src/android/xiso.c",
    "src/vk/vkr_hdtex.c",
    "src/ui_font.c",
    "src/perf.c",
]

BENCHMARKS = [
    ("xiso_probe", "launcher IMPORTER: identify and fingerprint a picked disc image"),
    ("xiso_extract", "launcher IMPORTER: extract the disc tree (large input)"),
    ("hdtex_hash", "HD texture path: fingerprint each newly decoded texture"),
    ("hdtex_preload", "HD texture path: background preload of the whole pack"),
    ("ui_text", "in-game OPTIONS overlay: text rasterisation per 1440p frame"),
    ("perf_flip", "per-frame [PERF] accounting on every presented frame"),
]

SECTOR = 2048
XBE_SIZE = 3428352
XISO_VERSION = 1
XISO_MARKER_TEXT = b"\x5a" * 4096

HDTEX_VERSION = 1
HDTEX_FILES = 256
HDTEX_W = 512
HDTEX_H = 512
HDTEX_PAYLOAD = HDTEX_W * HDTEX_H      # BC7: one byte per pixel
HDTEX_KEY_BASE = 0x0001000000000000


# --------------------------------------------------------------------------
# Synthetic inputs
# --------------------------------------------------------------------------

def _xiso_tree():
    """The files of the synthetic disc: (relpath, size, content_kind)."""
    files = [
        ("default.xbe", XBE_SIZE, "xbe"),
        ("data/bench_marker.bin", len(XISO_MARKER_TEXT), "marker"),
    ]
    for i in range(4):
        files.append(("data/big/big%d.bin" % i, 24 * 1024 * 1024, i))
    for i in range(256):
        files.append(("data/mid/m%04d.bin" % i, 512 * 1024, i))
    for i in range(512):
        files.append(("data/small/s%04d.bin" % i, 16 * 1024, i))
    return files


def _xbe_bytes():
    xbe = bytearray(XBE_SIZE)
    xbe[0:4] = b"XBEH"
    for off, val in ((0x104, 0x00010000), (0x108, 0x1000), (0x10C, 0x003AF780),
                     (0x110, 0x184), (0x118, 0x10184),
                     (0x184 + 8, 0x4541003C), (0x10000, 0x8910408B)):
        struct.pack_into("<I", xbe, off, val)
    return bytes(xbe)


def _unit(seed):
    """A 1 MiB deterministic pattern for file content (cheap to build)."""
    base = bytes(((i * 73 + (seed % 251) * 29 + 11) & 0xFF) for i in range(256))
    return base * 4096


def _dirent(name, start, size, attrs, right):
    nb = name.encode("latin-1")
    rec = struct.pack("<HHIIBB", 0, right, start, size, attrs, len(nb)) + nb
    return rec + b"\0" * ((-len(rec)) % 4)


def _entry_len(name):
    return ((14 + len(name.encode("latin-1")) + 3) // 4) * 4


def _table(entries):
    """XDVDFS directory table: dirents chained through the right pointer."""
    out = b""
    for i, (name, start, size, attrs) in enumerate(entries):
        right = 0
        if i + 1 < len(entries):
            right = (len(out) + _entry_len(name)) // 4
        out += _dirent(name, start, size, attrs, right)
    return out


def generate_xiso(work):
    files = _xiso_tree()
    dirs = {""}
    for rel, _size, _kind in files:
        parent = os.path.dirname(rel)
        while parent:
            dirs.add(parent)
            parent = os.path.dirname(parent)

    file_start = {}
    next_sector = 33                      # sector 32 holds the volume descriptor
    for rel, size, _kind in files:
        file_start[rel] = next_sector
        next_sector += max(1, (size + SECTOR - 1) // SECTOR)

    children = {d: {"files": [], "dirs": []} for d in dirs}
    for rel, size, _kind in files:
        parent = os.path.dirname(rel)
        children[parent]["files"].append((os.path.basename(rel), size))
    for d in dirs:
        parent = os.path.dirname(d)
        if d:
            children[parent]["dirs"].append(os.path.basename(d))

    table_len = {}
    for d in dirs:
        names = [n for n, _s in children[d]["files"]] + children[d]["dirs"]
        table_len[d] = sum(_entry_len(n) for n in names)

    dir_start = {}
    for d in sorted(dirs, key=lambda p: (p.count("/"), p)):
        dir_start[d] = next_sector
        next_sector += max(1, (table_len[d] + SECTOR - 1) // SECTOR)

    tables = {}
    for d in dirs:
        entries = []
        for name, size in sorted(children[d]["files"]):
            entries.append((name, file_start[(d + "/" + name) if d else name], size, 0x20))
        for name in sorted(children[d]["dirs"]):
            sub = (d + "/" + name) if d else name
            entries.append((name, dir_start[sub], table_len[sub], 0x10))
        tables[d] = _table(entries)

    total_bytes = sum(size for _rel, size, _kind in files)
    image_bytes = next_sector * SECTOR
    path = work / "xiso_large.iso"

    xbe = _xbe_bytes()
    units = [_unit(i) for i in range(16)]
    t0 = time.time()
    with open(path, "wb") as f:
        f.truncate(image_bytes)
        for rel, size, kind in files:
            off = file_start[rel] * SECTOR
            f.seek(off)
            if kind == "xbe":
                f.write(xbe)
            elif kind == "marker":
                f.write(XISO_MARKER_TEXT)
            else:
                unit = units[kind % len(units)]
                left = size
                while left:
                    chunk = unit if left >= len(unit) else unit[:left]
                    f.write(chunk)
                    left -= len(chunk)
        vd = bytearray(SECTOR)
        vd[0:20] = b"MICROSOFT*XBOX*MEDIA"
        struct.pack_into("<II", vd, 20, dir_start[""], table_len[""])
        f.seek(32 * SECTOR)
        f.write(vd)
        for d in sorted(dirs, key=lambda p: (p.count("/"), p)):
            f.seek(dir_start[d] * SECTOR)
            f.write(tables[d])

    manifest = {
        "version": XISO_VERSION,
        "image_bytes": image_bytes,
        "total_bytes": total_bytes,
        "file_count": len(files),
    }
    with open(work / "xiso_manifest.json", "w") as f:
        json.dump(manifest, f)
    print("inputs: wrote %s (%.1f MiB, %d files, %.1f s)" % (
        path.name, image_bytes / 1048576.0, len(files), time.time() - t0))
    return manifest


def _xiso_ok(work):
    try:
        with open(work / "xiso_manifest.json") as f:
            m = json.load(f)
        if m.get("version") != XISO_VERSION:
            return False
        return (work / "xiso_large.iso").stat().st_size == m.get("image_bytes")
    except (OSError, ValueError):
        return False


def ensure_xiso(work):
    if not _xiso_ok(work):
        return generate_xiso(work)
    with open(work / "xiso_manifest.json") as f:
        return json.load(f)


def _dds_header():
    h = bytearray(148)
    h[0:4] = b"DDS "
    struct.pack_into("<I", h, 4, 124)             # dwSize
    struct.pack_into("<I", h, 8, 0x1007)          # dwFlags
    struct.pack_into("<I", h, 12, HDTEX_H)        # dwHeight
    struct.pack_into("<I", h, 16, HDTEX_W)        # dwWidth
    struct.pack_into("<I", h, 20, HDTEX_PAYLOAD)  # dwPitchOrLinearSize
    struct.pack_into("<I", h, 28, 1)              # dwMipMapCount
    struct.pack_into("<I", h, 76, 32)             # ddspf.dwSize
    struct.pack_into("<I", h, 80, 4)              # DDPF_FOURCC
    h[84:88] = b"DX10"
    struct.pack_into("<I", h, 128, 98)            # DXGI_FORMAT_BC7_UNORM
    struct.pack_into("<I", h, 132, 3)             # D3D10_RESOURCE_DIMENSION_TEXTURE2D
    return bytes(h)


def generate_hdtex(work):
    pack = work / "hdtex_pack"
    pack.mkdir(parents=True, exist_ok=True)
    header = _dds_header()
    payload = bytes(((i * 31 + 7) & 0xFF) for i in range(256)) * (HDTEX_PAYLOAD // 256)
    t0 = time.time()
    lines = []
    for i in range(HDTEX_FILES):
        name = "tex_%04d.dds" % i
        key = HDTEX_KEY_BASE + i
        lines.append("%016x %s\n" % (key, name))
        with open(pack / name, "wb") as f:
            f.write(header)
            f.write(payload)
    with open(pack / "ssx3_map.txt", "w") as f:
        f.writelines(lines)
    manifest = {
        "version": HDTEX_VERSION,
        "files": HDTEX_FILES,
        "payload_bytes": HDTEX_FILES * HDTEX_PAYLOAD,
    }
    with open(work / "hdtex_manifest.json", "w") as f:
        json.dump(manifest, f)
    print("inputs: wrote hdtex_pack (%d DDS, %.1f MiB, %.1f s)" % (
        HDTEX_FILES, (HDTEX_FILES * (148 + HDTEX_PAYLOAD)) / 1048576.0, time.time() - t0))
    return manifest


def _hdtex_ok(work):
    try:
        with open(work / "hdtex_manifest.json") as f:
            m = json.load(f)
        if m.get("version") != HDTEX_VERSION:
            return False
        pack = work / "hdtex_pack"
        first = pack / "tex_0000.dds"
        last = pack / ("tex_%04d.dds" % (HDTEX_FILES - 1))
        return (pack / "ssx3_map.txt").exists() and first.stat().st_size == 148 + HDTEX_PAYLOAD \
            and last.stat().st_size == 148 + HDTEX_PAYLOAD
    except (OSError, ValueError):
        return False


def ensure_hdtex(work):
    if not _hdtex_ok(work):
        return generate_hdtex(work)
    with open(work / "hdtex_manifest.json") as f:
        return json.load(f)


# --------------------------------------------------------------------------
# Build
# --------------------------------------------------------------------------

def _find_vcvars():
    pf86 = os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")
    pf = os.environ.get("ProgramFiles", r"C:\Program Files")
    vswhere = Path(pf86) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    if vswhere.exists():
        try:
            out = subprocess.check_output(
                [str(vswhere), "-latest", "-products", "*",
                 "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                 "-property", "installationPath"],
                stderr=subprocess.DEVNULL, timeout=30)
            for line in out.decode(errors="replace").splitlines():
                cand = Path(line.strip()) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
                if cand.exists():
                    return cand
        except (OSError, subprocess.SubprocessError):
            pass
    for base in (pf, pf86):
        for edition in ("Community", "Professional", "Enterprise", "BuildTools"):
            cand = Path(base) / "Microsoft Visual Studio" / "2022" / edition / \
                "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
            if cand.exists():
                return cand
    return None


def _run(cmd, cwd=None, timeout=300):
    proc = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          timeout=timeout)
    return proc.returncode, proc.stdout.decode(errors="replace")


def build_windows():
    vcvars = _find_vcvars()
    if not vcvars:
        sys.exit("error: Visual Studio 2022 with the C++ workload (vcvars64.bat) not found; "
                 "run from a Developer Command Prompt or install the C++ workload")
    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    obj = BUILD_DIR / "obj"
    if obj.exists():
        shutil.rmtree(obj)
    obj.mkdir()
    inc = [BENCH_DIR, BENCH_DIR / "compat" / "msvc", ROOT / "src",
           ROOT / "src" / "android", ROOT / "src" / "vk"]
    args = ["cl", "/nologo", "/O2", "/W3", "/std:c11",
            "/D_CRT_SECURE_NO_WARNINGS", "/D_CRT_NONSTDC_NO_DEPRECATE"]
    for d in inc:
        args += ["/I", str(d)]
    args += ["/Fe:" + str(EXE), "/Fo" + str(obj) + os.sep]
    args += [str(ROOT / s) for s in SOURCES]
    args += ["/link", "psapi.lib"]
    bat = BUILD_DIR / "build.bat"
    lines = [
        "@echo off",
        'call "%s" >nul 2>nul' % vcvars,
        "if errorlevel 1 exit /b 1",
        'cd /d "%s"' % BUILD_DIR,
        " ".join('"%s"' % a if (" " in a or "\\" in a and not a.startswith("/")) else a
                 for a in args),
    ]
    bat.write_text("\r\n".join(lines) + "\r\n", encoding="ascii")
    rc, out = _run(["cmd.exe", "/c", str(bat)], cwd=str(ROOT))
    if rc != 0 or not EXE.exists():
        sys.stdout.write(out)
        sys.exit("error: MSVC build failed (rc=%d)" % rc)
    ver_bat = BUILD_DIR / "ccver.bat"
    ver_bat.write_text('@echo off\r\ncall "%s" >nul 2>nul\r\ncl 2>&1\r\n' % vcvars,
                       encoding="ascii")
    _rc, vout = _run(["cmd.exe", "/c", str(ver_bat)], cwd=str(BUILD_DIR))
    version = ""
    for line in vout.splitlines():
        if "Version" in line:
            version = line.strip()
            break
    return version or "MSVC"


def build_posix():
    cc = os.environ.get("CC") or shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
    if not cc:
        sys.exit("error: no C compiler found (set CC or install cc/gcc/clang)")
    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    cmd = [cc, "-O2", "-std=gnu11", "-Wall", "-Wextra", "-pthread",
           "-I", str(BENCH_DIR), "-I", str(BENCH_DIR / "compat" / "posix"),
           "-I", str(ROOT / "src"), "-I", str(ROOT / "src" / "android"),
           "-I", str(ROOT / "src" / "vk"),
           "-o", str(EXE)] + [str(ROOT / s) for s in SOURCES] + ["-lm"]
    rc, out = _run(cmd, cwd=str(ROOT))
    if rc != 0 or not EXE.exists():
        sys.stdout.write(out)
        sys.exit("error: C build failed (rc=%d)" % rc)
    _rc, vout = _run([cc, "--version"], cwd=str(ROOT), timeout=30)
    return (vout.splitlines() or [cc])[0].strip()


def build():
    ver = build_windows() if os.name == "nt" else build_posix()
    try:
        (BUILD_DIR / "compiler.txt").write_text(ver + "\n")
    except OSError:
        pass
    return ver


# --------------------------------------------------------------------------
# Run and aggregate
# --------------------------------------------------------------------------

def _cleanup_extract(work):
    shutil.rmtree(work / "xiso_out", ignore_errors=True)


def _parse_detail(detail):
    return dict((k, v) for k, v in re.findall(r"(\w+)=([^\s]+)", detail))


def validate(name, rec, manifests):
    d = _parse_detail(rec.get("detail", ""))
    if name == "xiso_extract":
        want = manifests["xiso"]
        if int(d.get("files", -1)) != want["file_count"] or \
                int(d.get("total_bytes", -1)) != want["total_bytes"]:
            raise SystemExit("xiso_extract reported %s, manifest expects files=%d total_bytes=%d" % (
                rec.get("detail"), want["file_count"], want["total_bytes"]))
    if name == "hdtex_preload":
        want = manifests["hdtex"]
        if int(d.get("textures", -1)) != want["files"]:
            raise SystemExit("hdtex_preload reported %s, manifest expects %d textures" % (
                rec.get("detail"), want["files"]))
    if name == "xiso_probe":
        if "title=0x4541003C" not in rec.get("detail", ""):
            raise SystemExit("xiso_probe detail does not name the PAL title: %s" % rec.get("detail"))


def _invoke(exe, name, work, manifests):
    if name == "xiso_extract":
        _cleanup_extract(work)
    try:
        proc = subprocess.run([str(exe), name, str(work)], stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE, timeout=900)
    except subprocess.TimeoutExpired:
        _cleanup_extract(work)
        sys.exit("error: %s timed out after 900 s" % name)
    if name == "xiso_extract":
        _cleanup_extract(work)
    stdout = proc.stdout.decode(errors="replace")
    stderr = proc.stderr.decode(errors="replace")
    payload = None
    for line in stdout.splitlines():
        if line.startswith("BENCH_RESULT "):
            payload = line[len("BENCH_RESULT "):]
    if proc.returncode != 0 or payload is None:
        sys.stdout.write(stdout)
        sys.stderr.write(stderr)
        sys.exit("error: benchmark %s failed (exit %d)" % (name, proc.returncode))
    rec = json.loads(payload)
    validate(name, rec, manifests)
    return rec


def run_suite(names, runs, warmup, work, exe, manifests):
    results = []
    for name in names:
        for _w in range(warmup):
            _invoke(exe, name, work, manifests)      # warm caches, not reported
        rows = []
        for i in range(1, runs + 1):
            rec = _invoke(exe, name, work, manifests)
            rows.append(rec)
            print("  %-13s run %d/%d  %9.2f ms  peak %8.2f MiB  %s" % (
                name, i, runs, rec["wall_ms"], rec["peak_kb"] / 1024.0, rec.get("detail", "")))
            sys.stdout.flush()
        wall = [r["wall_ms"] for r in rows]
        peak = [r["peak_kb"] for r in rows]
        results.append({
            "bench": name,
            "runs": rows,
            "wall_ms": {"median": statistics.median(wall), "min": min(wall), "max": max(wall)},
            "peak_kb": {"median": statistics.median(peak), "min": min(peak), "max": max(peak)},
        })
    return results


def print_summary(results, runs, env):
    print("")
    print("environment: %s | %s logical CPUs | python %s" % (
        env["platform"], env["cpu_count"], env["python"]))
    print("compiler:    %s" % env["compiler"])
    print("runs per benchmark: %d" % runs)
    print("")
    print("%-14s %10s %10s %10s %14s %12s %12s" % (
        "benchmark", "median ms", "min ms", "max ms", "median peak MiB", "min MiB", "max MiB"))
    for r in results:
        w = r["wall_ms"]
        p = r["peak_kb"]
        print("%-14s %10.2f %10.2f %10.2f %14.2f %12.2f %12.2f" % (
            r["bench"], w["median"], w["min"], w["max"],
            p["median"] / 1024.0, p["min"] / 1024.0, p["max"] / 1024.0))
    print("")


def main():
    ap = argparse.ArgumentParser(description="Build and run the SSX 3 host benchmark suite.")
    ap.add_argument("--runs", type=int, default=5,
                    help="runs per benchmark (default 5; at least 3 for a usable median)")
    ap.add_argument("--warmup", type=int, default=1,
                    help="unreported warm-up runs per benchmark (default 1)")
    ap.add_argument("--only", metavar="NAME", action="append", default=None,
                    help="run only this benchmark (repeatable): " +
                         ", ".join(n for n, _ in BENCHMARKS))
    ap.add_argument("--no-build", action="store_true", help="use the existing executable")
    ap.add_argument("--json", metavar="PATH", default=str(BUILD_DIR / "results.json"),
                    help="where to write the JSON results")
    args = ap.parse_args()
    if args.runs < 1:
        sys.exit("error: --runs must be at least 1")
    if args.warmup < 0:
        sys.exit("error: --warmup must not be negative")
    valid = [n for n, _ in BENCHMARKS]
    names = args.only if args.only else valid
    for n in names:
        if n not in valid:
            sys.exit("error: unknown benchmark %r (choose from %s)" % (n, ", ".join(valid)))

    WORK_DIR.mkdir(parents=True, exist_ok=True)

    if args.no_build and EXE.exists():
        try:
            compiler = (BUILD_DIR / "compiler.txt").read_text().strip()
        except OSError:
            compiler = "(existing build)"
    else:
        print("building %s ..." % EXE.name)
        compiler = build()

    manifests = {}
    if any(n.startswith("xiso_") for n in names):
        manifests["xiso"] = ensure_xiso(WORK_DIR)
    if any(n.startswith("hdtex_") for n in names):
        manifests["hdtex"] = ensure_hdtex(WORK_DIR)

    env = {
        "platform": platform.platform(),
        "cpu_count": os.cpu_count() or 0,
        "python": platform.python_version(),
        "compiler": compiler,
    }
    print("running %d benchmark(s) x %d run(s), %d warm-up ..." % (len(names), args.runs, args.warmup))
    t0 = time.time()
    results = run_suite(names, args.runs, args.warmup, WORK_DIR, EXE, manifests)
    print_summary(results, args.runs, env)

    out = {
        "generated": time.strftime("%Y-%m-%dT%H:%M:%S"),
        "environment": env,
        "runs_per_benchmark": args.runs,
        "warmup_runs": args.warmup,
        "elapsed_s": round(time.time() - t0, 2),
        "benchmarks": dict((r["bench"], {
            "runs": r["runs"],
            "wall_ms": r["wall_ms"],
            "peak_kb": r["peak_kb"],
        }) for r in results),
    }
    path = Path(args.json)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(out, indent=2) + "\n")
    print("results: %s" % path)


if __name__ == "__main__":
    main()
