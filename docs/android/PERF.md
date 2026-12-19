# Frame cost on the phone

Measured on a Galaxy S24 (Exynos 2400, Xclipse 940, 2340x1080 panel), Snow Jam,
Peak 1 Race, the same run every time: `RECOMP_AUTONAV=race` drives boot to the
race by itself, so nothing depends on taps or on a scene change. 75 s sampled
per configuration; FPS from the presenter's own half-second count, GPU time from
`RECOMP_VKR_GPUPROF=8`, battery temperature from `dumpsys battery`.

Everything else was the settings the phone ships with: anisotropic 16x, draw
distance 2x, shadows 8x, widescreen.

| internal target | MSAA | FPS mean | FPS p10 | seconds under 55 | GPU avg ms | battery |
|---|---|---|---|---|---|---|
| 2340x1080 (panel) | 2x | 53.4 | 41.7 | 137/356 | 12.8 | 44.6 C |
| 2340x1080 (panel) | off | 53.7 | 43.3 | 125/358 | 8.8 | 44.9 C |
| 1280x720 | 2x | 53.8 | 44.8 | 147/359 | 8.8 | 43.7 C |
| 1280x720 | off | 55.7 | 47.5 | 97/357 | 9.0 | 44.1 C |
| 1040x480 (original) | off | 58.0 | 56.8 | 26/358 | 8.8 | 44.3 C |

## What the numbers say

* **MSAA is not the frame-rate lever.** Turning it off at the panel's resolution
  cut GPU time from 12.8 to 8.8 ms and moved the mean by 0.3 FPS.
* **Shadows 8x and draw distance 2x are not either.** Dropping both (with the
  original target) left GPU time at 8.8-9.2 ms.
* **The internal target is.** The game only ever draws 640x480; the renderer
  rasterises `RECOMP_RES/480` times that and then, every single frame, copies the
  whole image back to the CPU, blits a 640x480 copy for guest memory, copies
  that too, waits for the GPU to finish, gamma-maps the full frame on the CPU,
  and uploads it again as an SDL texture. At the panel's own height that is
  2340x1080 = 2.5 MPix, 10 MB down and 10 MB up per frame at 60 FPS.
* At 480 the renderer takes its `scale == 1` path: no full-resolution readback,
  no blit, one 640x480 copy. That is the only configuration measured that holds
  60 FPS (p10 56.8), so the present path, not the GPU, is what gives up frames.

## What to do about it

1. **Render resolution is a setting now** (Display, "Render resolution": Panel /
   720p / Original). It was hard-wired to the panel's short side; the row writes
   `RECOMP_RES` so the choice reaches the renderer.
2. **The heat is steady-state.** Battery temperature sat at ~44 C in every
   configuration, including the one that holds 60 FPS, so no setting above cools
   the phone — it converts spare GPU time into FPS, not into a cooler phone.
   Cutting heat needs less work per second, not less work per frame:
   - a 30 FPS mode, which halves the rendered frames (the GPU and present work;
     the game logic still runs at 60 updates/s, so speed is unchanged) --
     `RECOMP_FPS_CAP=30` sets the game's own 30 Hz render flag on every in-game
     update; the Android launcher and options screen offer it as *Frame rate*
     (Windows builds read the variable). Snow Jam, `RECOMP_AUTONAV=race`, 1080p,
     `[FRAMES]` log: S24 29.9-30.1 fps, p50 33.3 ms, p99 37-43 ms against
     59.8-60.3 fps, p50 16.6 ms, p99 19-24 ms at 60; OnePlus 5 29.9-30.1 fps,
     p50 33.2 ms, p99 35-43 ms against 35-52 fps, p50 18-21 ms, p99 25-104 ms
     at 60;
   - removing the per-frame readback: present the Vulkan image through a
     swapchain, or read back the previous frame while the next one renders, so
     the CPU never waits for the GPU (`vkr_frame_pixels` -> `vkWaitForFences`).
3. `RECOMP_VBLANK_HZ=30` does **not** do it: the presenter still ran at 60 and the
   guest did not slow down.

## Inside the frame: where the CPU goes

