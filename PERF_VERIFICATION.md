# Performance verification — host benchmark suite re-run

2026-12-15, on `perf/optimizations` (code at `9d7e4b7`; this file is the
commit after it; based on `main` at `4c4d688`), which includes the
`perf/benchmarks` suite (`bench/`, `PERF_BASELINE.md`).

## Method

Baseline and after were measured on the same machine, in the same worktree and
work directory, with the command `PERF_BASELINE.md` names:

    python3 bench/run.py

The baseline checkout was `9c8990b` (`main` + the two `perf/benchmarks`
commits); the after checkout was `3b6158d` (the optimization commits with the
benchmark and issue-audit branches merged). The final code commit `9d7e4b7`
differs from the measured after commit only in files the suite does not
compile; the measured sources and `bench/` have identical git blob hashes on
both sides:

| source | blob hash |
|---|---|
| `src/android/xiso.c` | `bb802ae91e6fa6546c8a2f6ca7246d6166d38959` |
| `src/vk/vkr_hdtex.c` | `94ca999689e96a50209de8a0ef9351cf3eb2e82b` |
| `src/ui_font.c` | `22fadbaa792e73460413d8f7e10e78cb4659c9bc` |
| `src/perf.c` | `3a70f3f83be4ea7c248b8b43c06f57f079739162` |

Three invocations per side, each with 5 measured runs (and 1 warm-up), were run
alternately: base, after, base, after, base, after. The generated inputs under
`build/perf-bench/work/` were kept between sides. Machine and toolchain as in
`PERF_BASELINE.md`: Ryzen 7 9800X3D, Windows 11 10.0.26300, MSVC 19.44.35222,
Python 3.9.13.

## Results

Pooled over 15 runs per side (3 invocations x 5 runs). Peak is the process peak
working set. "Baseline" is the re-run in the same work directory; the recorded
values in `PERF_BASELINE.md` (commit `b800656`) are shown for reference.

| benchmark | baseline median (ms) | baseline range | after median (ms) | after range | change | baseline peak (MiB) | after peak (MiB) | change | recorded baseline median |
|---|---:|---|---:|---|---:|---:|---:|---:|---:|
| `xiso_probe` | 1.84 | 1.83-1.89 | 1.86 | 1.83-2.12 | +1.0% | 3.55 | 3.55 | 0.0% | 1.85 |
| `xiso_extract` | 412.17 | 406.30-434.10 | 411.27 | 403.21-431.67 | -0.2% | 5.27 | 5.27 | 0.0% | 412.01 |
| `hdtex_hash` | 51.79 | 51.48-52.45 | 51.78 | 51.44-53.07 | -0.0% | 4.45 | 4.45 | 0.0% | 51.71 |
| `hdtex_preload` | 23.63 | 22.58-24.92 | 24.32 | 22.68-25.06 | +2.9% | 67.69 | 67.69 | 0.0% | 24.33 |
| `ui_text` | 65.31 | 64.70-66.14 | 65.03 | 64.75-66.11 | -0.4% | 17.56 | 17.56 | 0.0% | 65.61 |
| `perf_flip` | 49.25 | 49.02-49.77 | 49.36 | 49.10-49.82 | +0.2% | 3.49 | 3.49 | 0.0% | 49.47 |

`hdtex_preload` was the one benchmark above 1 % on the 15-run pool. Five more
`--only hdtex_preload` invocations per side (40 runs per side in total) gave
baseline median 23.98 ms (range 22.58-25.09) and after median 24.07 ms (range
22.36-25.06): +0.4 %, slightly faster means (23.92 vs 23.99 ms). The 15-run
difference is run noise; the recorded baseline median (24.33 ms) also falls
inside the after range.

## Why every benchmark is unchanged

