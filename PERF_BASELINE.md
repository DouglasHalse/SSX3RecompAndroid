# Performance baseline — host benchmark suite

Snapshot 2026-12-15, measured on branch `perf/benchmarks` at commit `b800656`
(based on `main` at `4c4d688`). The suite lives in `bench/` and is run with
one command:

```sh
python3 bench/run.py
```

It builds `bench_suite` from the current checkout, generates its synthetic
inputs under `build/perf-bench/work/` (~300 MB, git-ignored; generated once and
reused), warms each workload once, then runs every benchmark 5 times in its own
process. It needs a C compiler (MSVC 2022 with the C++ workload on Windows; the
script finds `vcvars64.bat` itself; `cc`/`gcc`/`clang` on Linux/macOS) and
Python 3's standard library — no disc rip, phone, submodule or generated game
code. The JSON for the run lands in `build/perf-bench/results.json`.

Options: `--runs N` (default 5), `--warmup N` (default 1), `--only NAME`
(repeatable), `--no-build`, `--json PATH`.

Every benchmark reports **wall-clock time** (monotonic clock around the
production function only; input generation and verification are outside the
timer) and **peak working set** (`PeakWorkingSetSize` on Windows, `ru_maxrss` on
POSIX) of its process. Each process measures one workload, so the peak is not
shared between workloads. The floor of ~3.5 MiB is the process and C runtime
itself.

## What each benchmark is, and which user-visible scenario it stands for

