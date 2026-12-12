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
   twice. Delete the file to try Vulkan again.
3. The GPU table.

## The table

| Device reports | Renderer | Why |
| --- | --- | --- |
| Adreno 1xx–5xx (`Adreno (TM) 540`, `505`, `530`, …) | **software** | Its shader compiler's cost is superlinear in unrolled code. The combiner fragment shader is an unrolled 8-stage interpreter; on an Adreno 540 four stages take **37.7 s per pipeline** and eight stages **never finish**. The same device compiles a trivial shader in 2–120 ms and draws at **48 fps**, so the GPU is not the problem — the shader is. Until the combiner is generated per program instead of interpreted, this generation cannot run the port's pipeline. |
| Adreno 6xx (`610`–`690`) | Vulkan | Compiles the combiner in milliseconds; this is the generation the Vulkan path was tuned on. |
| Adreno 7xx / 8xx | Vulkan | Current generation, full feature set. |
| Mali-G / Immortalis | Vulkan | Compiles the shader set. Vulkan 1.1 parts take the render pass path (`VK_KHR_dynamic_rendering` is absent), which is the same path Adreno 6xx uses. |
| Xclipse (RDNA-based) | Vulkan | Verified on an S24: dynamic rendering path, 60 fps. |
| PowerVR | Vulkan, with the stall guard | Driver quality varies by device; the guard below turns a refusal into a fallback instead of a hang. |
| `SwiftShader`, `llvmpipe`, `lavapipe` | **software** | A software Vulkan device is slower than the port's own rasteriser on the same CPU. |

Anything not matched is tried as a normal GPU.

## The stall guard

`vkCreateGraphicsPipelines` cannot be cancelled. When a driver never returns
from it, the render thread is gone and the port shows “Loading…” forever with
no error — which reads as a broken port and hides the real cause.

Every pipeline creation is therefore watched: if one is in flight and nothing
has completed for `RECOMP_GPU_STALL_S` seconds (default 20; a healthy driver
needs milliseconds, the slowest measured is 120 ms), the renderer writes
`gpu.cfg` with `renderer=sw` and exits with code **120**. The next start uses
the software rasteriser and the game runs.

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
- To retry a device that fell back: delete `<files>/gpu.cfg`.
- To see the decision: the log line `[VKR] profile: <family>, tier <n> (<reason>)`
  on success, `[VKR] <family>: software rasteriser kept - <reason>` when the
  GPU is refused.

`<files>` is `/sdcard/Android/data/com.douglashalse.ssx3/files/ssx3` on Android
(default package).
