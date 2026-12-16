# Performance options — techniques from the referenced sibling ports

Snapshot 2026-12-15, based on `main` at `4c4d688` and the issue audit in
`PERF_ISSUES.md` (branch `perf/issue-audit`, commit `68f9d59`).

## Scope and method

Every external reference named in the issues was inspected at its current
`main`:

| Reference | Commit inspected | What was read |
|---|---|---|
| [RanggaCasper/MostWanted-Android](https://github.com/RanggaCasper/MostWanted-Android) | `c252e164` | `native/vulkan.cpp`, `CLAUDE.md`, commit history, `ci/release-notes.md` |
| [RanggaCasper/Black-Android](https://github.com/RanggaCasper/Black-Android) | `ce1371d9` | `native/vulkan.cpp`, `native/dynamic_resolution.cpp`, `src/common/options.h`, commit history |
| [PotatoRecomp/DefJam-FFNY-Android](https://github.com/PotatoRecomp/DefJam-FFNY-Android) | `a9efaa5d` | `src/audio/sdl_linux.cpp`, `native/vulkan.cpp`, `native/main.cpp`, `README.md`, commit history |
| PotatoRecomp's other ports (RE4Wii, B2HWii, Underground 2, Rumble Racing, CGT, Fatal Frame) | default branch, 2026-12-15 | READMEs only (Fatal Frame publishes no code) |
| [kalasyan/recompa](https://github.com/kalasyan/recompa) | `608b8d5a` | `README.md`, release notes, `docs/` |
| PCSX2 | — | cited as a baseline only, no code inspected |

The sibling repositories contain no PR descriptions or benchmark result sets
for these changes; every gain below is either a number stated in a source
comment/commit message (marked **measured claim**) or an implementation with
no number published (marked **design only**). No phone was attached for this
research, so nothing here was re-measured; the numbers for this port come
from `docs/android/PERF.md` and the issue threads.

---

## 1. Adreno: cached render passes instead of dynamic rendering

**Source:** [MostWanted-Android `native/vulkan.cpp` L1631–L1637](https://github.com/RanggaCasper/MostWanted-Android/blob/c252e164a7a702977ad7cbd91707157cf7623db6/native/vulkan.cpp#L1631-L1637)
and the adapter-selection loop above it; render-pass machinery also in
[Black-Android commit `445068d`](https://github.com/RanggaCasper/Black-Android/commit/445068de8d25e6b90cbad67547b409ebc9bd836b).

**Summary:** On Qualcomm Adreno (vendor `0x5143`), `vkCmdBeginRendering`
allocates on every call. In Most Wanted's rain scene its screen ping-pongs
between the main frame and a 32×32 target about 20 times a frame, which made
`vkCmdBeginRendering` **a sixth of the render thread (measured claim)**; the
renderer's cached render passes, made once and cleared by their load ops,
cost about a quarter of that. Most Wanted therefore forces `dynamic = false`
for vendor `0x5143` even when dynamic rendering is available, logging
`vulkan: Adreno, render passes over dynamic rendering`. No FPS number is
published.

**Mapping here:**
- `src/vk/vkr.c` `vkr_create()`: `c->legacy` is chosen at L1847–1850 from
  `dev_api >= 1.3 && dynamicRendering && synchronization2` and overridden by
  `RECOMP_VK_LEGACY` (L1828, L1849). The vendor id is already in `p.vendorID`
  (used at L1852 for the log format); the Qualcomm id is `0x5143`.
- The render-pass path already exists and is exercised by tests:
  `renderpass_for()` L2716, `framebuffer_for()`, `pass_begin()` L2832,
  `pipeline_pass()` L2898, `src/vk/vkr_compat.c`, `src/vk/vkr_selftest.c`,
  and `docs/DRIVER-SUPPORT.md` (five paths verified byte-identical on
  desktop and on an arm64 S24). This port also has GPU offscreen targets
  (rider shadow maps, `vkr_offscreen_use()` L3035), so a frame opens a pass
  for the main target plus one per shadow map target switch — the driver call
  pattern exists, though its share was not profiled here.
- `docs/android/COMPATIBILITY.md` and `docs/DRIVER-SUPPORT.md` document the
  path choice.

**Effort:** S (one condition in `vkr_create`, plus docs and a `vkr_selftest`
run on both paths).
**Expected impact:** Medium for Adreno 7xx/8xx on Vulkan 1.3 phones (issues
#39 Adreno 825, #44 Adreno 830, #61 Adreno 644); none for #48 (Mali-G72,
already on the render-pass path). Conditional: must show a render-thread
drop in `RECOMP_PROFILE` or `RECOMP_VKR_GPUPROF` on a real Adreno before it
becomes the default.
**Verdict:** Adopt with measurement. `RECOMP_VK_LEGACY=1` already tests the
target path today; an A/B (`RECOMP_VK_LEGACY=0` vs `=1`) on an Adreno 7xx/8xx
decides whether to default `vendorID == 0x5143` to the render-pass path.
Note the existing `RECOMP_VK_LEGACY` override must keep working both ways.

---

## 2. Dynamic resolution (render resolution follows the frame rate)

**Source:** [Black-Android commit `c1b7fb0`](https://github.com/RanggaCasper/Black-Android/commit/c1b7fb0079cb1c0bad1c375ef4b983f00a436399)
(`native/dynamic_resolution.cpp`, `src/common/options.h` L27–33,
`native/vulkan.cpp` L3405, `native/main.cpp` L246). Same family as
PotatoRecomp's Rumble-Racing-Android ("Auto resolution lowers the resolution
after a race that ran slow"), B2HWii-Android ("Dynamic Resolution… steps in")
and Fatal-Frame-Collection-Android (resolution scale + frameskip).

**Summary:** Black measures one-second windows of presented frames on the
Vulkan thread; when FPS falls below `target × 0.92`, it lowers the resolution
percentage at once by `sqrt(fps / target)` (a 5% minimum step, clamped to
`[min%, max%]`), and when the target holds at `× 0.98` for the hold time it
raises it 5% at a time. A step up that immediately triggers a drop sets a
30 s ceiling so the resolution does not oscillate; frames over 250 ms (loads,
pauses), the open menu and 500 ms after a change are excluded from the
measure. Defaults are off, target 60, min 40%, max 100%, hold 5 s. **Design
only** — no benchmark numbers are published in the commit.

**Mapping here:**
- `docs/android/PERF.md` already showed the render target is the frame-rate
  lever on this port: at panel height 2340×1080 the mean was 53.4–53.7 FPS
  (p10 41.7–43.3), at 720p 55.7 (p10 47.5) and at 480p 58.0 (p10 56.8) with
  MSAA off; MSAA and shadow settings changed GPU time but not the frame rate.
- The mechanism to change resolution live is already present:
  `src/vk/vkr_backend.c` `ssx3_LiveRender()` (L2186) → `live_apply()`
  (L2194) → `vkr_live_height()` (`src/vk/vkr.c` L3747) → `vkr_set_target()`
  rebuild at the next flip. `vkr_live_height()` currently floors at 480
  (scale ≥ 1.0).
- New pure-logic module `src/dynamic_res.c/.h` (same pattern as `src/perf.c`)
  called from `be_flip()` (`src/vk/vkr_backend.c` L3032) next to
  `ssx3_PerfFlip()` (L3105), or from `flip_thread()`; gate measurement on
  in-game (`ssx3_InGameNow()`, `src/game_state.c` L298) and on
  `ssx3_ScreenNow()` so loading, briefing and pause panels are excluded. A
  change posts `ssx3_LiveRender(0, height)`.
- Settings: `src/settings.c` `ssx3_settings[]` (L61; new row such as
  `RECOMP_DYN_RES`), category in `src/settings_page.c` `cat_of()` (L76),
  launcher row in `android/java/com/douglashalse/ssx3/Settings.java`
  (`ALL.add` Display group, next to "Render resolution", L84),
  `src/android/sdl_main.c` default (L285 sets `RECOMP_RES=720`),
  `docs/android/SETTINGS.md`.
- Treat the existing **Render resolution** value as the maximum; the scaler
  only reduces below it (and restores up to it). Host unit test: feed
  synthetic frame intervals, check drop/grow/hitch/ceiling behaviour.

**Effort:** M (pure module + tests + wiring + settings row).
**Expected impact:** High on GPU/present-bound devices — the exact class in
#56, #61 and the 42–46 FPS stretches in #44; the renderer currently reads
back and uploads the whole target every frame, so pixels directly cost both
GPU and present time. No effect where the guest CPU is the limit (e.g. #48's
1329 ms guest turn and 26013 MMIO traps are elsewhere).
**Verdict:** Adopt. Ship off by default first (`RECOMP_DYN_RES=1`), then
consider defaulting it on now that the max stays the player's chosen height.
The sibling's "device profile picks settings on first start" idea
(B2HWii-Android, `src/gpu_profile.c` `gpu_profile_classify()` already returns
a `tier` 0–2) can be a follow-up: cap the default resolution for tier 0/1
instead of the current panel-height default (`Settings.java` "Panel").

---

## 3. Pipeline preloading from a recorded list

**Source:** [MostWanted-Android commit `9f44827`](https://github.com/RanggaCasper/MostWanted-Android/commit/9f44827bb92d6b08bc72c5ff6c69c572ca1c6125)
("feat: add SHADER PRELOADING option", closes #22); code in `native/vulkan.cpp`
`LoadPreloadList` L2894, `StartPreload` L2952, `Preload` L2969, claim logic
in `EnsurePipeline`; notes in [`CLAUDE.md` L90](https://github.com/RanggaCasper/MostWanted-Android/blob/c252e164a7a702977ad7cbd91707157cf7623db6/CLAUDE.md#L90).

**Summary:** Every shader and pipeline the title creates used to be built on
first draw, in the middle of a race, which is what stuttered. Most Wanted now
appends each shader (key → source hash) and pipeline key (`PsoKey`) to
`shadercache/preload.bin` on first creation; with the option on, a detached
thread builds all of them from cached SPIR-V at startup, and the render
thread takes a ready pipeline when it first meets the key instead of creating
it mid-race (the render thread claims a key it needs first, and the preload
thread skips claimed ones). A race plus the menus is about 50 shaders and 50
pipelines, preloading in **well under a second** with the driver pipeline
cache (**measured claim**, commit/CLAUDE.md).

**Mapping here:**
- Our shaders are already precompiled SPIR-V embedded at build time
  (`src/vk/xbox_*_spv.h`, `vkr.c` L23–L31), so there is no HLSL→SPIR-V or
  shader-module step to preload; only graphics pipelines remain.
- `src/vk/vkr.c`: `struct PipeEntry` (L252), `VKR_PIPE_WORDS`=9,
  `VKR_SPEC_WORDS`=39 (L114–115), `spec_words()` L1218,
  `create_pipeline()` L1271, `pipe_worker()` L1470, `pipe_entry()` L1498,
  `get_pipeline()` L1554, persistent `VkPipelineCache` via `pcache_open()`
  L466 / `pcache_graphics()` L630 / `pcache_save_locked()` L506.
  Specialized pipelines are already compiled asynchronously by `pipe_worker`
  after their key is first seen, with the interpreting pipeline as fallback;
  what is missing is knowing the keys before the race meets them.
- Change: record each successful pipeline's key words (both interpreting and
  specialized entries) into a versioned list next to the `vkr_pipe_*.bin`
  cache, flushed as written; on startup, if the loaded pipeline-cache blob
  is non-empty, a background thread builds the listed pipelines through
  `create_pipeline()` and publishes them into `pipes`; the render thread's
  `pipe_entry()` claims a key on first use so the preload skips it. Create
  the render passes the keys need on the render thread first (as Most Wanted
  does), because `pipeline_pass()` touches the render-pass cache.
- Key portability details: `key[8]` (`VKR_PIPE_WORDS - 1`) carries the baked
  depth/stencil word only when `!c->eds`; `key[7]` carries MSAA samples and
  the rider-tag bits; `key[5]` is the GPU-vsh switch. Filter listed keys
  against the current `eds`/`samples`/`tags` configuration (or store the
  configuration fingerprint in the list header), and skip specialized keys
  when `RECOMP_VKR_SPEC=0`.
- Gate on a populated driver cache: `docs/DRIVER-SUPPORT.md` records the
  Xclipse 940 spending 1.1–1.4 s per new pipeline on a first run; preloading
  into an empty cache would only move that compile earlier. With a warm cache
  it is the cheap case Most Wanted measured.

**Effort:** M (record/load list + preload worker with claim; renderer has no
Vulkan unit test, verify with `vkr_selftest` and the existing
`[VKR] pipeline:` timing lines).
**Expected impact:** Medium — removes first-encounter pipeline compile
stalls mid-race (#50's in-flight 118.5 ms compile pattern, #51's transition
hitches, #39's worst frames, #48's >100 ms frames), not the guest-side delays.
**Verdict:** Adopt (pipeline keys only; skip the shader half).

---

## 4. Reset command pools off the render thread (Adreno)

**Source:** [MostWanted-Android `native/vulkan.cpp` L1247–L1256](https://github.com/RanggaCasper/MostWanted-Android/blob/c252e164a7a702977ad7cbd91707157cf7623db6/native/vulkan.cpp#L1247-L1256)
and `ResetPools()` L1940 / `QueuePoolReset()` L1963.

**Summary:** On Adreno, `vkResetCommandPool` returns the command buffer's
GPU memory to the kernel and the next recording maps it again; Most Wanted's
comment puts that at **a tenth of the render thread in a race (measured
claim)**. Its fix gives each in-flight frame its own pool; after submit the
render thread queues the pool for reset by a dedicated thread that waits on
the timeline-semaphore value, then records into the pool only once the reset
is noted. They keep the fence path unchanged because its wait would hold the
submit lock. No FPS number is published.

**Mapping here:**
- `src/vk/vkr.c` has one command pool `c->pool` (created L2132) feeding one
  command buffer per frame slot (`fr[f].cmd`, `VKR_FRAMES` = 2); `begin_cmd()`
  L2671 waits for `fr[cur].busy` and then calls `vkResetCommandBuffer(c->cmd, 0)`
  at L2681 on the render thread.
- The fence wait is already off the render thread: `vkr_flip_submit()` L4256
  submits with a per-slot fence, `vkr_frame_pixels()` L4435 waits it on the
  flip thread, and `vkr_frame_release()` L4502 hands the slot back. Resetting
  can therefore move to the flip thread after `vkr_frame_pixels()` (or to a
  small reset thread) with a per-slot `VkCommandPool`; the render thread's
  `begin_cmd()` then only waits for the slot.
- Verify first: `RECOMP_PROFILE` (`src/prof.c`) gives the render thread's
  share in `vkResetCommandBuffer`/record; if reset does not appear there, do
  not take the refactor.

**Effort:** M (per-slot pools, ownership move, `vkr_selftest` + race runs).
**Expected impact:** Low–Medium, Adreno-only, unverified in this renderer
(one pool reset per frame vs Most Wanted's per-frame pool reset; the cost may
also be smaller with one command buffer).
**Verdict:** Adopt conditionally, after profiling on an Adreno 7xx/8xx.

---

## 5. Audio: decoupled mixer thread + adaptive queue depth

**Source:** [DefJam-FFNY-Android commit `4819aca`](https://github.com/PotatoRecomp/DefJam-FFNY-Android/commit/4819acad800dc863dc0869f5ed755b3b9a7abfd2)
("fix audio crackling on slow devices") — `src/audio/sdl_linux.cpp` L15–L47,
`StartOutput()` L49–L64.

**Summary:** The mixer used to render inside SDL3/AAudio's device callback,
where it waited on the guest's DirectSound lock and reverb inside AAudio's
few-millisecond deadline, so slow phones crackled. DefJam moved rendering to
a dedicated high-priority thread that keeps the stream fed: it starts 40 ms
ahead (4 × 10 ms chunks) and, every time the queue is seen drained, raises
the target by one 10 ms chunk up to 120 ms, logging
`audio: output starved, queueing N ms`. **Design only** — the commit gives no
before/after numbers.

**Mapping here:**
- Our toolkit already renders on its own thread and pushes to an SDL queue
  off the device callback: `third_party/xboxrecomp/src/apu/apu_sdl2.c`
  `xa2_submit_samples()`, `xa2_queued_samples()`, `xa2_init()`;
  `third_party/xboxrecomp/src/apu/apu_core.c` `pace_frames()` /
  `mcpx_apu_pace_step()`; drift servo in `apu_servo.c`; APU frame thread at
  priority −16 in `mcpx_apu_frame_thread()`. Android defaults are set in
  `src/android/sdl_main.c` L298–299 (`RECOMP_AUDIO_QUEUE_MS=85`,
  `RECOMP_AUDIO_RESAMPLE=1`), and `4d849aa` (this repo's main) is the audio
  servo change.
- The one piece still missing is adaptivity: queue depth is fixed by
  `RECOMP_AUDIO_QUEUE_MS` (85 ms), while DefJam increases it after a
  starvation. `xa2_queued_samples()` already detects and counts underruns
  (`g_underruns`, `g_dry`); on an underrun after priming, widen the pacing
  band / target queue (cap ~120–140 ms) for the session and log once.

**Effort:** S, in the toolkit submodule (`third_party/xboxrecomp`), needing
its own commit and submodule bump.
**Expected impact:** Low — #39's residual `starves=47 starved_ms=698.9
gap_max_ms=20–27` predates the 85 ms queue + servo defaults; this is a
belt-and-braces addition.
**Verdict:** Adopt as a companion toolkit PR, below the renderer items.

---

## 6. Vulkan 1.1 baseline without 1.3 features

**Source:** [Black-Android commit `445068d`](https://github.com/RanggaCasper/Black-Android/commit/445068de8d25e6b90cbad67547b409ebc9bd836b)
(render passes for dynamic rendering, fences for timeline semaphores on 1.1
drivers, swapchain fixes); [DefJam README "Vulkan"](https://github.com/PotatoRecomp/DefJam-FFNY-Android/blob/a9efaa5d62b758c67debe935f1482e66dccc9cae/README.md#L35-L50)
(render passes, fences, topology/strides baked into pipelines where
extended dynamic state is absent); DefJam also disables extended dynamic
state on ARM Mali vendor id (`native/vulkan.cpp` L1754) as a driver-quirk
workaround.

**Summary:** The sibling ports made Vulkan 1.1 drivers (older Adreno, Mali,
PowerVR) run without 1.3-only features: cached render passes and framebuffers
replace dynamic rendering, a fence per submit replaces the timeline semaphore
(whose extension lost the device on Mali), and pipeline topology/strides/
dynamic state are baked into pipeline variants when the extensions are
missing. These are compatibility/robustness changes; neither project
publishes a performance gain for them.

**Mapping here — already implemented:**
- Commits `d9febeb` ("vk: descriptor sets and baked state where push
  descriptors and 1.3 dynamic state are missing"), `647f7be` ("vk: shaders
  target Vulkan 1.1"), `6c380a1` (`RECOMP_VK_API=1.1` test switch).
- `src/vk/vkr.c`: `c->legacy` L1847, `c->push_desc`/`c->eds` L1966–L1980,
  descriptor-set cache `dset_get()` L1665, baked depth/stencil in
  `create_pipeline()` L1271, `pass_begin()` L2832, `renderpass_for()` L2716;
  `src/vk/vkr_compat.c`; `src/vk/vkr_selftest.c`; `docs/DRIVER-SUPPORT.md`
  and `docs/android/COMPATIBILITY.md` describe the three independent fallback
  axes.
- Verified in-tree: `vkr_selftest` renders the five configurations
  byte-identical on the Windows desktop Vulkan and on an S24 (Vulkan 1.3
  arm64, including the full 1.1 path). Not yet verified on real Mali-G72
  hardware (the #48 device) — `docs/DRIVER-SUPPORT.md` says so explicitly.

**Effort:** none for code; verification on a Mali-G72 costs a device run.
**Expected impact:** Compatibility only; it already removes the #14 refusal.
**Verdict:** Already covered. Optional hardening only if a Mali artifact
appears: adopt DefJam's "no extended dynamic state on ARM vendor" as a
`RECOMP_VK_NOEDS=1`-style default — no evidence of misbehaviour here yet, so
not adopted.

---

## 7. Other PotatoRecomp ports (the account is cited in #48)

PotatoRecomp's other Android ports share the same host/rendering lineage
(DefJam, Black-Android and the XboxXBE-Recomp SDK), and add four
performance-relevant items; Fatal Frame publishes release notes only.

| Port | Technique | Applicability here |
|---|---|---|
| Rumble-Racing-Android | "Auto resolution lowers the resolution after a race that ran slow" (README) | Subsumed by §2 (Black's per-second controller is finer-grained). |
| B2HWii-Android | "Low-End / Ultra Low presets", "Dynamic Resolution", "Frameskip", "30 FPS Lock", "Thermal Control", "a device profile picks the settings on first start" (README). Tested table: Redmi 12 "drops in ultimates, where Dynamic Resolution steps in" (anecdotal) | Dynamic resolution → §2. Device-profile defaults → follow-up in §2 using `src/gpu_profile.c` `gpu_profile_classify()` tier, `android/java/.../Settings.java` defaults, `src/android/sdl_main.c` L285. Presets as a group are a UI convenience, not required. |
| RE4Wii-Android | "Low-End or Ultra Low preset"; "No 'Preparing shaders' wait: shaders compile while you play" (README); 1.1 "smoother 30 and 60 FPS", 2.0 "smoother 60 FPS", 2.1 "Present Every Refresh" (no numbers) | Compile-while-you-play is the opposite tradeoff to §3 (it creates mid-session hitches); preloading is the better fit for SSX 3. "Present every refresh" corresponds to our existing high-FPS path (`docs/HIGH-FPS.md`, `src/hifps.c`), not to a low-FPS fix. |
| CGT-XBERecomp | `BlockUntilVerticalBlank` waits for the next 60 Hz blank instead of a flat 16 ms sleep — its game paced by counting blanks and the flat sleep held it at 25 fps instead of the console's 30; "Frame skip… at most two in a row"; "shadows only from the frame's first light" | Vblank pacing: already grid/timer-driven here (`docs/PACING.md`, toolkit `vblank_grid.c` / `frame_vtimer`), no change. Frame skip / 30 FPS lock (also DefJam README's 30 FPS lock, which draws every other frame while the logic stays 60 Hz): cannot raise the presented rate, only a heat/power tradeoff — not applicable. First-light-only shadows: game-specific caster cut — not applicable (our rider shadow maps are already a setting, `RECOMP_SHADOW_RES`, `vkr_backend.c` `shadow_scale()` / `vkr_offscreen_use()`, and PERF.md measured shadows off as ~0.4 ms). |
| Fatal-Frame-Collection-Android | README only: Vulkan 1.1 on Adreno/Mali/PowerVR/Xclipse; resolution scale, FXAA/SSAA, frameskip, FPS counter; 60 FPS interpolation for a 30 FPS game | No source published, so no diff to read. Resolution scaling → §2; interpolation → our high-FPS path; frameskip → not applicable above. |

---

## 8. References that are not sibling-port techniques

- **PCSX2** (#56): the reporter cites "smooth 30fps" in a PS2 emulator as an
  expectation, not a code change. PCSX2 is a dynamic JIT emulator whose 30
  FPS is the PS2 title's own rate and which renders at PS2-native resolution;
  there is no mechanism to port. Covered, non-applicable.
- **Recompa** (#56, #44): an Android launcher/installer/update channel for
  ports; v0.6.0 adds GPU driver downloads (e.g. Turnip) and compatibility
  reports, but no rendering code. #44's reporter was on an outdated install
  (Recompa had not installed `.26`, then "working much better now"). Covered,
  non-applicable to this repository's code; a custom-driver note for players
  is its only adjacent idea, and that belongs to distribution/docs.
- **MostWanted "unlimited frame rate and vsync off by default"** (`881f122`):
  ours is a fixed 60 Hz title presented by SDL with the toolkit's pacing and
  the existing `RECOMP_FPS` / vsync settings; disabling vsync adds no frames
  to a 60 Hz simulation. Reviewed, not adopted.
- **DefJam "threads run on any core"** (README "Threads" section: pinning
  the game to one core shared with audio/timer threads dropped menus to
  ~15 FPS): our `src/android/thread_tune.c` `ssx3_TuneThread()` pins only when
  `RECOMP_TUNE` is set (off by default), and `src/android/sdl_main.c` L193
  pins only the game thread; the default already follows this advice.
  Reviewed, no change.
- **DefJam kernel-lock release on blocking calls**: already present in the
  toolkit's guest-CPU handover (`RECOMP_LOOP_YIELD`, `RECOMP_CS_KEEP_CPU`
  notes in this repo's CLAUDE.md). Reviewed, no change.
- **MostWanted texture-pack background loader + per-frame upload cap**: our
  `src/vk/vkr_hdtex.c` already preloads in a background thread
  (`preload_thread()` L513, `RECOMP_HDTEX_PRELOAD`) and reserves staging
  (`VKR_DRAW_RESERVE`, `src/vk/vkr.c` L111). Reviewed, already present.
- **Issue-local items** (not sibling-derived, listed so nothing is silently
  dropped): #50's stall-watch false positive is fixed by `3f6be09` and the
  guard is in `src/vk/vkr.c` `pipe_stall_watch()` L567 (only fires when no
  frame has been published since the compile began); #45's FPS overlay is
  closed, code in toolkit `src/video/fb_present_sdl.c`; #51 (widescreen
  transition stutter) has no captured session yet and its own options — hold
  the shape longer, hold until the prompt closes, or draw the prompt over the
  wide frame — need `[WS]`/`[PERF] slow` capture before a change; #48's
  guest-side counters (`[GUEST] longest turn 1329 ms`, 26013 MMIO traps,
  `[NV2A] ack give-ups 321`) are toolkit/JIT/handover issues outside the
  sibling host code reviewed here and are not addressed by this list.

---

## Ranked shortlist

Ordered by expected impact ÷ effort. Every item names concrete files or
symbols in this repository.

| Rank | Change | Effort | Expected impact | Anchor in this repo |
|---|---|---|---|---|
| 1 | Prefer cached render passes over dynamic rendering on Adreno (`vendorID == 0x5143`), keeping `RECOMP_VK_LEGACY` as the override | S | Medium, conditional (Adreno 7xx/8xx: #39, #44, #61; not #48) | `src/vk/vkr.c` `vkr_create()` `c->legacy` L1847–1850; path already tested by `src/vk/vkr_selftest.c` |
| 2 | Dynamic resolution scaler: 1 s FPS windows, drop by `sqrt(fps/target)`, hold before raising, hitch/menu guards; applied through the existing live-rebuild path | M | High on GPU/present-bound phones (#56, #61, #44); none where guest-bound | new `src/dynamic_res.c/.h`; `src/vk/vkr_backend.c` `be_flip()` L3032 / `ssx3_PerfFlip()` L3105 / `ssx3_LiveRender()` L2186 / `live_apply()` L2194; `src/vk/vkr.c` `vkr_live_height()` L3747; `src/settings.c` `ssx3_settings[]` L61; `Settings.java` Display group L84 |
| 3 | Pipeline-key preload list: record keys on creation, build them in a background thread at startup when the driver cache is warm, render thread claims first-use keys | M | Medium (mid-race compile hitches: #50, #51, #39, #48 worst frames) | `src/vk/vkr.c` `pipe_entry()` L1498, `create_pipeline()` L1271, `pipe_worker()` L1470, `pcache_open()` L466, `pcache_graphics()` L630, `VKR_PIPE_WORDS`/`VKR_SPEC_WORDS` L114–115 |
| 4 | Tiered first-run render defaults by GPU tier (cap the panel-height default on tier 0/1, or rely on item 2's max), following PotatoRecomp's device-profile practice | S | Medium-Low (out-of-box experience on mid-range: #56, #61) | `src/gpu_profile.c` `gpu_profile_classify()` L139; `android/java/com/douglashalse/ssx3/Settings.java` "Render resolution" default L84; `src/android/sdl_main.c` L285 |
| 5 | Move command-pool reset off the render thread (per-slot pools, reset on the flip thread after the fence) — profile first | M | Low–Medium, Adreno-only, unconfirmed here | `src/vk/vkr.c` `begin_cmd()` L2671 (`vkResetCommandBuffer` L2681), `vkr_flip_submit()` L4256, `vkr_frame_pixels()` L4435, `vkr_frame_release()` L4502 |
| 6 | Adaptive audio queue depth on starvation (raise the pacing depth up to a cap after an underrun, log once) | S (toolkit submodule) | Low (residual #39) | `third_party/xboxrecomp/src/apu/apu_sdl2.c` `xa2_queued_samples()` / `xa2_submit_samples()`; `apu_core.c` `pace_frames()`; defaults in `src/android/sdl_main.c` L298–299 |

## Recommended first PR scope

**PR 1 — item 1 only (Adreno render-pass preference).** It is the smallest
change with the best chance of moving the open low-FPS reports: a vendor check
in `vkr_create()` (`src/vk/vkr.c` around L1847) that selects the already
existing, selftested render-pass path for `p.vendorID == 0x5143` on Vulkan
1.3 devices when `RECOMP_VK_LEGACY` is unset, plus the matching
`docs/android/COMPATIBILITY.md` / `docs/DRIVER-SUPPORT.md` note and a
`vkr_selftest` pass on both paths. It is reversible without a rebuild
(`RECOMP_VK_LEGACY=0` forces dynamic rendering, `=1` forces render passes),
so an owner/device A/B (`RECOMP_VK_LEGACY=1` vs `0` on an Adreno 7xx/8xx,
`RECOMP_VKR_GPUPROF=8` + `RECOMP_PROFILE`) either keeps the default or the
flag stays opt-in.

**PR 2 — item 2 (dynamic resolution)** as a self-contained module with host
unit tests and an off-by-default setting; **PR 3 — item 3 (pipeline-key
preload)** once the renderer change can be checked against `vkr_selftest`.
Items 5 and 6 are device- or toolkit-dependent and follow their measurements.

## How to verify each change

- **Adreno render passes:** `vkr_selftest` with the five configurations must
  stay byte-identical (`docs/DRIVER-SUPPORT.md`); on a phone run Snow Jam with
  `RECOMP_AUTONAV=race` using `RECOMP_VK_LEGACY=1` and `=0` back to back,
  comparing `RECOMP_VKR_GPUPROF=8` frame/pass lines, `RECOMP_PROFILE`
  (`src/prof.c`) render-thread samples, and `scripts/perf_bench.sh`
  (`docs/android/PERF.md`; note `docs/REGRESSION-GATE.md` marks the script
  stale).
- **Dynamic resolution:** host unit test for the decision logic; on device
  `RECOMP_FPS_LOG=1` / `[PERF]` lines (`src/perf.c`), checking that it does
  not move during menus/loads and does not oscillate.
- **Pipeline preload:** count and time the `[VKR] pipeline:` lines and
  `[VKR] pipeline cache saved` lines in `stderr.log` on first and second runs;
  `vkr_selftest` for correctness.
- **Command-pool reset:** `RECOMP_PROFILE` render-thread samples before/after
  on Adreno; `tools/race_test.ps1` / `race_par.ps1` for regressions.
- **Audio depth:** `RECOMP_AUDIO_QUEUE_MS` / `RECOMP_APU_LEVEL=1` underrun and
  `starves` counters in the launcher log (issue #39's report format).
- The host benchmark suite (`bench/run.py`, `PERF_BASELINE.md` on
  `perf/benchmarks`) covers `xiso`, `hdtex`, `ui_font`, `perf.c` only; none
  of the shortlisted changes touch those paths, so their baseline does not
  move.

## Reference coverage

| External reference from the issues | Covered in |
|---|---|
| https://github.com/PotatoRecomp | §7 (other ports), §5 and §6 via DefJam-FFNY-Android |
| https://github.com/RanggaCasper | §1–§4, §6 and §8 via Black-Android / MostWanted-Android |
| https://github.com/RanggaCasper/Black-Android | §2 (dynamic resolution), §6 (Vulkan 1.1), §8 (vsync default) |
| https://github.com/RanggaCasper/MostWanted-Android | §1 (Adreno render passes), §3 (preloading), §4 (pool reset), §8 (texture-pack preload already present) |
| https://github.com/PotatoRecomp/DefJam-FFNY-Android | §5 (audio thread + adaptive depth), §6 (Vulkan 1.1 table), §8 (thread affinity, lock release) |
| https://pcsx2.net | §8 — baseline comparison only, no technique |
| https://github.com/kalasyan/recompa | §8 — launcher/update/driver distribution, no rendering code |