No benchmark got slower: every after range overlaps its baseline range, the
medians differ by at most 1 % except `hdtex_preload` (+0.4 % over 40 runs), and
the code the suite compiles is byte-identical between the two checkouts (table
above). The optimizations are in the Vulkan renderer path
(`src/vk/vkr.c`, `src/vk/vkr_backend.c`, `src/vk/vkr_compat.c`,
`src/dynamic_res.c`, `src/vk/vkr_pipekeys.c`, settings rows), which
`bench/run.py` does not exercise: the suite covers the launcher import, HD
texture, overlay text and `[PERF]` bookkeeping paths. The table confirms those
paths are unchanged; the Vulkan changes are covered by the host unit tests and
`vkr_selftest` below, not by a host timing number.

## Tests run on this branch

- Host unit tests (the UNIX-gated CMake targets), gcc 10.2.1 in a Linux
  container, at code commit `9d7e4b7`: `gpu_profile_test`, `mods_list_test`,
  `dynamic_res_test`, `vkr_pipekeys_test`, `hdtex_dump_test`,
  `tests/xiso/run.sh` — all pass. (`gpu_profile_test` links `src/gpu_profile.c`,
  which includes the generated `build_info.h`; a stub was passed on the include
  path.) `tests/hdtex`, a standalone project not in the top-level CMake, passes
  as well when linked with the toolkit's `kernel_mods.c` (its CMakeLists omits
  that file; pre-existing).
- `vkr_selftest`, built with MSVC 19.44 against Vulkan 1.4.363 on the host GPU
  (NVIDIA RTX 3080 Ti, classified tier 1):
  - `compat ok`, including the render-path decision table;
  - default (dynamic rendering) and `RECOMP_VK_LEGACY=1` (render pass path):
    exit 0, 600 extra draws, identical output bitmap
    (`2f4371dad138018f73fede8fdf7c1ea68e7f0aa1897ac27380548e276ccdc36f`) on
    both paths over 4 runs each;
  - warm cache: `pipeline key list: 2 keys`, `preload: 2 of 2 listed pipelines
    building in the background`, `preload: 2 built, 0 skipped of 2 listed
    pipelines in 3 ms`, bitmap byte-identical to the cold run;
    `RECOMP_VKR_PRELOAD=0` prints no preload lines; `RECOMP_MSAA=0` filters the
    list (`no listed pipeline matches this configuration`);
  - tier cap: `RECOMP_RES=1080 RECOMP_RES_AUTO=1` logs `render height 1080p
    capped to 720p` and `[SELFTEST] render height 720`, with pixels identical to
    an explicit `RECOMP_RES=720 RECOMP_RES_AUTO=0`; `RECOMP_RES=1080
    RECOMP_RES_AUTO=0` stays at 1080. `vkr_selftest` prints the effective height
    from `vkr_render_height()`, the same value `dynres_init()` passes to the
    dynamic-resolution scaler as its ceiling.
- Compile checks: `src/vk/vkr_backend.c` compiles with gcc 10.2.1 (POSIX
  branch, `-Wall`, no warnings) and with MSVC 19.44 (`cl /c`, Win32 branch, no
  warnings); `src/settings.c`, `src/settings_page.c`, `src/gpu_profile.c`,
  `src/dynamic_res.c`, `src/vk/vkr_pipekeys.c` compile with gcc `-Wall`.

## Not verified here, and CI

- No Android phone is attached here and the APK build needs `src/recomp/gen`
  and the disc rip, so no on-device FPS A/B was run. The device checks for each
  change are in `PERF_OPTIONS.md` ("How to verify each change"); the Adreno
  render-pass preference is reversible at runtime with `RECOMP_VK_LEGACY=0|1`
  for that A/B.
- The repository has no CI configuration (no `.github/workflows` in the tree;
  GitHub Actions reports 0 workflows), so no performance regression check was
  added to CI. `bench/run.py` (exit status non-zero on a failed workload, JSON
  results in `build/perf-bench/results.json`) is the candidate for a future
  gate.