No perf events on this phone: `perf_event_open` refuses every event type for the
shell user (`cpu-cycles`, `cpu-clock`, `task-clock`, all "not supported on the
device"), so simpleperf is useless here. The sampler lives in the app instead
(`src/prof.c`): `RECOMP_PROFILE=<path>` arms `ITIMER_PROF` at 1 kHz,
`RECOMP_PROFILE_DELAY=<s>` holds it off until the loading screens are gone, and
each sample records the interrupted PC plus its host thread. Offsets are
resolved against the unstripped `libmain.so`, and system libraries by their own
`dladdr` module plus a pulled copy of the library.

A 20 s Snow Jam sample at 480p, by thread:

| thread | share | what it is doing |
|---|---|---|
| render / pushbuffer | 31% | `fetch_attr` 14%, `nv2a_exec_tex_info` 7%, `nv2a_pb_exec_method` 6%, `fetch_inputs` 5%, driver 9% |
| guest (recompiled) | 25% | `sub_00234A10` 7%, `recomp_fp_round24` 5%, linker64 11% |
| GPU register poller | 13% | 95% of its own samples in `sched_yield` |
| present (SDL thread) | 10% | `xbox_FramebufferApplyGamma` 27%, driver 14%, `libSDL2` 12% |

By module, and this is the part that decides what to work on:

| module | share |
|---|---|
| libmain.so (guest, renderer, toolkit) | 42% |
| libc.so — of which `sched_yield` alone | 33% — **16% of all samples** |
| vulkan.samsung.so | 12% |
| [vdso] (clock reads) | 4% |
| linker64 | 4% |

So a sixth of the CPU was one syscall: `YieldProcessor()` is `#define
YieldProcessor() sched_yield()` in the POSIX shim, so every spin in the toolkit
— and the GPU register poller is one — asks the scheduler for a context switch.
Turning it into the real pause instruction removed the yields (16% -> 0.1%) and
then measured **worse**: 49.0 FPS against 55.0 for the yield, back to back at
480p/41 C. The thread is latency-critical (the title spins on the PFB flush bit
it clears), so the spin defeats itself through power and cluster contention. The
shim keeps `sched_yield`, with that measurement in the comment; the fix that
would not trade one for the other is to wake the poller from the register write
that needs it instead of polling.

Two smaller notes from the same sample: `recomp_fp_round24` is 5% of the guest
thread (per-operation FP rounding for Xbox semantics, so it is correctness work,
not waste), and 11% of the guest thread sits in `linker64` — consistent with
general-dynamic TLS (`__tls_get_addr`) on the hot path, which the initial-exec
model would remove for a library that is loaded at start.

Sustained play is the other half of the heat story: after an hour of repeated
runs at 480p the same build measured 46 FPS at 44.5 C where it had started at
58 FPS at 39 C. The phone throttles, and every measurement above is only
comparable with an A/B run back to back and at the same battery temperature.

### Two things that did not work

**Initial-exec TLS** would delete `linker64` from the guest thread entirely, but
bionic will not have it in a dlopened library: `System.loadLibrary` fails with
`TLS symbol "g_mm0" in dlopened libmain.so referenced from libmain.so using IE
access model`, and nothing renders. The build does produce the right
relocations (`R_AARCH64_TLS_TPREL`, no `__tls_get_addr`), so it is the loader,
not the compiler. Getting the registers out of TLS needs a different model (a
single thread-pointer to a register block, or plain globals plus save/restore at
the guest-CPU hand-over), not a different `-ftls-model`.

**A byte->float table for vertex attributes.** `fetch_attr` divides by 255.0f,
which is a real divide for clang, and it is 17.5% of the render thread -- but
replacing the divides with a 256-entry table of the same values changed nothing:
527 samples of `fetch_attr` before, 531 after, same share of the thread. The
switch and the memory reads are the cost, not the arithmetic. What would move it
is not decoding attributes per vertex at all: build the converted vertex buffer
once per (buffer, layout, count) and reuse it across draws until the guest writes
into that range.

## After the swapchain present: the busy-waits

The same sampler on the 0.2.8 swapchain-present build (Snow Jam, 2340x1080,
MSAA off, 51 s sampled, 28,939 samples -- the sample counts compare builds
measured the same way; they are not CPU seconds, the [PERF] frame budget's
CPU figures are the absolute ones):

| thread | share | what it was doing |
|---|---|---|
| GPU executor (`nv2a_ack_thread`) | 41% | 23% `sched_yield` + 19% clock reads: idle spin at PUT; `fetch_attr` 7%, `nv2a_exec_tex_info` 5%, `fetch_inputs` 3% |
| guest (recompiled) | 26% | `recomp_fp_round24` 6%, `sub_00234A10` (KickOff spin) 1.3%, linker64 5% |
| register poller (`nv2a_reg_ack_thread`) | 12.5% | 93% `sched_yield` (the 2 ms spin window after every ack) |
| present (SDL thread) | 5.4% | 61% `vk_step_overlays`: rebuilding the ~9300-vertex pad every ~2 ms |
| audio | 7% | `apu_servo_run`, the music thread |

The gamma pass and the SDL upload went with the readback. What was left was
three busy-waits and one per-call vertex decode:

- `nv2a_reg_ack_thread` spins 50 us after an ack (`RECOMP_ACK_IDLE_US`) and
  then waits 200 us at a time (`RECOMP_ACK_SLEEP_US`, `xbox_HostSleepNs`);
  Windows keeps `Sleep(1)`.
- `nv2a_ack_thread` yields for 300 us when idle at PUT (`RECOMP_EXEC_IDLE_US`)
  and then waits 200 us at a time (`RECOMP_EXEC_SLEEP_US`); Windows keeps the
  yield loop.
- `touch_pad_collect` rebuilds the pad geometry only when the window or the
  pad state changed; `vk_step_overlays` posts on that signal.
- `fetch_inputs_all` fetches a batch's vertex inputs one attribute at a time
  (format and bounds arithmetic once per attribute, not once per vertex);
  INLINE_ARRAY data and unknown formats still take the per-vertex `fetch_attr`.

A 1 ms sleep is the wrong shape for the first two: the poller answers the
title's KickOff spin, which went from 1.3% to 15.5% of the process when the
poller slept a millisecond, and a 1 ms executor sleep lost frames (597 per
10 s against 600). With 200 us chunks:

| build | samples | frames / 10 s |
|---|---|---|
| before | 28,939 | 600 |
| after | 21,208 | 601, 601, 601 |

27% fewer CPU samples at the same frame rate. Left at the top of the executor
thread: `nv2a_exec_tex_info` 4.5% (the per-flip texture hash),
`fetch_inputs_all` 2.4%, `nv2a_pb_exec_method` 2%; the guest's KickOff spin
is 4.8% (the remainder of the 200 us ack latency) and the loader's TLS stubs
in the guest thread ~5%.

## The [PERF] frame budget in a log

Each `[PERF]` line -- the event summary at INFO, the slow-stretch WARN, the
minute line at DEBUG -- ends with where the span's time went. Default on, no
sampler, no thread dump; a report with a slow event says by itself whether
it waited on the GPU or on the CPU, and on which thread:

    [PERF] last minute: 59.9 FPS average, 1% low 39.6 FPS, worst frame 33 ms (3596 frames, 60 s); 16.7 ms/frame: GPU wait 10.0 ms, CPU 29.6 ms/frame (1.78 cores: Thread-2 34%, exec 30%, reg-ack 6%)

- **GPU wait** is the flip thread's wait on the frame's fence
  (`g_vkr_wait_ms`, vkr.c) per frame. Near the frame time: GPU-bound.
- **CPU ms/frame and cores** are the process CPU time between frames
  (`CLOCK_PROCESS_CPUTIME_ID`; `GetProcessTimes` on Windows). Measured on the
  S24 in a Snow Jam race: 1.78 cores, 16.7 ms/frame.
- **Thread shares** are `/proc/self/task` user+system ticks per thread over
  the span (POSIX; Windows prints the two figures only). Thread names:
  `game` and `flip` from thread_tune.c, `exec` and `reg-ack` from
  xbox_memory_layout.c; the rest keep the name their creator gave them.
- The software rasteriser (`RECOMP_GPU=sw`) logs `[PERF]` now too (no backend
  flip there before): GPU wait stays 0 and the CPU figure is the renderer.
- The ITIMER_PROF sampler's sample counts (above) compare two builds
  measured the same way; they are not CPU seconds -- use the budget's CPU
  figures for the absolute cost.

## The GPU frame on the S24

`RECOMP_VKR_GPUPROF=<ms>` timestamps every draw and the frame's tail (the
present pass, the guest copy) on the GPU clock; a frame over the threshold
prints its 8 costliest marks, and every 120 frames the average (`[GPUPROF]`,
in `stderr.log` with the other lines). `RECOMP_VKR_GPUPROF_MAX=<n>` raises
the 60-frame cap, `RECOMP_VKR_PASSLOG=1` counts render passes and offscreen
switches per frame.

