# Which devices can run this

The port needs, at minimum:

- Android 10 or newer (API 29+), `arm64-v8a`.
- A Vulkan 1.1 driver.

Everything above 1.1 is an optimisation, not a requirement. Three axes each have
a fallback, and the driver is probed once at startup:

| Axis | Fast path | Fallback |
|---|---|---|
| Passes | Vulkan 1.3 `dynamicRendering` + `synchronization2` | `VkRenderPass` and framebuffers (core 1.0) |
| Descriptors | push descriptors (1.4 core or `VK_KHR_push_descriptor`) | one descriptor set per texture tuple, the uniform offset as a dynamic offset |
| Depth/stencil state | Vulkan 1.3 or `VK_EXT_extended_dynamic_state` | baked into the pipeline key (one pipeline per state) |

The axes are independent: a Vulkan 1.3 device without push descriptors works,
and a Vulkan 1.1 device with the extended-dynamic-state extension but nothing
else works too. A driver is only refused when the device cannot be created at
all (`[VKR] init failed`).

The startup log names all three choices:

    [VKR] device: <name> (Vulkan <major>.<minor>, driver <...>, vendor <id>), render pass path
    [VKR] path: render pass path, descriptor sets, baked state

The `path:` prefix matters: a line that matches no `[TAG]` entry in `src/log.c`'s
level table is filtered out at the default level, so an unnamed VKR line reaches
neither logcat nor the launcher's LOGS screen.

To read it: `adb logcat -s SSX3 | grep VKR`.

The same line is written to `vkr_report.txt` in the game folder and shown on the
Options screen, under BACK. `LAST RUN` carries the three choices in short form and
the line under it the device and its Vulkan version:

    RENDER PASS · SETS · BAKED
    SAMSUNG GALAXY S9 · VK 1.1

so a screenshot of that block is a complete device report, and no logcat is needed.

To force a fallback on a device that has the fast path, for testing, add these
lines to `recomp.cfg` in the game folder (or set the variables in the
environment):

    RECOMP_VK_LEGACY=1      render pass path instead of dynamic rendering
    RECOMP_VK_NOPUSH=1      descriptor sets instead of push descriptors
    RECOMP_VK_NOEDS=1       baked depth/stencil state instead of dynamic state

`RECOMP_VK_LEGACY` also overrides the one vendor rule on this axis: Qualcomm
Adreno (vendor `0x5143`) picks the cached render passes by default even on a
Vulkan 1.3 driver, so `RECOMP_VK_LEGACY=0` puts an Adreno device back on
dynamic rendering for an A/B.

All paths run the same shaders, the same pipeline state and the same image
management; only how a pass is begun, how descriptors are bound and where the
depth state lives differ. `vkr_selftest` renders a first triangle with depth,
then four frames of 240/240/120 draws that switch the texture tuple and the
depth/stencil state every draw, with a texture purge between two of them. Every
configuration must produce byte-identical output:

    vkr_selftest modern.bmp                                        # everything on
    RECOMP_VK_LEGACY=1            vkr_selftest legacy.bmp
    RECOMP_VK_NOPUSH=1            vkr_selftest sets.bmp
    RECOMP_VK_NOEDS=1             vkr_selftest baked.bmp
    RECOMP_VK_LEGACY=1 RECOMP_VK_NOPUSH=1 RECOMP_VK_NOEDS=1 \
                                  vkr_selftest vulkan11.bmp        # a Mali r19 phone
    cmp modern.bmp legacy.bmp && cmp modern.bmp sets.bmp && \
    cmp modern.bmp baked.bmp && cmp modern.bmp vulkan11.bmp

Verified so far:

- RTX 3080 Ti, Vulkan 1.4, Windows build of `vkr_selftest`: all five
  configurations render byte-identical frames (`cmp` clean), and the Vulkan
  validation layer reports the same set of messages on each.
- Samsung Galaxy S24 (SM-S921B, Xclipse 940, Vulkan 1.3, driver 25.3.3, Android
  17), arm64 build of `vkr_selftest`: all five configurations render
  byte-identical frames (same MD5), each printing its own path line. The
  Vulkan-1.1 configuration there is `render pass path, descriptor sets, baked
  state` on real mobile silicon, which is the code a Mali r19 phone runs.
- ARM Mali r19p0 (Galaxy S9, Exynos 9810) and an Android emulator: **not
  verified.** The report screen is what a Mali user needs to send.

`[VKR] pipeline: 1153.4 ms` - the Xclipse 940 spends 1.1-1.4 s per graphics
pipeline on a first run, so on phones the pipeline cache is not a nicety: a
driver without extended dynamic state pays that for each baked variant once,
then loads them from the cache.

Every pipeline the renderer creates has its state key appended to
`vkr_pipe_keys_<vendor>_<device>_<driver>_v1.bin` beside the cache. When the
cache is warm (a later run), the listed keys that still match the current
configuration (MSAA, rider tags, dynamic-state and specialization switches)
are built by a background thread at startup, so the first race does not meet
them cold (`[VKR] preload: N built, M skipped of K listed pipelines`). The
render thread's first use claims its key through the pipeline table and the
preload skips or discards it. `RECOMP_VKR_PRELOAD=0` turns the preload off.

## Driver classes

The two extensions with the widest gap between "Vulkan version" and "what the
driver carries" are push descriptors and extended dynamic state. Both are probed
by name; neither is inferred from the Vulkan version. The ARM Mali r18/r19
drivers (Bifrost: G52/G71/G72/G76, Android 9-10) have neither, and no
`dualSrcBlend`, `samplerAnisotropy`, `textureCompressionBC` or `wideLines`
either. The port degrades on those four (rider tags off, anisotropic filtering
off, HD texture packs off, 1 px lines), which is cosmetic rather than a refusal.
