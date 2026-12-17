# Which phones run the Vulkan renderer, and why

The port can draw with the GPU (Vulkan) or with its own software rasteriser.
The choice is not a preference: some drivers cannot build the renderer's
shaders at all, and on those the software path is the only one that produces a
picture. This page lists the rules the build applies, the measurement behind
each one, and how to override them.

Everything here is decided in `src/gpu_profile.c` from the values
`VkPhysicalDeviceProperties` reports, before the first pipeline is created.

## Order of precedence

1. `RECOMP_GPU` (from `recomp.cfg`, `env.cfg`, or the launcher's
   **Advanced → Renderer** row): `vk` forces Vulkan, `sw`/`0` forces the
   software rasteriser, `auto` (the default) applies the table below.
2. `<files>/gpu.cfg`: written by the renderer itself when a driver could not
   finish a pipeline. It survives restarts so the same device does not hang
   twice, and it names the build that wrote it: a different build deletes it
   and tries the GPU once more. Delete the file to retry sooner.
3. The GPU table.

## The table

| Device reports | Renderer | Why |
| --- | --- | --- |
| Adreno 1xx–5xx (`Adreno (TM) 540`, `505`, `530`, …) | Vulkan, generated shaders (`frag_spv` + `vsh_spv`) | Its shader compiler's cost is superlinear in unrolled code: the combiner interpreter is an unrolled 8-stage shader and on an Adreno 540 four stages take **37.7 s per pipeline** and eight stages never finish. The generated per-state combiner and vertex-program modules are straight-line code the same driver compiles in milliseconds (OnePlus 5: 2–4 ms typical, 0.4–1.9 s for one cold pipeline), so this generation runs the Vulkan path: 480p Snow Jam 20–25 FPS in the first minute, GPU 17.7 ms — there the guest CPU is the frame limit (35 ms/frame). |
| Adreno 6xx (`610`–`690`) | Vulkan, generated shaders (`frag_spv` + `vsh_spv`) | Mid-range; Panel auto is capped at 720p (tier 1). This is the generation the Vulkan path was tuned on; the interpreter also compiles here (`RECOMP_VKR_FRAG_SPV=0`, `RECOMP_VSH_SPV=0`). On Vulkan 1.3 drivers it takes the render pass path (see below). |
| Adreno 7xx / 8xx | Vulkan, generated shaders (`frag_spv` + `vsh_spv`) | Current generation, full feature set. Render pass path on Vulkan 1.3 drivers, like every Adreno. |
| Mali-G / Immortalis | Vulkan, generated shaders (`frag_spv` + `vsh_spv`) | The interpreter builds here and the generated modules have not been run on a Mali device yet (`RECOMP_VKR_FRAG_SPV=0`, `RECOMP_VSH_SPV=0` put the interpreter back). Vulkan 1.1 parts take the render pass path (`VK_KHR_dynamic_rendering` is absent), which is the same path Adreno 6xx uses. |
| Xclipse (RDNA-based) | Vulkan, generated shaders (`frag_spv` + `vsh_spv`) | Verified on an S24: dynamic rendering path, 60 fps; the generated shaders cut the 1080p race's GPU time from 9.7–10.3 ms to 6.7–7.5 ms and the 480p's to 3.9–4.0 ms. |
| PowerVR | Vulkan, generated shaders (`frag_spv` + `vsh_spv`) | A GE8320 (Galaxy Tab A7 Lite, driver 1.386.1368) never returned from the interpreter's pipeline and the stall guard fell back to software (0.5 FPS in a race); the generated modules compile in 50-300 ms on the same driver and the render pass path draws the race correctly at about 2 FPS (CPU-bound: ~1.1 s of CPU per race frame on Cortex-A53 cores). |
| `SwiftShader`, `llvmpipe`, `lavapipe` | **software** | A software Vulkan device is slower than the port's own rasteriser on the same CPU. |

Anything not matched is tried as a normal GPU.

Every Vulkan family draws with the generated combiner and vertex shaders
(`frag_spv.c`, `vsh_spv.c`) by default: one SPIR-V module per combiner state
and one per guest vertex program. `RECOMP_VKR_FRAG_SPV=0` and
`RECOMP_VSH_SPV=0` put the interpreter back (a specialization-constant
module per state). On an Xclipse 940 the generated shaders cut the 1080p
race's GPU time from 9.7–10.3 ms to 6.7–7.5 ms; on Adreno 5xx and PowerVR
the interpreter's pipeline never compiles.

