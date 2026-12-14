# Performance optimizations — notes

Branch `perf/optimizations`, based on `main` at `4c4d688`. Implements the top
four items of the `PERF_OPTIONS.md` shortlist; the last two are recorded below
with the reason they were left out.

## Commits

| Shortlist rank | Technique | Commit |
|---|---|---|
| 1 | Adreno prefers cached render passes over dynamic rendering; `RECOMP_VK_LEGACY` still forces either path | `19e133e` |
| 2 | Dynamic resolution scaler: render height follows the presented frame rate | `bd9137f` |
| 3 | Pipeline-key preload list: recorded on creation, built in the background when the driver cache is warm | `e3fe636` |
| 4 | Tiered first-run render default by GPU tier for the launcher's automatic "Panel" choice | `ed5917d` |

## 1. Adreno render passes (`19e133e`)

- `src/vk/vkr_compat.c` `vkr_use_legacy_path()` decides the pass path from the
  device properties; `src/vk/vkr.c` `vkr_create()` uses it.
- Qualcomm Adreno (vendor `0x5143`) takes the render pass path on a Vulkan 1.3
  device; the `[VKR] device:` line adds `(Adreno: cached render passes)`.
- `RECOMP_VK_LEGACY=0` forces dynamic rendering, `=1` render passes, on any
  vendor. `vkr_selftest` checks the decision table in `compat_selftest()`.

## 2. Dynamic resolution (`bd9137f`)

- New pure module `src/dynamic_res.c/.h`, wired in `src/vk/vkr_backend.c`
  (`be_flip` -> `ssx3_DynResFlip` -> `ssx3_LiveRender(5, height)` ->
  `live_apply` -> `vkr_live_height`/`vkr_set_target`).
- One-second windows of presented frames in a race. Below 92% of the target
  FPS: drop by `1 - sqrt(fps / target)` (at least 5 points). At or above 98%
  for the hold time: raise 5 points up to the `RECOMP_RES` height. A raise that
  turns the next window slow caps raises at the pre-raise level for 30 s.
  Frames over 250 ms, the 500 ms after a change, and every non-racing screen
  (loading, briefing, pause, results, frontend) are excluded.
- Knobs: `RECOMP_DYN_RES` (0/1, default **0**), `RECOMP_DYN_RES_TARGET`
  (60), `RECOMP_DYN_RES_MIN` (40 %), `RECOMP_DYN_RES_HOLD` (5 s). The
  ceiling is the render height the renderer actually chose in `vkr_create`
  (`vkr_render_height`): `RECOMP_RES`, after the tier cap when the launcher's
  automatic "Panel" choice set `RECOMP_RES_AUTO=1`. Changing the resolution
  resets the scaler to 100 % at the new height. Log lines are `[DYN] drop:` /
  `[DYN] raise:`.
- Settings: `RECOMP_DYN_RES` row in `src/settings.c` (VIDEO category) and the
  launcher's Display group in `Settings.java`; `docs/android/SETTINGS.md`.
  The older Windows F1 overlay (`src/settings_menu.c`) was not given a row;
  the variable in `ssx3.cfg`/`recomp.cfg`/env works on both platforms.
- Tests: `tests/dynamic_res_test.c` (drop sizes, 5 point step, floor, hold,
  oscillation ceiling and its expiry, hitch exclusion, unmeasurable frames,
  settle window, new maximum, non-60 target).

## 3. Pipeline-key preload (`e3fe636`)

- `src/vk/vkr_pipekeys.c/.h`: the list file format (`SSX3PKLS`, version, 48
  word records), append with torn-tail repair, and the usability filter.
- `src/vk/vkr.c`: every created pipeline (interpreting and specialized) has
  its key appended once to `vkr_pipe_keys_<vendor>_<device>_<driver>_v1.bin`
  beside the driver pipeline cache. At the end of `vkr_create()`, if the
  loaded driver cache had data and the list has keys matching the current
  configuration (MSAA samples, rider tags, dynamic-state word, specialization
  on/off), `preload_start()` builds them on a detached worker.
- The render thread inserts its pipeline-table entry before building, so a
  first-use key wins over the preload; the preload checks the table before
  building and again before inserting (a duplicate is destroyed). The
  render-pass cache has its own lock because `pipeline_pass()` is reached from
  the worker too; the pass for each key's sample count is created on the
  render thread first.
- `RECOMP_VKR_PRELOAD=0` disables the preload. Logs: `[VKR] pipeline key
  list: N keys`, `[VKR] preload: N of M listed pipelines building in the
  background`, `[VKR] preload: N built, M skipped of K listed pipelines in T
  ms` (and `skipped, the pipeline cache is cold` / `no listed pipeline matches
  this configuration`).
