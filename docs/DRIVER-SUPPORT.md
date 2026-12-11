# Which devices can run this

The port needs, at minimum:

- Android 10 or newer (API 29+), `arm64-v8a`.
- A Vulkan 1.1 driver.
- `VK_KHR_push_descriptor` (the draw path pushes descriptor sets; there is no
  plain-descriptor fallback yet).
- Either Vulkan 1.3 (`dynamicRendering` + `synchronization2`), which selects the
  dynamic rendering path, or `VK_EXT_extended_dynamic_state`, which selects the
  render pass path. A driver with neither is refused at startup with one log
  line naming what is missing.

The startup log says which path a device took:

    [VKR] device: <name> (Vulkan <major>.<minor>, driver <...>, vendor <id>), dynamic rendering
    [VKR] device: <name> (Vulkan <major>.<minor>, driver <...>, vendor <id>), render pass path

To read it: `adb logcat -s SSX3 | grep VKR`.

The same two lines are written to `vkr_report.txt` in the game folder and shown
on the Options screen, under BACK: `LAST RUN` / `VULKAN 1.3 · DYNAMIC RENDERING` /
the device name, or `REFUSED · NO <extension>` when the driver is not enough. A
report from a phone therefore only needs that screen, no logcat.

To force the render pass path on a newer device, for testing, add this line to
`recomp.cfg` in the game folder (or set the variable in the environment):

    RECOMP_VK_LEGACY=1

The two paths run the same shaders, the same pipeline state and the same image
management; the only difference is how a pass is begun and how barriers are
expressed. `vkr_selftest` renders two triangles with depth through either path
and must produce byte-identical output:

    adb shell RECOMP_VK_LEGACY=1 /data/local/tmp/vkr_selftest /data/local/tmp/legacy.bmp
    adb shell /data/local/tmp/vkr_selftest /data/local/tmp/modern.bmp
    adb pull /data/local/tmp/legacy.bmp ; adb pull /data/local/tmp/modern.bmp
    cmp legacy.bmp modern.bmp

Verified so far:

- RTX 3080 Ti, Vulkan 1.4, Windows build of `vkr_selftest`: both paths render
  byte-identical frames (`cmp` clean), and the Vulkan validation layer reports
  the same set of messages on both.
- Android emulator, SwiftShader, Vulkan 1.2: the instance is now created and the
  device is probed (before this change the port could not create an instance at
  all); the driver has no `VK_EXT_extended_dynamic_state` and no
  `VK_KHR_push_descriptor`, so the port refuses it by name.
- No phone with a genuine Vulkan 1.1/1.2 driver has been tested yet. A report
  needs the two log lines above; that is what the device matrix is built from.