Adreno devices (vendor `0x5143`) take the render pass path even on a Vulkan 1.3
driver: the cached render passes cost less than a `vkCmdBeginRendering` per
pass on that driver, so `RECOMP_VK_LEGACY=0` is needed to force dynamic
rendering back on for an A/B.

The Android launcher's automatic *Panel* render resolution is capped by the
tier the table above gives the device: 720p on tier 1 (Adreno 6xx, Mali) and
480p on tier 0; an explicit resolution is used as chosen.

A custom driver can be selected in the launcher (**Advanced → GPU driver**):
**System** (default, the phone's own libvulkan) or the bundled Mesa Turnip
package (`android/assets/gpu_driver/turnip_v26.0.0_r8.zip`, K11MCH1
AdrenoToolsDrivers v26.0.0 R8, Vulkan 1.4.335, MIT). Turnip has devices for
Adreno 6xx–8xx only and needs Android 11 (API 30) or newer (the bundled `.so`
imports bionic's `call_once`); on any other GPU, an Adreno 5xx, or Android 10,
the loader finds no Turnip device or cannot load the driver, and the port falls
back to the system driver with a `[VKDRV]` log line (see
`docs/android/GPU-DRIVER.md`). It is not a performance feature on
this port — the guest CPU is the frame limit — it is for GPUs whose stock
driver misbehaves.

## The stall guard

`vkCreateGraphicsPipelines` cannot be cancelled. When a driver never returns
from it, the render thread is gone and the port shows “Loading…” forever with
no error — which reads as a broken port and hides the real cause.

Every pipeline creation is therefore watched: if one is in flight and no frame
has reached the screen for `RECOMP_GPU_STALL_S` seconds (default 120, and 300
before the first frame; a healthy driver needs milliseconds), the renderer
writes `gpu.cfg` with `renderer=sw` and exits with code **120**. The next
start uses the software rasteriser and the game runs.

A frame on screen is the sign of life, not a submitted one: on a slow device a
submitted frame can be a minute from the display. Each pipeline creation logs
its duration and how long the screen had gone without a frame
(`[VKR] pipeline: 20.3 ms (..., 250 ms since the last frame)`), which is what
separates a slow driver from a hung one in a report.

This is the reason the guard exists rather than a longer timeout: a driver that
is going to fail does it by hanging, not by returning an error (`VkResult` is
never seen), so nothing in the app can time it out except its own watchdog.

## What to expect on each family

Measured on a OnePlus 5 (Snapdragon 835, Adreno 540, driver 512.415.0,
Android 10), PAL disc, Snow Jam race:

| | Software rasteriser | Vulkan |
| --- | --- | --- |
| 720p | ~5 % of real time | hangs (combiner shader) |
| 480p | ~20 % | hangs |
| 320p, 6 raster threads | ~47 % | 48 fps with a trivial shader |
| A 6:35 race | ~30 min wall clock | — |

So on Adreno 5xx the game is playable but slow, and the settings that help are
**Render resolution 480/320** and the software rasteriser's thread count
(`RECOMP_RASTER_THREADS`, default `cpus - 4`).

On Adreno 6xx and newer, and on Xclipse/Mali, the Vulkan path is the intended
one and reaches the frame rates in the README; the pipeline cache
(`vkr_pipe_cache` in the files directory) removes the first-run compile stall
after the first launch.

## Overriding

- In the launcher: **Advanced → Renderer → Vulkan / Software / Auto**.
- Without adb access, drop a file: `<files>/env.cfg` with `RECOMP_GPU=vk`.
- To retry a device that fell back: delete `<files>/gpu.cfg`, or pick
  **Advanced → Renderer → Vulkan**; a new build retries by itself.
- To see the decision: the log line `[VKR] profile: <family>, tier <n> (<reason>)`
  on success, `[VKR] software rasteriser kept (<family>): <reason>` when the
  GPU is refused. The settings screen's **LAST RUN** line says
  `SOFTWARE · <reason>` after a fallback, `REFUSED · NO <extension>` when the
  driver lacks one, and the path otherwise.

`<files>` is `/sdcard/Android/data/com.douglashalse.ssx3/files/ssx3` on Android
(default package).
