# The frame path

What happens between the guest drawing a frame and the phone showing it, what it costs, and what
the next step (66) has to change. Written against `src/vk/vkr.c`, `src/vk/vkr_backend.c` and
`docs/android/PERF.md`.

## Today, per frame

1. The executor records the frame into `vkr`. At the flip, `vkr_flip_submit` resolves MSAA, blits
   the colour target down to guest size (`down`, 640×480) and copies the full-resolution image into
   a host-visible buffer (`fr[slot].rb`), then submits with a fence.
2. `flip_thread` (`vkr_backend.c:319`) wakes on the job, waits the fence (`vkr_frame_pixels`),
   `memcpy`s the guest-size rows into emulated guest memory, runs `xbox_FramebufferApplyGamma` over
   the guest image, and publishes the full image to the presenter.
3. The presenter (toolkit `fb_present_sdl.c`) uploads that image as an SDL texture and blits it to
   the window, drawing the port's own screens (options, menus) over it.

Two frames are in flight, so the render thread does not wait for the present. What remains is
bandwidth and CPU: at panel height the full image is 2.5 MPix, 10 MB down and 10 MB up per frame at
60 FPS, plus a CPU gamma pass over it.

## The swapchain present (Android)

`vkr_flip_submit` now blits the resolved image straight into a window swapchain image
(`src/vk/vkr_present_inc.h`; the gamma LUT is applied in the blit shader, `present.frag`) and draws
the touch pad, the FPS counter and the port's own screens as Vulkan geometry over it
(`overlay.vert/.frag`); `vkQueuePresentKHR` shows it. The 640×480 guest copy stays. The readback
path above remains for `RECOMP_VK_PRESENT=0`, for a device the renderer declines (software
rasteriser) and as the fallback when the surface cannot be created.

Measured on the S24 (Snow Jam, 2340×1080, `RECOMP_VKR_PASSLOG` / `RECOMP_VKR_GPUPROF`): GPU
9.6–10.8 ms a frame, 5 passes (2–3 offscreen switches to 128×128 shadow maps, which cost nothing
measurable: skipping the shadow draws leaves GPU time unchanged), the same GPU time at 720p as at
1080p (not fill-bound), the present pass about 2.4 ms.

## Measured (PERF.md, S24, Snow Jam)

| internal target | mean FPS | p10 | GPU ms |
|---|---|---|---|
| panel, 2x MSAA | 53.4 | 41.7 | 12.8 |
| panel, no MSAA | 53.7 | 43.3 | 8.8 |
| 720p, no MSAA | 55.7 | 47.5 | 9.0 |
| 480p (original), no MSAA | 58.0 | 56.8 | 8.8 |

Only the original target holds 60. MSAA, shadows and draw distance move GPU time, not the frame
rate; the present path does.

## 66 — present without the readback

**A. Swapchain present (the real fix).** Create a `VkSurfaceKHR` on the SDL window's
`ANativeWindow` (`SDL_Vulkan_CreateSurface`) and present the resolved image directly. Three things
have to move with it:

- Gamma and the CRT shader currently live in the presenter's pixel path; they must move into the
  Vulkan pass, or the swapchain path renders differently from the SDL one.
- The port's own screens (options, menus) are drawn by the presenter over the image; either they
  move into the Vulkan frame or the port keeps a composed texture for those screens only.
- The 640×480 guest copy stays: the game reads its own framebuffer, and the software path still
  needs it.

Acceptance: at `Render resolution = Panel`, 5 minutes of Snow Jam holds 60 (p10 ≥ 55); a screenshot
matches the current build at 720p within a bit-exact or perceptual threshold; `RECOMP_DUMP_FRAME`
still writes; an `RECOMP_AUTONAV=race` run still passes.

**B. Half-step, no new surface.** Read back at 720p at most and let the presenter upscale. Cuts the
copy to 3.7 MB and the gamma pass proportionally, and cannot look worse than the 720p row does now.
Cheap enough to try first.

**C. Overlap is already there.** Two frames in flight, and the wait happens on the flip thread. What
is left is bandwidth, so more slots do not help.

## 31 — the poller

The GPU register poller is `nv2a_reg_ack_thread` in the toolkit
(`src/kernel/xbox_memory_layout.c`, created at `1346`). The profile puts 13% of samples in it, 95% of
those inside `sched_yield`. It should block on the event the executor signals on a GPU kickoff, with
a 1 ms timeout as the fallback for guest writes that have no event. Target: under 2% CPU with no
frame-time change; measure with `RECOMP_PROFILE` before and after.

Done: the poller spins 50 us after an ack (`RECOMP_ACK_IDLE_US`) and then waits 200 us at a time
(`RECOMP_ACK_SLEEP_US`) instead of the 2 ms spin window and 1 ms sleeps; the executor's loop sleeps
200 us chunks after 300 us idle at PUT too (`RECOMP_EXEC_IDLE_US`, `RECOMP_EXEC_SLEEP_US`, POSIX).
The poller dropped from 12.5% to ~5% of the process (2% of a core) at a 200 us ack latency instead
of the microseconds it spun for. A 1 ms sleep was tried and is the wrong shape for either thread:
it put the title's KickOff spin (`sub_00234A10`) from 1.3% to 15.5% of the process and the
executor's cost 3 frames per 10 s. Numbers in PERF.md.

## 13 — backgrounding

The window, surface and present loop are the toolkit's (`fb_present_sdl.c`); the Vulkan device is
offscreen and has no surface of its own, so the device itself never sees the app go away. What can
break is the presenter's SDL texture/renderer across `surfaceDestroyed`/`surfaceCreated`, and the
game thread running ahead while the presenter is parked.

Test matrix, all on the phone: Home, screen off/on, incoming call overlay, task switch, USB-C
display, and a 10-minute background with the app still resident. Pass = picture returns without a
restart, guest state kept, no visible fast-forward, no `VK_ERROR_DEVICE_LOST` in the log.

## What this branch already does

- Bounded fence waits with device and driver in the message (`RECOMP_VK_WAIT_MS`, default 8 s).
- A persisted `VkPipelineCache` keyed by device + driver, so a route's first minutes reuse the last
  run's compiles.
- `Surface.setFrameRate(60, FIXED_SOURCE)` on the surface SDL presents into.
- `ssx3_TuneThread`: best-effort `nice -10` on the game and flip threads, and big-cluster pinning
  when `RECOMP_TUNE=1`.
