# Options, in the game

Every setting is a screen inside the game: while playing, the **OPTIONS** button
at the top of the screen opens it (F10, or a pad's Back, on a desktop). The same
knobs live in the launcher's Options panel, which writes `recomp.cfg`; this
screen writes `ssx3.cfg` inside the game, and that file wins over it.

![The OPTIONS button while playing](menu-android-closed.png)
![The options screen on a phone](menu-android.png)

The screen writes `ssx3.cfg` next to `game/`, and the game reads it before it
reads anything else:

| App | File |
| --- | --- |
| `com.douglashalse.ssx3` (port) | `/sdcard/Android/data/com.douglashalse.ssx3/files/ssx3/ssx3.cfg` |
| `com.douglashalse.ssx3.bundled` | `/sdcard/Android/data/com.douglashalse.ssx3.bundled/files/ssx3/ssx3.cfg` |

A line there beats the launcher and the environment, so what the screen says is
what the game does. Only the rows actually changed in game are written, so a
value nobody touched still follows the platform default (or an `adb shell`
one-off).

## Rows

| Row | Values | Variable |
| --- | --- | --- |
| Resolution | Auto / 480p / 720p / 1080p / 1440p / 2160p | `RECOMP_RES` |
| Dynamic resolution | Off / On | `RECOMP_DYN_RES` |
| Screen aspect | Auto / 16:9 / 21:9 / 32:9 / 4:3 | `RECOMP_WIDESCREEN` |
| Antialiasing | Off / 2x / 4x / 8x | `RECOMP_MSAA` |
| Anisotropic filtering | Off / 4x / 8x / 16x | `RECOMP_ANISO` |
| Draw distance | Original / Far / Maximum | `RECOMP_DRAW_DIST` |
| Shadow quality | 128 / 512 / 1024 | `RECOMP_SHADOW_RES` |
| Textures | Original / HD pack | `RECOMP_HDTEX` |
| CRT filter | Off / On | `RECOMP_CRT` |
| Motion blur | Off / On | `RECOMP_MBLUR` |
| HUD at screen edges | Off / On | `RECOMP_HUD_EDGES` |
| Frame rate | 60 / 30 | `RECOMP_FPS_CAP` |
| Frame counter | Off / On | `RECOMP_FPS_OVERLAY` |
| On-screen controls | Auto / On / Off | `RECOMP_TOUCH_PAD` |
| Audio | Stereo / 5.1 | `RECOMP_AUDIO_CHANNELS` |
| Skip intro | Off / On | `RECOMP_SKIP_INTRO` |
| Fast loading | Off / On | `RECOMP_FAST_BOOT` |
| Debug menu | Off / On | `RECOMP_DEBUG_MENU` |
| Money cheat | Off / On | `RECOMP_MONEY_CHEAT` |
| Log detail | Errors … Everything | `RECOMP_LOG_LEVEL` |
| GPU driver | System / Turnip | `RECOMP_VK_DRIVER` |

The launcher's own Settings screen still writes `recomp.cfg`, and its
*Render resolution* row now offers the same choice as three values: the
panel's short side, 720p, or the original 480. The launcher also writes
`RECOMP_VK_HOOK_DIR`, `RECOMP_VK_DRIVER_DIR` and `RECOMP_VK_DRIVER_LIB` when
Turnip is chosen. *Turnip* is Mesa's Vulkan driver for Adreno 6xx–8xx on
Android 11 or newer (see `docs/android/GPU-DRIVER.md`) and takes effect on the
next start; the row is in the launcher's Settings screen only.

Each row writes the variable in its own grammar: `RECOMP_HDTEX` takes a
directory name (`hd-textures`, or `0` for off), `RECOMP_MBLUR` a strength
(`0.5`), `RECOMP_FAST_BOOT` the multiplier the front end's fixed pauses run at
(`4`).

## What applies when

Draw distance, HUD placement, the frame counter and the on-screen controls take
effect as the value changes: their readers look at the variable again on the next
frame. *Auto* hides the pad while the controller is the thing being used, and the
next touch on the screen brings it back; *On* keeps it there beside a controller.

The rest are read while the renderer or the title starts, so changing one marks
the row with a small square and shows *restart needed* under the list. They take
effect the next time the game starts.

## Render height

The resolution row is offered like on a desktop; *Auto* is the display's short
side, taken from `WindowManager.getMaximumWindowMetrics()` (the activity's own
metrics exclude the system bars and render smaller for no reason).

The launcher's **Render resolution** row defaults to *Panel* (that same short
side), and the renderer caps the automatic choice by GPU tier on first start:
720p on tier 1 (Adreno 6xx, Mali) and 480p on tier 0. Choosing 720p or 480p
explicitly, or setting the resolution in the in-game options screen, is used
as chosen; tier 2 GPUs (Adreno 7xx/8xx, Xclipse) render at the panel height.
The log line is `[VKR] render height <panel>p capped to <cap>p (GPU tier N; ...)`.

## Older files

`recomp.cfg`, written by the launcher's old Settings screen, is still read
first, and anything in `ssx3.cfg` overrides it. Delete either file to get the
defaults back.