A Snow Jam race frame on the S24 (2340x1080, 60 FPS, 600-1100 draws a frame,
GPU 9.5-10.5 ms average):

| part of the frame | time |
|---|---|
| present blit (gamma LUT + swapchain pass) | 1.25 ms -> 0.69 ms |
| copy to guest (640x480 blit + readback) | 0.25 ms |
| >750 draws (scene, HUD, shadow map) | the rest, ~10 us a draw |

The present pass cleared the whole swapchain image and then drew the blit
over all of it. When the picture fills the swapchain image (no pillarbox
bars: any full-screen aspect) the pass now uses a `LOAD_OP_DONT_CARE` render
pass instead: the present blit went from 1.25 to 0.69 ms a frame back to
back (`RECOMP_VKR_PRES_CLEAR=1` forces the clearing pass, for the A/B). The
race frame is three render passes: main, the shadow map's offscreen pass
(six switches in the briefing, one a race frame), and back into main; the
present pass is a fourth.

## Reproducing

    scripts/perf_bench.sh A 1080 2      # label, RECOMP_RES, RECOMP_MSAA
    scripts/perf_bench.sh E 480 0

Each run writes `recomp.cfg` itself and starts the game activity directly, so the
launcher cannot overwrite the configuration under test; it then samples the race
and prints FPS, GPU time and temperature. `RECOMP_FPS_LOG=1` and
`RECOMP_VKR_GPUPROF=<ms>` are what make the numbers appear (`[GPUPROF]` now
through stderr, the session log, like every other line).