- Tests: `tests/vkr_pipekeys_test.c` (filter table, append/load round trip,
  torn tail, foreign/short/version-mismatched files).

## 4. Tiered first-run render height (`ed5917d`)

- `Settings.java` `write()` adds `RECOMP_RES_AUTO=1` when the launcher's
  "Render resolution" is *Panel* (automatic), `0` for an explicit 720p/480p; an
  explicit `RECOMP_RES` persisted by the in-game options screen also clears the
  marker (`src/settings.c`).
- `gpu_profile_default_height()` (`src/gpu_profile.c`) caps an automatic
  height by tier: 480 lines on tier 0, 720 on tier 1, the panel height on tier
  2; `vkr_create()` applies it after classifying the GPU and logs `[VKR]
  render height <panel>p capped to <cap>p (GPU tier N; ...)`.
- Tests: `tests/gpu_profile_test.c` covers the height table.

## Deliberately skipped

- **Rank 5 — command-pool reset off the render thread.** The shortlist itself
  says to profile first on an Adreno 7xx/8xx; the cost was not confirmed here
  (one pool reset per frame, not per pass), and the per-slot pool ownership
  move is a medium rewrite. Deferred until a device profile shows reset time
  in `RECOMP_PROFILE`.
- **Rank 6 — adaptive audio queue depth.** Lives in the toolkit submodule
  (`third_party/xboxrecomp/src/apu/apu_sdl2.c`, `apu_core.c`), a separate
  repository needing its own commit and submodule bump; the submodule is not
  checked out in this worktree, and the remaining starvation in #39 postdates
  the 85 ms queue + servo defaults, so the impact is low. For a companion
  toolkit PR.
- Non-shortlist items from `PERF_OPTIONS.md` (PCSX2, Recompa, vsync off,
  30 FPS lock, thread pinning, single-light shadows, preloading shader
  modules) stay as decided there; the issue-local items remain untouched.

## Verification done on this branch

- Host unit tests, run in a Linux container (gcc 11; the CMake test targets
  are UNIX-gated and this Windows host has no `cc`), after every commit:
  `tests/xiso/run.sh`, `tests/gpu_profile_test.c`, `tests/mods_list_test.c`,
  `tests/dynamic_res_test.c`, `tests/vkr_pipekeys_test.c` — all pass.
- `vkr_selftest` built on the host with MSVC 19.44 (`cmake -S src/vk -B
  build/vkr -G "Visual Studio 17 2022" -A x64 -DCMAKE_C_FLAGS=/I<dir with
  build_info.h>`):
  - item 1: `compat ok` and byte-identical output on the default (dynamic
    rendering) and `RECOMP_VK_LEGACY=1` paths;
  - item 2: not exercised by the selftest (module covered by its unit test);
  - item 3: cold run records 2 keys and saves the cache; warm run logs
    `pipeline key list: 2 keys`, `preload: 2 of 2 ... building`,
    `preload: 2 built, 0 skipped ... in 3 ms`, and the frames match the cold
    run byte-for-byte; 10/10 warm runs identical on both dynamic rendering
    and render pass paths; `RECOMP_VKR_PRELOAD=0` prints no preload lines;
    `RECOMP_MSAA=0` filters the listed keys (`no listed pipeline matches this
    configuration`);
  - item 4: on this host (unknown GPU, tier 1) `RECOMP_RES=1080
    RECOMP_RES_AUTO=1` logs the 720p cap and renders the same pixels as an
    explicit `RECOMP_RES=720`, `RECOMP_RES_AUTO=0` stays at 1080p, and
    `RECOMP_RES=1440 RECOMP_RES_AUTO=1` caps to 720p too.
- Not runnable in this worktree (pre-existing): `tests/hdtex` and
  `tests/hdtex_dump_test` need the toolkit submodule (`kernel_mods.c`,
  `xbox_mods_*`), which is not checked out; neither path was changed. The full
  game build (`src/recomp/gen`, disc rip, toolkit) cannot be built here, so
  `src/vk/vkr_backend.c` was not compiled on this host (it was changed in
  item 2 and reviewed by eye; `vkr.c`, `vkr_compat.c`, `vkr_pipekeys.c`,
  `dynamic_res.c` were compiled with MSVC and/or gcc).
- The host benchmark suite lives on `perf/benchmarks`; none of its four
  measured sources (`xiso.c`, `vkr_hdtex.c`, `ui_font.c`, `perf.c`) changed on
  this branch, so the baseline in `PERF_BASELINE.md` does not move. The
  follow-up verification task re-runs it on this branch.