| benchmark | user-visible scenario | production code exercised | workload |
|---|---|---|---|
| `xiso_probe` | **Android launcher → IMPORT**: the player picks their own `.iso`/`.xiso`; the app reads its filesystem and fingerprints `default.xbe` against the PAL disc, refusing a wrong region before extracting anything | `src/android/xiso.c` `xiso_probe` (called from `src/android/xiso_jni.c`); 200 probes per run, because one probe is only a few directory reads | synthetic 235.4 MiB XDVDFS image, 774 files (warm page cache) |
| `xiso_extract` | **Android launcher → IMPORT**: the same flow after the check passes; every file is copied to app storage (the real disc is ~2.3 GB) — a first-run wait | `src/android/xiso.c` `xiso_extract` | **large-input case**: the same 235.4 MiB image, 774 files in nested folders, 246,702,080 bytes extracted and verified (marker file byte check + reported file count/total) |
| `hdtex_hash` | **Gameplay with HD textures or `RECOMP_TEX_DUMP` on**: when the renderer decodes a texture for the first time it fingerprints the A8R8G8B8 pixels, on the frame that texture first appears | `src/vk/vkr_hdtex.c` `hdtex_key`, called from `src/vk/vkr_backend.c:907` | 256 textures of 512×512 A8R8G8B8 = 256 MiB hashed |
| `hdtex_preload` | **HD texture pack during a race**: at race start / first use the whole mapped pack is read into memory by the background preload thread (added to stop first-use texture loads stalling frames); memory stays resident for the session | `src/vk/vkr_hdtex.c` `hdtex_preload_wait` + preload thread (`init`, `load_map`, `read_entry`); `vkr_hdtex.c` runs its real `ssx3_map.txt` parser, `qsort`, map lookup and DDS header decoding | synthetic pack: 256 BC7 DDS files, 512×512, 64 MiB payload, plus its `ssx3_map.txt` |
| `ui_text` | **Port-drawn screens while playing**: the in-game OPTIONS overlay (F10 / pad Back / OPTIONS pill) is painted over the presented frame every frame while open; its labels, values, help and hint go through the port's own text rasteriser (also used by the game's Options page) | `src/ui_font.c` `ui_text`/`ui_text_w`/`ui_text_h`, layout and string sizes from `src/in_game_menu.c` at 1440p | 120 frames at 2560×1440, 24 strings per frame (title, 9 setting rows with values and `<`/`>` marks, help line, key hint) |
| `perf_flip` | **Playing normally with the session log / performance report**: `[PERF]` lines (average FPS, 1% low, worst frame, hitches, slow stretches — the numbers quoted in issues #44/#45/#48) are updated on every presented frame | `src/perf.c` `ssx3_PerfFlip`, called from `src/vk/vkr_backend.c:3105` | 2,000,000 flips |

Deliberately **not** in this suite (they need what a fresh checkout does not
have):

- `tools/bench.ps1` — the real-game frame-time benchmark on Windows (boots the
  built game into a race and parses `[FRAMES]`). Use it to prove an FPS change
  on a full game build; it needs `src/recomp/gen/`, the owner's disc rip and a
  build.
- `scripts/perf_bench.sh`, `scripts/perf_probe.sh` — on-phone FPS / GPU time /
  battery / thermal sampling over adb (`docs/android/PERF.md`); they need an
  installed APK and a phone. Note `docs/REGRESSION-GATE.md` records
  `perf_bench.sh` as stale (wrong activity, removed env var, wrong field).
- `tests/` unit tests (`gpu_profile_test`, `mods_list_test`,
  `hdtex_dump_test`, `tests/xiso/run.sh`) — correctness tests, not timing;
  unchanged. This suite extends the XISO test's synthetic-image idea to a
  large disc-sized image.

## Machine and toolchain

Measured with the default command on the machine below; no other heavy work
running, work directory on the local SSD:

| | |
|---|---|
| Date | 2026-12-15 (W. Europe Standard Time) |
| OS | Microsoft Windows 11 Home, version 10.0.26300, build 26300 (`ver`: 10.0.26300.10251) |
| CPU | AMD Ryzen 7 9800X3D 8-Core Processor — 8 cores, 16 logical CPUs |
| Memory | 32 GB (33,432,834,048 bytes reported by Win32_ComputerSystem) |
| Disk (work dir) | C: — KINGSTON SFYRD4000G, NVMe SSD, NTFS |
| GPU | NVIDIA GeForce RTX 3080 Ti + AMD Radeon integrated (unused: these benchmarks make no GPU calls) |
| Compiler | Microsoft (R) C/C++ Optimizing Compiler Version 19.44.35222 for x64 (Visual Studio 2022 Community, `vcvars64.bat`), flags `cl /nologo /O2 /W3 /std:c11 /D_CRT_SECURE_NO_WARNINGS /D_CRT_NONSTDC_NO_DEPRECATE` |
| Python | 3.9.13 (64-bit, Windows) |
| Commit measured | `b800656` on `perf/benchmarks` (parent `4c4d688` on `main`) |
| Suite run time | 4.3 s for 6 benchmarks × (1 warm-up + 5 measured runs), after the build and input generation |

Fresh-checkout check: `git archive perf/benchmarks` extracted into an empty
temporary directory, then `python3 bench/run.py` there — built with MSVC,
generated both inputs, ran all six benchmarks, exit status 0.

## Baseline numbers

Command for the table below (from the repository root, commit `b800656`):

```sh
python3 bench/run.py
```

Median and range over 5 runs per benchmark; peak memory is the process peak
working set. "MiB" = KiB/1024 as printed by the harness.

| benchmark | wall median (ms) | wall range (ms) | peak median (MiB) | peak range (MiB) | derived |
|---|---:|---:|---:|---:|---|
| `xiso_probe` | 1.85 | 1.84–1.86 | 3.55 | 3.55–3.55 | 9.24 µs per probe (200 probes/run) |
| `xiso_extract` | 412.01 | 409.70–415.37 | 5.27 | 5.27–5.27 | 246,702,080 B in 412 ms = 598.8 MB/s extracted (read + write) |
| `hdtex_hash` | 51.71 | 51.46–52.47 | 4.45 | 4.45–4.45 | 256 MiB / 51.7 ms = 4951 MiB/s; 0.202 ms per 512×512 texture |
| `hdtex_preload` | 24.33 | 23.63–24.67 | 67.69 | 67.69–67.69 | 64 MiB pack loaded from warm cache at 2630 MiB/s; peak = 64 MiB payload + ~3.7 MiB process |
| `ui_text` | 65.61 | 64.78–69.14 | 17.56 | 17.56–17.56 | 120 frames → 0.547 ms per 1440p frame, 22.8 µs per string (24 strings/frame) |
| `perf_flip` | 49.47 | 49.04–49.53 | 3.49 | 3.49–3.49 | 24.7 ns per presented frame |

Per-run wall times (ms), the noise behind the ranges:

| benchmark | run 1 | run 2 | run 3 | run 4 | run 5 |
|---|---:|---:|---:|---:|---:|
| `xiso_probe` | 1.854 | 1.836 | 1.848 | 1.857 | 1.847 |
| `xiso_extract` | 412.014 | 409.697 | 415.374 | 411.957 | 414.174 |
| `hdtex_hash` | 51.708 | 52.465 | 51.535 | 51.711 | 51.460 |
| `hdtex_preload` | 23.638 | 24.672 | 24.646 | 23.632 | 24.330 |
| `ui_text` | 69.138 | 66.159 | 65.610 | 65.275 | 64.776 |
| `perf_flip` | 49.041 | 49.530 | 49.474 | 49.117 | 49.505 |

Peak values per run are in `build/perf-bench/results.json`.

### Reading the numbers

- **`xiso_probe`** is CPU and directory-walk cost (a warm page cache turns the
  probe into a handful of directory-table reads plus the small XBE header and
  certificate reads; the extracted data itself is not read). On a phone the
  latency of picking an image is dominated by storage; the host number is the
  floor of the code itself.
- **`xiso_extract`** is the large-input case and is I/O-bound: 235 MiB is read
  from the image and 235 MiB written to the output directory per run (the
  output is deleted between runs). The 246,702,080 bytes and 774 files it
  reports are checked against the generated image's manifest so a short
  extraction fails the run.
- **`hdtex_hash`** is pure CPU: 256 textures of 512×512 pixels, one MiB each, at
  ~5.0 GiB/s on this CPU. In the game this runs once per newly decoded texture
  on its first frame.
- **`hdtex_preload`** is the pack's memory and load cost: 256 DDS files, 64 MiB
  of BC7 payload read and kept in heap; the peak working set (67.7 MiB) is the
  cost the pack adds to the process while HD textures are on.
- **`ui_text`** draws the options overlay's 24 strings per frame at 2560×1440
  and rasterises them on the CPU (~0.55 ms/frame, 3.3% of a 16.7 ms frame
  budget). It is the port's own overlay, not the GPU-rendered game.
- **`perf_flip`** is per-presented-frame bookkeeping, ~24.7 ns, i.e. 1.5 µs of
  work per second at 60 FPS — negligible next to frame time, which is what the
  accounting is there to measure.

## Measuring a change

1. Make the change on a branch (the suite compiles `src/android/xiso.c`,
   `src/vk/vkr_hdtex.c`, `src/ui_font.c`, `src/perf.c` from the checkout on
   every run, so no stale objects).
2. Run `python3 bench/run.py` from the same checkout and the same work
   directory before and after; compare the **median**, and treat non-overlapping
   ranges as the signal, overlapping ranges as noise. `--only <name>` runs one
   workload (e.g. `python3 bench/run.py --only ui_text`).
3. For a full-game FPS claim, the frame-time benchmarks above (`tools/bench.ps1`
   on Windows, the phone harness) are the ones that exercise the actual
   Vulkan/toolkit frame path; this suite covers the host-measurable CPU paths.

## Noise and caveats

- **Disk-bound extraction.** `xiso_extract` varied by more than the other
  workloads: the same command in a freshly extracted checkout put its work
  directory under the temp folder and measured a 328 ms median (319–343 ms),
  while the worktree runs above measured 412 ms (410–415 ms) and earlier runs
  there 409–426 ms. That is file system/directory state, not code — compare A/B
  numbers from the same work directory and machine. The 235 MiB image is a
  scaled synthetic stand-in for the real ~2.3 GB disc; the code path is
  identical.
- **Cache warmth.** The harness runs one unreported warm-up per benchmark so
  that the first, cold read of the newly generated inputs is not part of the
  reported median (without it, the first `hdtex_preload` after generating the
  64 MiB pack has been ~0.6 s instead of ~24 ms). The reported numbers are
  therefore warm-cache host numbers; on a phone the pack is read from flash
  once at preload.
- **Small-workload resolution.** `xiso_probe` repeats its probe 200 times so
  the measured interval is milliseconds rather than tens of microseconds;
  `perf_flip` does 2,000,000 flips for the same reason.
- **Process peak, not device RSS.** Peak working set is per process on the
  host (Windows `PeakWorkingSetSize`), not Android PSS. The 3.5–4.5 MiB
  baselines are the process/CRT overhead plus each workload's own buffers.
- **No GPU, no audio, no Vulkan.** The suite cannot stand in for on-device
  FPS, GPU time, thermal behaviour or audio; those are measured by the tools
  listed above with the game build installed.
- **Peak memory per run** is stable to a few KiB because allocation is
  deterministic; the wall-clock range is the metric that moves with machine
  noise.
