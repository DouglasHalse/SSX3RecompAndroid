# Custom Vulkan driver (Turnip)

**Advanced → GPU driver** in the launcher chooses the Vulkan driver:

- **System** (default): the phone's own `libvulkan.so`.
- **Turnip**: a bundled Mesa Turnip package (MIT, v26.0.0 R8, Vulkan 1.4.335),
  for Adreno 6xx–8xx on **Android 11 (API 30) or newer** (see below).

The choice is written into `recomp.cfg` as `RECOMP_VK_DRIVER=system|turnip`
plus, when Turnip is chosen, `RECOMP_VK_HOOK_DIR` (the app's
`nativeLibraryDir`, holding the four libadrenotools hook libraries),
`RECOMP_VK_DRIVER_DIR` (the app's *internal* files:
`files/gpu_drivers/turnip/`; adrenotools and Android's linker refuse to
dlopen from `/sdcard`) and `RECOMP_VK_DRIVER_LIB` (the `.so` name read from
the package's `meta.json`). `src/android/vk_driver.c` opens the driver with
`adrenotools_open_libvulkan()` and probes it with a throw-away instance: the
probe looks at the answering physical device's name and only accepts a driver
that reports itself as `Turnip …` (libadrenotools falls back to the vendor
driver inside the same call when the custom `.so` cannot be loaded, so a
working handle does not prove Turnip loaded). Anything else is refused and the
port falls back to the system driver before the renderer starts. `src/vk` resolves
every Vulkan entry point through volk (`third_party/volk`), initialised either
from that custom loader or from the system one; `libmain.so` has no direct
`libvulkan` import.

## What is bundled

`android/assets/gpu_driver/turnip_v26.0.0_r8.zip`

- K11MCH1/AdrenoToolsDrivers release `v26.0.0-rc08`, asset
  `Turnip_v26.0.0_R8.zip`
  <https://github.com/K11MCH1/AdrenoToolsDrivers/releases/download/v26.0.0-rc08/Turnip_v26.0.0_R8.zip>
- sha256 `e634db0f929e2205e95511c769071817d0390180ec72c8e690bc76375e813715`,
  3,478,359 bytes: `meta.json` (291 B; `libraryName` = `vulkan.ad07xx.so`) and
  `vulkan.ad07xx.so` (17,159,433 B). Built from Mesa main, MIT.
- Supports Adreno 6xx, 7xx, 8xx (a610 and a644 are in Mesa's device table).
  NOT Adreno 5xx, NOT Mali / Xclipse / PowerVR.
- **Needs Android 11 (API 30) or newer.** The packaged `vulkan.ad07xx.so`
  imports bionic's C11 `call_once`, which bionic only exports from API 30
  (`__INTRODUCED_IN(30)` in the NDK's `threads.h`); the package's `meta.json`
  says `minApi: 27`, which is wrong. On Android 10 the `.so` cannot be loaded
  at all (`dlopen failed: cannot locate symbol "call_once"`) and the port falls
  back to the phone's driver, printing the same `no Vulkan device for this
  GPU, using the system driver` line as an unsupported GPU.
- The package is pinned by the file name and the sha256 above; updating it is
  a deliberate, re-tested commit.

## Size

| | bytes |
| --- | --- |
| APK 0.2.7 (before) | 9,835,555 |
| Turnip zip asset | +3,478,359 |
| hooks + volk/libadrenotools + libmain growth | +151,096 |
| APK with the bundled driver | 13,465,010 |
| extracted driver on device (after first Play) | +17,159,433 in app-private files |

## Testing a custom driver on a phone

1. Install the APK, Options → ADVANCED → GPU driver → TURNIP, back, Play.
2. `adb logcat -s SSX3 | grep -E "VKDRV|\[VKR\] (device|profile|path):"`

   `[VKDRV]`, `[VKR] device:` and `[VKR] profile:` are INFO lines, visible at
   the default log level (no `RECOMP_LOG_LEVEL=debug` needed).

   On an Adreno 6xx–8xx phone (Android 11 or newer):

   ```
   [VKDRV] unpacked turnip: 17159433 bytes in /data/user/0/com.douglashalse.ssx3/files/gpu_drivers/turnip
   [VKDRV] driver=turnip (/data/user/0/com.douglashalse.ssx3/files/gpu_drivers/turnip/vulkan.ad07xx.so)
   [VKR] device: Turnip Adreno (TM) 610 (Vulkan 1.3, driver ...)
   [VKR] profile: adreno-6xx, tier 1 (...)
   ```

   On an Android 11+ device Turnip has no support for (Xclipse, Adreno 5xx,
   Mali, PowerVR) the probe sees no `Turnip …` device:

   ```
   [VKDRV] driver=turnip: no Vulkan device for this GPU, using the system driver
   [VKR] device: <the phone's own GPU> ...
   ```

   On Android 10 (any GPU) the bundled `.so` cannot be loaded (no `call_once`);
   libadrenotools falls back to the phone's driver inside the same call and the
   device-name check refuses it — the same fallback line:

   ```
   [VKDRV] driver=turnip: no Vulkan device for this GPU, using the system driver
   [VKR] device: <the phone's own GPU> ...
   ```

   and the game still boots.
3. A/B against System on the same race: `RECOMP_VKR_GPUPROF=8` and the `[PERF]`
   line. The port is guest-CPU-bound on the devices measured so far (S24: GPU
   7.2–7.5 ms at 1080p, 59.5 FPS; OnePlus 5: GPU 12–19 ms, guest threads
   50 ms of CPU per 24 ms frame), so do not expect FPS gains; this is a
   compatibility/troubleshooting option.
4. A `gpu.cfg` software-fallback record is keyed by driver (`driver=` line):
   a Turnip stall does not switch the system driver to software, and vice
   versa. `vkr_report.txt` names the selected custom driver.