## OnePlus 5 (Adreno 540, Vulkan 1.1)

The Adreno 5xx profile used to fall back to the software rasteriser because the
combiner shader would not compile there (4 stages: 37.7 s a pipeline; 8: never).
With the generated combiner modules (`RECOMP_VKR_FRAG_SPV`, `src/vk/frag_spv.c`)
and generated vertex program modules (`RECOMP_VSH_SPV`, `src/vk/vsh_spv.c`) it
compiles in 2-4 ms (one cold pipeline 0.4-1.9 s) and runs; the profile rule picks
Vulkan on Adreno 5xx.

Snow Jam, 480p, 16:9, MSAA off, `RECOMP_AUTONAV=race`, same run every time:

| build | FPS min 1 | FPS min 2 | GPU avg | 1% low |
|---|---|---|---|---|
| generated combiner shaders, vertex interpreter | 16.7 | 10.3 | 60-68 ms | 4.8 |
| + generated vertex shaders | 20.5 | 13.4 | 21-24 ms | 4.7 |
| + the depth-word fix below (screenshot run) | 28.2 | 19.8 -> 14.9 | 19-22 ms | 5.5-9.3 |

4 passes/frame, 2 offscreen switches (128x128 shadow maps), 88 pipelines, worst
frame 200-450 ms (a pipeline compile: 411-1855 ms max).

Profile during a race (`RECOMP_PROFILE`, `work/op5/sym_prof.py`): GPU register
poller thread 15.5% of samples (almost all `sched_yield`), pushbuffer executor
31% (`sched_yield` 809, `[vdso]` clock 590, `fetch_attr` 164, of 2471),
guest main thread 26% (`recomp_fp_round24` 170 of 8 s, D3D kickoff spin
`sub_00234A10` 96), SDL present thread 10.7% -- with `RECOMP_FPS_OVERLAY=1`
59% of that is `vk_step_overlays` (the overlay canvas redraw; keep the overlay
off in timing runs), audio 7%.

### The depth word (missing ground, black polygons)

Vulkan 1.1 has no extended dynamic state, so `create_pipeline` bakes depth test,
compare and the stencil state into the pipeline from the key. It read the key's
last word (`key[VKR_PIPE_WORDS - 1]`); when the key grew to 10 words that was the
vertex program hash (`key[9]`), not the depth word (`key[8]`). Every baked
pipeline took depth test/write/compare and stencil ops from hash bits: draws
with compare NEVER vanished (terrain chunks missing), others ignored depth or
wrote it unconditionally (black wedges, giant flat polygons, foliage cards).
`c9ad3c9` reads `key[8]`. `vkr_selftest` now checks depth (the far triangle
drawn after the near one must lose), and `RECOMP_VK_NOEDS=1` runs the baked
path on a desktop driver: before the fix `depth test: FAIL (near tri 255,255,0
...)`, after it the EDS and NOEDS BMPs are byte-identical.

Ruled out for the missing ground before that: the combiner modules (six states
match `nv2a_rc_eval`; the race's traced stage programs are only modes 0/1/3,
one or two texture stages), the texture cache (no per-texture eviction, a
768 MB purge only), render-pass switching (4 passes, 2 offscreen switches).

### After the depth fix: what limits the frame (2026-12-16)

Measured on the phone, 480p Snow Jam, `RECOMP_AUTONAV=race`, Vulkan + generated
shaders, MSAA off. `[PERF]`/`[VKRSTAT]` from the app's log; per-thread CPU from
`/proc/<pid>/task/*/stat` (utime+stime, 100 Hz) sampled over 53 s of racing
(~1180 frames, 22.7 FPS):

| thread | CPU |
|---|---|
| pushbuffer executor (ack thread) | 95.9 % of one core = 43 ms/frame (14 ms recording, 29 ms spinning: sched_yield + QPC) |
| guest main thread | 77.8 % of one core = 35 ms/frame |
| register poller | 21.9 % (sched_yield) |
| next two guest threads | 18.6 %, 13.7 % |
| SDL present thread | 7.1 % (was 8.7 % before the touch-pad cache) |

Process total 2.6 cores. GPU 17.7-20 ms/frame (`[GPUPROF] 120 frames`, flat over
6 minutes). The frame timer fires 60.0 times a second (16.68 ms mean, 0 late,
`RECOMP_FRAMETIMER_STATS=1`), the guest CPU is never held > 0 ms and battery
temperature goes 32.5 -> 33.2 C over a 4-minute race: no throttling, no lagging
tick clock. Frame time 44 ms = the guest main thread's 35 ms plus ~9 ms of
waits; the executor and GPU overlap with it. A frame at 60 FPS needs the guest
main thread under ~12 ms and the GPU under 16 ms.

Where the guest main thread's samples go (`RECOMP_PROFILE`, minute 2, 3895
samples): 20.0 % in linker64's TLS resolver (`?+0x1ca7c..0x1cab0`),
`recomp_fp_round24` 7.9 %, D3D kickoff spin `sub_00234A10` 4.8 %,
`recomp_parity8` 2.7 %, XMM helpers ~4 %, the rest across ~60 guest functions of
1-2 % each. The TLS resolver is called for nearly every guest register access:
the register variables are `__thread` in a dlopened .so, so clang emits a
TLSDESC call (GOT slot -> linkers64 resolver -> `ldr [tpidr_el0, x0]`) per
access; 71 TLSDESC slots in libmain.so. `RECOMP_PROFILE_MAPS=1` (src/prof.c)
writes /proc/self/maps beside the profile to name such code.

Ruled out, each by A/B at 480p:

* anisotropic filtering: `RECOMP_ANISO=0` 18.5-24.1 ms GPU vs 17.8-25.5 base.
* shadow-map receiver draws: `RECOMP_VKR_NO_SHADOW=1` 19.1-22.6 ms, no change.
* GPU vertex programs: `RECOMP_GPU_VSH=0` 17.3-19.1 ms, same GPU time (the
  generated vertex shaders cost little; the interpreter did, 60 ms).
* fill-bound: 4:3 640x480 vs 16:9 853x480 -> 14.5-17.5 ms vs 17.8-25.5 ms,
  tracking pixel count (0.75x).
* GPUPROF per-draw attribution on Adreno (TBDR): the 15-25 ms "draw" is a
  different draw in each frame (n 3 stages 00000, n 330 stages 00021, n 498
  stage 00001) -- the pass's cost lands on whichever draw the tiler flushes
  at; only the frame total is meaningful.
* pipeline compiles after minute 0: none in the log; the FPS decay 25 -> 13 is
  the scene's guest work growing, GPU flat.
* frame timer / guest CPU holds: see above, both clean.
* touch-pad geometry rebuild (fixed, toolkit 29c8591): SDL thread 8.7 -> 2.5 %
  of samples, no FPS change (not the bottleneck).

Gate G5, cold run: env.cfg with only RECOMP_AUTONAV/RECOMP_SKIP_INTRO/FAST_BOOT/
LOG_LEVEL (no GPU or shader knobs). The phone logs `[VKR] profile: adreno-5xx,
tier 0 (generated combiner and vertex shaders; its compiler cannot build the
interpreter)`, `[VKR] path: render pass path, push descriptors, baked state`,
and the race runs: `[PERF] last minute: 24.1 FPS average`. recomp.cfg on the
phone holds RECOMP_RES=1080, so this cold run renders at 1440x1080 (x2.25) --
same 24 FPS as at 480p, i.e. the guest main thread (35 ms/frame), not the GPU,
is the limit at this resolution too (GPU ~45 ms at 1440x1080 by the 480p
scaling).

### S24 (Xclipse 940): the generated shaders vs the interpreter (2026-12-16)

Xclipse 940, Vulkan 1.3 dynamic rendering, driver 25.3.3, vendor 0x144D, build
0.2.8-s24ab-dev-f5f12c7, Snow Jam, MSAA off, `RECOMP_AUTONAV=race`,
`RECOMP_VKR_GPUPROF=18`; interpreter (the profile default for xclipse) vs
`RECOMP_VKR_FRAG_SPV=1 RECOMP_VSH_SPV=1`:

| resolution | mode | GPU avg (`[GPUPROF] 120 frames`) | GPU max | `[PERF] last minute` | 1% low |
| --- | --- | --- | --- | --- | --- |
| 1040x480 | interpreter | 9.4–9.9 ms | 11–13 ms | 59.5 FPS | 47.1 |
| 1040x480 | generated | 4.6–4.9 ms | 4.8–5.2 ms | 59.2 FPS | 36.7 |
| 1080p (recomp.cfg) | interpreter | 12.0–14.5 ms | 14–16.5 ms | 59.5 FPS | 39.6 |
| 1080p | generated | 6.8–7.4 ms | 7–7.6 ms | 59.5 FPS | 43.0 |

GPU time halves at both resolutions; FPS is at the vsync cap either way. One
module per combiner state: 84 pipeline lines against 48, first compiles 17–88 ms
(interpreter 9–23 ms), cached afterwards; the 49-word key list
(`vkr_pipe_keys_144d_2600200_104869891_v2.bin`, 48 keys) works on this driver.
No errors; the race image matches the interpreter's.

### The OnePlus 5 cyclic stutter: frame cadence, not a stall (2026-12-16)

480p Snow Jam at 23 FPS: `[PERF]` reports 1% low ~5 FPS and a WARN line for
every frame over 100 ms (40-170 per minute) -- frames of 100-270 ms between
stretches of smooth ~30 FPS. `RECOMP_HITCH_PROBE=1|2` (src/perf.c) on the
OnePlus 5:

- a hitch frame carries **7-12 game updates** (60 Hz steps of `sub_000CC8F0`),
  a normal frame 2-3 (60 updates/s over 23.6 flips/s = 2.5);
- its CPU scales the same way, ~30 ms CPU per update: 220-390 ms for the
  frame against 87 ms/frame average (2.05 cores);
- the threads that used it are the usual ones (guest main, the two `exec`
  threads, 20-40 ms each), and the /proc wait-channel samples show them
  running (`0`), not in a lock or I/O wait. GPU wait 13-24 ms. One texture
  made, 0 new.

So the hitch is not a stall: the app kept taking simulation ticks while no
frame went out. A rendered frame costs ~2.5 ticks of CPU work (43 ms at 2.05
cores) against a 30 Hz render cadence (every 2 ticks, 33 ms); a frame that
slips past its slot leaves the loop working through 8-12 queued ticks before
the next flip -- 150-270 ms without a new frame, then the 2-tick rhythm again.
It is the guest-CPU limit (35 ms/frame) showing up as frame pacing; the S24
shows 1% low 37-47 FPS and no such frames.
