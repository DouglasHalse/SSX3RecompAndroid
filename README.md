# SSX3RecompAndroid

[![Listed on PlayPorted](https://playported.com/badge.svg)](https://playported.com/ports/1080-ssx-3/)

An **Android port** of [ssx3-recomp](https://github.com/koenhendriks/SSX3-recomp), the static
recompilation of **SSX 3** (original Xbox, PAL): the game's PowerPC code is recompiled to
native ARM64 and the Xbox GPU is emulated on Vulkan. **There is no emulator in between**: it
runs on the phone itself, with on-screen controls and saves written to the device.

Upstream targets Windows and Linux and supplies almost everything here: the recompiled code,
the Vulkan renderer, the launcher, HD textures, widescreen. This fork adds the Android platform
layer and what a phone needs. The toolkit side of it lives in
[DouglasHalse/xboxrecomp](https://github.com/DouglasHalse/xboxrecomp) (branch `android-port-018`).

## Made with AI

This project is **heavily AI-assisted**. The Android work here was written by an AI agent
from goals, reports and verification by a human running the port on a real phone. Upstream's
code, the game recompilation and the renderer, is not: see
[koenhendriks/SSX3-recomp](https://github.com/koenhendriks/SSX3-recomp).

## Install on a phone

Download `ssx3-android-<version>.apk` from the [Releases](../../releases) tab and open it on the
phone (arm64, Android 10 or newer). Then:

1. Open **SSX 3**.
2. Tap **IMPORT** and pick **your own** SSX 3 disc image — `.iso` or `.xiso`,
   trimmed or full redump. No game data is included in the APK and none is downloaded: the app
   reads the image, checks it against the PAL disc this port was compiled from, and refuses
   anything else.
3. It extracts the disc into its own storage (about 2.1 GB, with a progress bar) and **Play**
   appears when that finishes.

The imported game, your saves and the settings live under
`Android/data/com.douglashalse.ssx3/files/ssx3/`, so uninstalling the app removes them;
re-importing the same image later keeps your saves.

Releases are signed with the same key every time (the one committed in
`android/ssx3-debug.keystore`), so a newer APK installs over an older one and keeps the data.

## On-screen controls

![On-screen controls during a race](docs/screenshots/33-android-touch-controls.jpg)

| Control | In SSX 3 |
|---|---|
| **L** / **R** (one large trigger each side) | R grabs; L tweaks a held grab, and shoves on the ground |
| **D-pad** | steer, and late spins/flips in the air; the diagonals work, as they do on the pad |
| **X Y B A** | the face buttons, in the Xbox 360 letter colours; the diamond is one zone, so a thumb planted between Y and B presses both, and a thumb rolled across it keeps what it covers |
| **HAND** | a hand plant, or hand spring — this is what the pad's White and Black buttons both do |
| **BACK** / **START** | back, pause |
| **sticks** | not drawn at rest: any touch on empty screen space is that half's stick, and the ring appears under your thumb. The **left stick** steers and brakes; the **right stick** does board presses |

A **real controller** works too: connect one over Bluetooth or USB and the game reads it as pad 0,
exactly like the touch pad. With *On-screen controls* on **Auto**, the default, the pad goes away the
moment the controller is used and comes back when the screen is touched; **On** keeps both on
screen, **Off** leaves only the controller.

## What this fork adds

| | |
|---|---|
| **An Android build.** | `android/` packages the port with the NDK and **no Gradle**: aapt2, javac, d8, zipalign, apksigner. arm64-v8a, minSdk 29 (Android 10), `libmain.so` + `libSDL2.so`, Vulkan through the phone's own driver. |
| **It boots on a phone.** | The guest's 4 GB are reserved at a low base, because Android hands out 39-bit user addresses and refuses the fixed mappings a desktop takes for granted; the framebuffer is presented through SDL after SDL_main owns the window and the game runs on its own thread; storage is rooted in the app's own folder, which needs no permission; everything the game prints goes to logcat. |
| **On-screen controls.** | An Xbox pad drawn over the frame — one large trigger per side, the ABXY diamond with its letter colours, a D-pad, a HAND button and BACK/START — reported as pad 0 through the same XID report a physical controller uses, so the game reads it exactly like real hardware. The face diamond and the D-pad are zones rather than four circles each, so one thumb can hold two buttons at once; the sticks have no resting ring and appear under the thumb wherever empty screen space is touched. The layout, colours and hit rules started from [LibertyRecompAndroid](https://github.com/vaduur/LibertyRecompAndroid)'s gamepad overlay (see [Inspiration](#inspiration)), including its rule that a real controller takes the pad away. That rule is now a choice of ours: **Auto** (the default) keeps the pad while the last input was a touch on the screen and takes it away as soon as a controller, a built-in key or a mouse is used, **On** keeps it there even while a controller is in use, **Off** removes it. Sticks clicks (L3/R3) are left out: SSX 3 binds nothing to them. The switch is the *On-screen controls* row, in the launcher's Settings screen and in the in-game OPTIONS screen (`RECOMP_TOUCH_PAD=auto`, `1`, `0`); `RECOMP_TOUCH_TRACE=1` logs what each touch hit. |
| **Saving, loading and deleting on POSIX.** | The toolkit's file layer resolved only absolute names. A title deletes a save by opening each file *through the save folder's handle*, so on Android every delete failed while the files stayed on disk — the Windows backend had handled it from the start. Also: directory scans restart when a pattern is supplied, free their slot on close, and match with a portable glob (`fnmatch(..., FNM_CASEFOLD)` treats `*.*` literally). |
| **Audio that keeps up.** | Throttle debt drains at a bounded rate instead of one lump after a stall, the audio thread runs at audio priority, the voice lock is taken only when a voice changes: 188 buffers/s (48 kHz), 0 underruns. |
| **Disc image import.** | `src/android/xiso.c` reads an XDVDFS image **in place** through the file picker's descriptor — no 2 GB temporary copy — finds the volume descriptor in either the trimmed (`0x10000`) or redump (`0x18300000`) layout, fingerprints `default.xbe` against the PAL disc so a different region is refused *before* extracting 2 GB, and extracts the tree. Byte-exact tests in `tests/xiso/run.sh`. |
| **Crash reports that name a caller.** | `RECOMP_NO_CRASH_HANDLER=1` hands the fault to the platform's debuggerd, whose tombstone carries a symbolized backtrace. |

## Compatibility

**Verified** on these devices with the launcher's default settings (Panel/auto
resolution, window aspect, MSAA off, anisotropic 4x, HD textures, HUD at the
edges), Snow Jam from `RECOMP_AUTONAV=race`, one minute:

| Device | GPU | Vulkan | Renderer | Race | GPU time | What was checked |
|---|---|---|---|---|---|---|
| Samsung Galaxy S24 (SM-S921B), Android 16, arm64 | Samsung Xclipse 940 (AMD RDNA 3 based) | 1.3 | dynamic rendering, generated combiner and vertex shaders | 1080p (2340x1080 in the race): 59.5 FPS average, 1% low 38.1; 480p (1040x480): 59.6 FPS, 1% low 39.6 | 7.2-7.5 ms at 1080p, 3.9-4.0 ms at 480p | Boot, menus, races, save, load, in-game delete, audio at 48 kHz, on-screen controls |
| Samsung Galaxy Tab A7 Lite (SM-T220), Android 14, arm64 | PowerVR Rogue GE8320, driver 1.386.1368 | 1.1 | render pass path, generated combiner and vertex shaders | 480p (804x480): about 2 FPS in the race (frames 300-900 ms), 13-15 FPS over the first minute including the menus | 9-20 ms | Boot, menus, Snow Jam race (Vulkan) |
| OnePlus 5 (A5000), Android 10, arm64 | Adreno 540, driver 512.415.0 | 1.1 | render pass path, generated combiner and vertex shaders | 480p (853x480, Panel auto is capped at 480p on this tier): 38-48 FPS average, 1% low 9-27, six runs | 12-19 ms | Boot, menus, Snow Jam race (Vulkan); save/load, audio and the touch pad were not separately checked |
| Android emulator, x86-64 | SwiftShader (software Vulkan) | 1.3 | software | - | - | Used to test logic and input; far too slow to play |

The OnePlus 5 is CPU-bound: the guest threads keep ~2.1 cores busy (50 ms of CPU
per 24 ms frame) and its numbers move with the phone's state — 38-47 FPS cool
and charged, 22-29 FPS measured after an hour of back-to-back runs (44-50 ms of CPU
per 21-24 ms frame). Its software
rasteriser reaches 12 FPS at the same settings. The Tab A7 Lite is CPU-bound
harder still (about 1.1 s of CPU per race frame on its Cortex-A53 cores; its
software rasteriser managed 0.5 FPS in the race).

**Expected to work** (not tested here): any arm64 device with **Vulkan 1.3** and
`VK_KHR_push_descriptor`, on Android 10 or newer —

- Snapdragon 8 Gen 1 / 2 / 3 (Adreno 730 / 740 / 750)
- Snapdragon 888 / 870 (Adreno 660 / 650)
- Exynos 2200 / 2400 (Xclipse) and Tensor G3 / G4 (Mali-G715 / G730)
- Dimensity 9200 / 9300 (Immortalis-G715 / G720)

**Older drivers take the render pass path.** Without Vulkan 1.3 dynamic rendering and
`synchronization2` the renderer draws with classic render passes instead, and then needs
only `VK_EXT_extended_dynamic_state` and `VK_KHR_push_descriptor` — both common on
Vulkan 1.1 drivers. The OnePlus 5 runs that path (Vulkan 1.1, push descriptors, baked
state). Same shaders, same game; only how a pass is opened and closed differs.
`RECOMP_VK_LEGACY=1` forces that path, and a refusal names the extension the driver
lacked.

**Every GPU family draws with the generated shaders.** A SPIR-V module is generated per
combiner state (`frag_spv.c`) and per guest vertex program (`vsh_spv.c`) by default on
all Vulkan devices; the interpreter stays as the opt-out (`RECOMP_VKR_FRAG_SPV=0`,
`RECOMP_VSH_SPV=0`). On the S24 they cut the GPU time of the 1080p race from 9.7-10.3 ms
to 6.7-7.5 ms (FPS stays at the 60 cap either way). Adreno 1xx-5xx and PowerVR shader
compilers cannot build the interpreter at all (on an Adreno 540 four stages take 37.7 s
per pipeline and eight never finish; a PowerVR GE8320 never returned from one) while the
generated straight-line modules compile in milliseconds there — measured on an Adreno
540, a PowerVR GE8320 and an Xclipse 940; Mali has not run the generated shaders yet.

Mali parts that lack BC (DXT) texture compression are expected to run: the renderer asks
the driver and decodes those textures in software when it cannot, so expect slower frames rather
than a refusal.

**Not expected to work:**

- **Vulkan 1.1 without `VK_KHR_push_descriptor` or `VK_EXT_extended_dynamic_state`**
  (some older Mali drivers): the renderer refuses, and says which one is missing.
- **32-bit-only devices**: the APK ships `arm64-v8a` only.
- **Windows and Linux**: nothing here improves on upstream — use
  [koenhendriks/SSX3-recomp](https://github.com/koenhendriks/SSX3-recomp) for those.

**You need:** Android 10 (API 29) or newer, arm64-v8a, about 2.5 GB free for the game data,
and your own rip of the **PAL** disc. A USA or Japanese disc is refused: the recompiled code is
the PAL build, and the two are different code at the same addresses.

On Android 10 the app's own folder works as it does elsewhere, but `/sdcard/Download/ssx3`
does not: with `targetSdk 34` scoped storage applies, so import the disc through the file
picker rather than from Download, and edit `ssx3.cfg` in the app's folder.

## Inspiration

The shape of this port follows
[**LibertyRecompAndroid**](https://github.com/vaduur/LibertyRecompAndroid), the Android port of
GTA IV's static recompilation. It is the clearest demonstration that a recompiled Xbox title can
run on a phone with no emulator in between, and three of its decisions are the ones taken here:

- a **launcher that imports the game image**, instead of expecting the data to be pushed onto
  the device from a PC first;
- an **on-screen touch pad** laid out the same way — analog stick and D-pad on the left, face
  buttons and the shoulder cluster on the right, BACK and START centred at the top;
- writing down **what was measured on which device**, so that a "works on my phone" claim
  carries its GPU with it.

Their [`docs/android/PORTING.md`](https://github.com/vaduur/LibertyRecompAndroid/blob/main/docs/android/PORTING.md)
is the best write-up of the platform work in general (installer, file picker, Vulkan driver
choice, per-thread tuning) and is worth reading even though SSX 3 runs on a different runtime.
Its Android layer lives in [DouglasHalse/xboxrecomp](https://github.com/DouglasHalse/xboxrecomp),
not in a ReXGlue fork.

## Upstream: the Windows and Linux port

The rest of this README is upstream's. It describes the Windows and Linux port this fork is
built on, including the parts that already work on Android unchanged.

| Platform | Status |
|---|---|
| **Windows** (x86-64) | Fully supported: the release download, the launcher, everything below. |
| **Linux** (x86-64) | Boots to a race at 60 FPS on the Vulkan renderer, with its own launcher. Build it yourself (see [Build](#build)). |
| **Linux on Apple Silicon Macs** (arm64, [Asahi Linux](https://asahilinux.org)) | Boots through the intro to the menus. Gameplay not checked yet. |
| **macOS** (Apple silicon, native) | Boots, menus, launcher and races at 60 FPS (Vulkan on MoltenVK). Build it yourself (`macos/`, from a Mac with Docker); see [docs/MACOS.md](docs/MACOS.md). |

![Snow Jam in 32:9 at 5120x1440](docs/screenshots/33-widescreen-32x9-snow-jam.png)
<sub>Snow Jam on a 5120x1440 (32:9) monitor: the game's camera is widened, so nothing is stretched, and the HUD keeps its shape.</sub>

No game data or game code is in this repository. You need your own rip of the
disc (`default.xbe` + `data/`); everything derived from it is regenerated by
the scripts below.

<img src="docs/screenshots/44-launcher.png" width="420" alt="The launcher: game folder, display options, controllers">

1. Download **SSX3-recomp.zip** from the [latest release](https://github.com/koenhendriks/SSX3-recomp/releases/latest) and unzip it anywhere.
2. Run **`launcher.exe`**, press **Browse** and pick the folder with your
   `default.xbe` and `data\` (SSX 3, PAL). The launcher checks it.
3. Pick your settings and press **Play**.

<img src="docs/screenshots/51-launcher.png" width="760" alt="The launcher: game folder, display (resolution, aspect ratio, frame pacing, frame rate), graphics, audio, game and log options, controllers">

<sub>The launcher. Settings are kept in `launcher.ini`; with "Check for updates" on it tells you when a newer release is out. **Frame rate** (here 144) draws extra frames between the game's own 60 -- see [Frame rates above 60](#features).</sub>

### With RecompLauncher

The release carries a [`recomplauncher.json`](recomplauncher.json), so
[RecompLauncher](https://recomplauncher.com/game/ssx3-recomp) can install and
update the game, set it up from your copy and back up your saves. Install
SSX3-recomp there, pick the folder with your `default.xbe` and `data\` (SSX 3,
PAL) in its Easy Setup, and press Play: it starts `ssx3_recomp.exe` directly,
with the settings from the game's page (the same ones as `launcher.exe`, passed
as `RECOMP_<NAME>=<value>` arguments). F1 in game still changes them while you
play.

Under RecompLauncher everything the game writes goes in the install's
`recompdata\` folder: saves in `recompdata\saves\UDATA`, the emulated hard
disk in `recompdata\system`, logs in `recompdata\logs` (the Saves and Logs
buttons open them). Saves from `launcher.exe` (`%LOCALAPPDATA%\xboxrecomp\UDATA`,
or `game\UDATA` from older versions) are not moved: copy the `UDATA` folder
into the Saves folder once. Controls (`keys.ini`, set in `launcher.exe`'s
Controls window) and asset mods (`mods\`, Open Mods Folder) are read from the
install folder. With RecompLauncher's Skip Easy Setup, pick `launcher.exe` as
the game executable. `launcher.exe` makes no update check when RecompLauncher
starts it.

## What works

- **The whole game.** Boot, menus, every Race and Freestyle event on all
  three peaks, Conquer the Mountain (free-roam, transport), and
  2-player split-screen with two controllers.
- **Saving and loading.** Saves go to a hard-disk save in `game\UDATA`,
  and local time zones are respected.
- **60 FPS.** The game's vertex programs and pixel combiners run on the GPU.
  A 2-hour automated soak test passed with no crash, and 48 of 48 parallel
  boots reached a race.
- **Accurate visuals**, checked frame by frame against the
  [xemu](https://xemu.app) emulator: lighting, colours, snow spray,
  board trails and the display gamma ramp.
- **Audio** through the emulated Xbox sound chip, in stereo or 5.1, plus
  rumble on an XInput controller.
- **Keyboard and controller**, fully remappable: in the launcher's
  Controls window any key and any controller button, trigger or stick
  direction can drive any Xbox control (saved as `keys.ini`).

## What's new

| | |
|---|---|
| **HD textures.** Bl4ckH4nd's HD texture pack for the PS2 version ([gbatemp](https://gbatemp.net/threads/my-ps2-packs.621422/)) is included: the renderer swaps each matched texture for its HD version, mipmaps included. Left: the original; right: HD. | ![HD textures](docs/screenshots/45-hd-textures.png) |
| **True widescreen.** The game's camera projection (D3DX `PerspectiveFovLH`) is widened to your monitor's aspect, so you see more of the mountain instead of a stretched picture. The HUD keeps its 4:3 proportions, and menus are pillarboxed. | ![16:9](docs/screenshots/34-widescreen-16x9-snow-jam.png) |
| **Native resolution.** The Vulkan renderer draws at your monitor's height (5120x1440 above, 1920x1080 here) and hands the full image to the window. The game itself still sees 640x480. | ![1080p](docs/screenshots/38-character-select-1080p.png) |
| **Lighting matches the hardware.** Riders were washed out because vertex colours were not clamped the way the Xbox GPU clamps them. Left: xemu; right: this project. | ![lighting](docs/screenshots/39-lighting-vs-xemu.png) |
| **Every peak.** All Peak 2 and 3 races (Ruthless Ridge, Intimidator, Ruthless, Gravitude, The Throne) and the Freestyle events on every peak load and run. | ![peaks](docs/screenshots/40-peaks-2-3-races.png) |
| **Freestyle**: halfpipe, slopestyle, big air and the night event with fireworks. | ![freestyle](docs/screenshots/41-freestyle-all-peaks.png) |
| **Trails and snow spray.** The game draws board trails as lines and snow spray as point sprites. The GPU renderer now draws both, following xemu's rules. | ![trails](docs/screenshots/42-intimidator-board-trails.png) |
| **2-player split-screen** (Multi Play) works when two controllers are plugged in at start. | ![split](docs/screenshots/43-split-screen.png) |
| **Conquer the Mountain** free-roam and stations, in widescreen. | ![ctm](docs/screenshots/36-widescreen-conquer-the-mountain.png) |
| **Race briefing**: the 3D scene fills the screen and the panel stays centred. | ![briefing](docs/screenshots/35-widescreen-briefing.png) |
| **Menus** keep their 4:3 artwork, pillarboxed. | ![menu](docs/screenshots/37-menu-pillarboxed.png) |

| | | |
|---|---|---|
| ![briefing](docs/screenshots/35-widescreen-briefing.png) | ![menu](docs/screenshots/37-menu-pillarboxed.png) | ![character select](docs/screenshots/38-character-select-1080p.png) |
| the race briefing fills the screen | menus keep their 4:3 artwork | character select at 1080p |

**Frame rates above 60** (launcher "Frame rate": 120, 144, 165, 240 or
Unlimited; also in the F1 menu, from the next start). The game itself keeps running at 60 updates a second -- its
physics, timing and speed are untouched -- and the renderer draws extra
images between the game's frames, each frame's draws blended with the
previous frame's (riders, camera and world move smoothly; the HUD and
menus stay crisp; camera cuts are not blended). It costs one game frame
(16.7 ms) of extra latency and CPU time per image (~2.7 ms on a Ryzen 9
3900X, so 240 reaches ~220 there); 144/165 Hz displays get each image on a
refresh. Needs a resolution above 480p; motion blur is off with it.

Also in the launcher: **5.1 surround** (the game mixes front, centre and
rear speakers), **motion blur** (camera and speed streaks, riders kept
sharp), a **modern race camera** (smoother follow, wider view with speed,
landing shake), a **CRT TV shader**, an FPS counter, **fast boot** (the
title and hard-disk check waits run 4x faster) and skipping the intro
movies.

**When something looks wrong.** Every session writes a readable log
(settings, menus, events with results and frame rate, saves, warnings, how
it ended). Press **F12** (or click both thumbsticks) the moment you see a
problem: the log gets a marked line with the game's state and a screenshot
is saved next to it. **F4 / F5 / F6** switch HD textures, draw distance and
rider shadows while playing, to see which one a glitch comes from. **F8**
lets player 1 ride a course on autopilot (with **F7**, the game's boost
cheat, a race takes about 2½ minutes), to check whole courses without playing them. Details
under [Play](#play) and in [docs/LOGGING.md](docs/LOGGING.md).

Other things in the repository:

- **Native Windows build.** No WSL is needed: `setup.ps1`, `regen.ps1`
  and `build.bat`, verified from a fresh clone.
- **Linux on x86-64.** Device registers are trapped and decoded on x86-64
  as well as arm64, and the launcher has an SDL2 version.
- **Test tooling.**
  - The game can drive its own menus (`RECOMP_AUTONAV`), getting from boot
    to a race in about 27 s.
  - Every scripted run gets its own save (with everything unlocked) and its
    own emulated hard disk.
- **xemu as a reference.** `tools\xemu.ps1` and the `xemu` agent skill boot
  xemu with the ISO, press buttons, capture frames, restore snapshots
  (character select, race start, ...) in a second and read the game's frame
  counter.

## Play

On Windows, start **`launcher.exe`** (from the release, or `build\launcher.exe`
after building): browse to the folder of your SSX 3 rip (it checks that
`default.xbe` is the build it was made from), pick the display (including the frame rate: 60, or 120 / 144 / 165 / 240 /
unlimited with frames drawn between the game's), graphics, audio, game and
log options, see which controllers are connected, and press Play. The
choices are kept in `launcher.ini`; **Reset to defaults** puts them back.
`tools\package.ps1` builds the release folder and zip (`launcher.exe`,
`ssx3_recomp.exe`, the HD textures and a player README; no game files).

On Android the launcher is drawn like the game's own front end: an icefield,
then one wide **PLAY** tile (which becomes **IMPORT** until your disc is in) and
two smaller ones — options, and the logs and build report. Import, the update
check and the storage behaviour are unchanged; only the screen is.

**Options** is a section rail (Display, Graphics, Game, Controls, Advanced) with every
value on screen: a switch for on/off, segments for a short list, a slider for a
long one. Aspect (fill or 4:3), modern camera, frame rate (60 / 30), FPS counter,
render resolution, dynamic resolution, anti-aliasing, anisotropic filtering, draw
distance, shadows, HD textures, HUD edges, CRT filter, motion blur, skip intro and
fast boot, debug menu, money cheat, on-screen controls, log level, renderer and GPU
driver, written to `recomp.cfg` next to `game/` as they change. See
[`docs/android/SETTINGS.md`](docs/android/SETTINGS.md).

![The Android launcher](docs/screenshots/54-launcher-android-home.png)

From a console, `tools\play.bat` does the same with the defaults, which
follow your monitor.

On Linux, start **`build-linux/launcher`**. It has the same settings and
`launcher.ini`, except Fullscreen, the FPS counter and 5.1 audio, which the
Linux build doesn't have yet. `tools/play.sh` starts the game directly with
the defaults.

The launcher's choices are these environment variables (each can also be
passed as an argument, `ssx3_recomp.exe RECOMP_MSAA=8`):

| Setting | Default | |
|---|---|---|
| `RECOMP_WIDESCREEN` | `auto` | `auto` = the window's shape (your monitor's at start, then follows resizes); `16:9`, `21:9`, any `W:H`; `0` = original 4:3 |
| `RECOMP_RES` | monitor height | internal resolution as a height (`1080`, `1440`, `2160`) or `480` for the original |
| `RECOMP_SKIP_INTRO` | `1` | `0` plays the EA/THX/intro movies |
| `RECOMP_GPU` | Vulkan | `sw` = the software rasteriser (reference/fallback) |
| `RECOMP_PRESENT_FILTER` | linear | `point` for sharp pixels |
| `RECOMP_FULLSCREEN` | `0` | `1` = start in fullscreen (F11 toggles); Windows |
| `RECOMP_CRT` | `0` | `1` = CRT TV shader (needs a resolution above 480); tune with `RECOMP_CRT_PARAMS` |
| `RECOMP_DEBUG_MENU` | `0` | `1` = EA's quick-start menu (Start on the title screen) |
| `RECOMP_BOOST_CHEAT` | `0` | `1` = the game's boost cheat for player 1 in every event (F7 toggles) |
| `RECOMP_AUTOPILOT` | `0` | `1` = player 1 rides the course's AI line on its own (F8 toggles) |
| `RECOMP_MONEY_CHEAT` | `0` | `1` = for testing: each Home key press gives player 1's rider 200,000 cash (spendable cash only; the career total earned is left alone) |
| `RECOMP_GAME_DIR` | `game` | the folder with `default.xbe` and `data\` |
| `RECOMP_ANISO` | `16` | anisotropic filtering (`0` = trilinear); the game's textures also get mip chains (`RECOMP_TEX_MIPS=0` turns those off) |
| `RECOMP_DRAW_DIST` | `1.5` | view distance in races, times the original (`1` = original, up to `2`) |
| `RECOMP_HUD_EDGES` | `1` | widescreen: the race HUD at the screen edges instead of the 4:3 middle (`0` = middle); `RECOMP_HUD_MARGIN` insets it (% of the way) |
| `RECOMP_SHADOW_RES` | `4` | rider shadow maps drawn on the GPU at this times 128x128 (`1`, `4`, `8`; `0` = the old software path) |
| `RECOMP_FAST_BOOT` | `4` | the title's intro wait and the "Checking hard disk" screen run this many times faster (`0` = off); boot to the main menu ~4.6 s instead of ~12.7 s |
| `RECOMP_AUDIO_CHANNELS` | `2` | `6` = 5.1 surround output (the game mixes front, centre and rear speakers; Windows); stereo uses a proper downmix |
| `RECOMP_MSAA` | `4` | anti-aliasing: `0` off, `2`, `4`, `8` samples (as far as the GPU goes); cut-out edges (trees, fences) are smoothed too |
| `RECOMP_HDTEX` | `hd-textures` | the HD texture pack (Bl4ckH4nd's, see below) and its `ssx3_map.txt`; `0` = off |
| `RECOMP_HDTEX_PRELOAD` | `1` | the HD pack is read into memory in the background at start (~170 MB), so a texture seen for the first time does not wait for the disk; `0` = read each file at first use |
| `RECOMP_FPS30` | `0` | `1` = keep the game's own 30 FPS stretches (split screen, Metro-City's tunnel); by default they render at 60 |
| `RECOMP_FPS_CAP` | `60` | `30` = render every second update (in-game 30 FPS; the logic still runs at 60, so game speed is unchanged); use with `RECOMP_FPS=60`. Android: the *Frame rate* option; Windows: pass it as an argument (`ssx3_recomp.exe RECOMP_FPS_CAP=30`) |
| `RECOMP_FPS_OVERLAY` | `0` | `1` = start with the FPS counter on (F3 toggles it): game FPS, frames shown, slowest frame; Windows |
| `RECOMP_FPS` | `60` | frame rate: `120`, `144`, `165`, `240`, `0` = unlimited -- images rendered between the game's 60 frames (the game's speed is unchanged; one frame of extra latency; needs a resolution above 480; turns motion blur off); see docs/HIGH-FPS.md. Windows |
| `RECOMP_MBLUR` | off | motion blur strength (the launcher uses `0.5`): camera blur and speed streaks, riders kept sharp |
| `RECOMP_CAM` | `0` | `1` = the modern race camera (smoother follow, look-ahead, wider view with speed, landing shake) |
| `RECOMP_LOG_LEVEL` | `info` | `trace`, `debug`, `info`, `warn`, `error`, `critical`: how much the session log keeps (the launcher's "Log level") |
| `RECOMP_PERF_SLOW_FPS` | `50` | a stretch of seconds below this FPS is logged with when and where it happened |
| `RECOMP_INK` | `0` | `1` = the Ink & Color look: richer colours and black ink outlines on the 3D world (the HUD and menus keep their look); in the Linux launcher, not yet the Windows one |
| `RECOMP_INK_COLOR` | `100` | Ink & Color: how much richer the colours get, `0`..`100` |
| `RECOMP_INK_SHARPEN` | `100` | Ink & Color: contrast-adaptive sharpening, `0`..`100` |
| `RECOMP_INK_LINES` | `100` | Ink & Color: outline strength, `0`..`100` (far lines are lighter) |
| `RECOMP_PRESENT_TIMING` | `auto` | frame pacing: `auto` shows the 60 frames evenly -- locked to the display on 60/120/240 Hz, exactly 1/60 s apart under G-Sync/FreeSync; on 144/165 Hz without VRR it cannot be even and the log and F3 overlay say so. `legacy` = show each frame as soon as it is ready. Windows |
| `RECOMP_VBLANK_SYNC` | `display` | the emulated vblank follows the display's refreshes where it can (`free` = its own 60.000 Hz) |


**Keyboard.** The game window must have focus. Remap keys and controller
inputs in the launcher (**Controls...**: click a box, press the key or the
controller button / trigger / stick direction to use; any input works for
any control, sticks included). It writes `keys.ini` next to the game, which
can also be edited by hand (`keys.example.ini` lists the names).

<img src="docs/screenshots/53-launcher-controls.png" width="700" alt="The launcher's Controls window: every Xbox control with its keyboard key and controller input, each a box to click and rebind">

| Key | Pad | Key | Pad |
|---|---|---|---|
| Enter | Start | Backspace | Back |
| Z X A S | A B X Y | Q E | White / Black |
| 1 3 | Left / right trigger | Arrows | D-pad |
| Numpad 8/4/2/6 | Left stick | I J K L | Right stick |
| F11 / Alt+Enter | Fullscreen | F3 | FPS counter |
| F12 | Mark a problem in the log | F4 | HD textures on/off |
| F5 | Draw distance Normal / Far / Maximum | F6 | Rider shadows on/off |
| F7 | Boost cheat on/off | F8 | Autopilot on/off |
| F1 | Settings menu | Back + Start | Settings menu (controller) |

**Settings menu (F1, or Back + Start on a controller).** The launcher's
settings that can change while playing, on an overlay over the game:
resolution, anti-aliasing, texture filtering, draw distance, rider shadows,
HD textures, motion blur, CRT filter, modern camera, HUD at the screen
edges, FPS counter, fullscreen, log detail, boost cheat and autopilot. Up /
Down picks a line, Left / Right (or Enter / A) changes it, Esc / B or F1
closes it; opening it during a race pauses the game. Shadow quality, frame
rate and audio output are listed too but take effect from the next start. **Save as
launcher defaults** writes the choices to `launcher.ini`, so the launcher
starts with them next time. Windows only for now.

<img src="docs/screenshots/54-settings-menu-16x9.jpg" width="760" alt="The in-game settings menu over a paused race, Frame rate 144 selected">

F4-F6 change the setting until the game is closed, show it on screen and
write it to the log. F12 and F4-F8 also work on Linux (without the
on-screen message); F3 and F11 are Windows only.

**Boost cheat and autopilot (for testing whole courses).** F7 turns on the
game's own boost cheat for player 1: a full meter that never drains, and
while boost (X) is held the rider speeds up to boost top speed and keeps a
straight line in the direction the board points. It does not steer. The
cheat is in the original game: on the ground, press boost 5 times then jump,
boost then jump, jump, boost 4 times then jump, boost then jump, jump, boost
3 times then jump, boost then jump, jump. Jump and handplant together turn it
off. F8 turns on an autopilot for player 1 that rides the line the computer
riders follow, holding boost on the straights; with F7 as well a race takes
about 2½ minutes on its own (Snow Jam and Metro City finished in tests). It
stops at the finish line and gives the controller back in menus. Both stay
on through every event until pressed again (`RECOMP_BOOST_CHEAT=1` /
`RECOMP_AUTOPILOT=1` start with them on).

**Controller.** An Xbox/XInput controller works without setup, rumble
included; two controllers enable Multi Play.

**Logs.** Each run's log is kept in `logs\` (the last 20; `logs\latest.txt`
names the newest). At the default level it reads as the session's story --
settings, menus, events with results and frame rate, saves, money spent,
warnings, how it ended; the launcher's "Log level" (or
`RECOMP_LOG_LEVEL=trace|debug|info|warn|error|critical`) turns detail up or
down. F12, or both thumbsticks clicked, writes a marked line plus a
snapshot (`mark_<time>.bmp`). A crash also leaves a minidump there
(`crash_<time>.dmp`, open it in Visual Studio next to
`build\ssx3_recomp.pdb`). Details: [docs/LOGGING.md](docs/LOGGING.md).

On Linux, any controller SDL recognises works: wired over USB, or over
Bluetooth. The Xbox Wireless Adapter needs the
[xone](https://github.com/dlundqvist/xone) driver (Arch:
`yay -S xone-dkms xone-dongle-firmware`). Started from the launcher without
a terminal, the log goes to `logs/` beside the game folder.

## Build

**Windows** (no WSL). You need Visual Studio 2022 with the C++ workload,
the Vulkan SDK (`winget install KhronosGroup.VulkanSDK`), git and
Python 3.9+.

```powershell
git clone https://github.com/koenhendriks/SSX3-recomp.git ssx3-recomp; cd ssx3-recomp
# put your rip in game\ : game\default.xbe and game\data\
powershell -ExecutionPolicy Bypass -File scripts\setup.ps1   # toolkit submodule, Python venv
powershell -ExecutionPolicy Bypass -File scripts\regen.ps1   # analysis, decomp\ split, src\recomp\gen\ C lift (~7 min)
tools\build.bat                                              # MSVC + Ninja, ~2 min on 32 threads
tools\play.bat
```

**From WSL**, which is how the project is developed. The build itself is the
same MSVC build on the Windows side:

```bash
scripts/setup.sh                 # toolkit submodule and Python venv
scripts/regen.sh                 # needs the rip in ../SSX3/
scripts/sync-windows.sh --game   # copy to C:\Code\Xbox for the MSVC build
cmd.exe /c 'C:\Code\Xbox\ssx3-recomp\tools\build.bat'
```

**Linux** (x86-64, or arm64 on Asahi). `scripts/linux-setup.sh <your rip folder or .iso>` does the
steps below in one go and says which packages are missing. By hand: you need GCC or Clang, CMake,
Ninja, SDL2, SDL2_ttf, fontconfig, the Vulkan headers, glslc, git and
Python 3.9+ (Arch: `sdl2 sdl2_ttf fontconfig vulkan-headers shaderc cmake
ninja`; Fedora: see [docs/LINUX.md](docs/LINUX.md)).

```bash
git clone https://github.com/koenhendriks/SSX3-recomp.git ssx3-recomp && cd ssx3-recomp
# put your rip in game/ : game/default.xbe and game/data/
scripts/setup.sh                 # toolkit submodule + Python venv
XBE=game/default.xbe scripts/regen.sh
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build-linux
build-linux/launcher
```

[docs/LINUX.md](docs/LINUX.md) has the details: what the port does,
its status per platform and what is not ported yet.

The toolkit is a submodule at `third_party/xboxrecomp` (branch `android-port-018`,
base v0.18.0): the commit this repo records is the commit the build uses, and the
Android fixes are its own commits rather than a patch.

### Cutting a release

`scripts/release.sh 0.1.0` builds the APK from the tree you are in, tags `android-v0.1.0` and
publishes the APK to GitHub Releases. The release body is generated from git: what changed in
this repository and in the toolkit since the previous tag, then the install steps and the build
stamp. It refuses a dirty tree, an existing
tag, or a missing `src/recomp/gen`: the recompiled game code is not in git, so a release is
built where the disc rip and the regen output are; GitHub Actions cannot build it
(`--dry-run` builds and prints what would be published, without touching GitHub).

The APK carries its version in the manifest (`versionName`, and `versionCode` from the commit
count so it always increases), in a generated `BuildInfo` class the launcher prints, and in the
release notes.

## Testing

Scripted runs are silent, ignore a real controller, render at 640x480 in
4:3, and each gets its own copy of a save fixture, so your saves are never
touched and the PC stays usable while they run. The fixture is
`work\saves\unlocked\` (not in git): copy your `game\UDATA` there,
ideally from a save with every peak unlocked; without it runs start with
no save. Run these from the repo root on Windows:

| Command | What it does |
|---|---|
| `tools\race_test.ps1 -Runs 1 -RaceSec 20 -Snap x.png [-Rider N -Peak N -Mode N -Event N]` | boot to a race, ride, screenshot |
| `tools\race_par.ps1 -Instances 8 -Runs 3` | parallel boot-to-race batches (24 runs in ~3 min) |
| `tools\cycle_test.ps1 -Cycles 12` | race, pause, quit to the title, again (leak/soak) |
| `tools\menu_test.ps1 -Steps "y,wait,down,a"` | menu presses with a screenshot per step (`p2-a` for player 2) |
| `tools\burst.ps1 -From 15 -To 40 -Every 2` | screenshot burst during a race |
| `tools\bench.ps1 -Seconds 60 -Peak N -Event N` | frame-time benchmark (`logs\bench_*.json`) |
| `tools\xemu.ps1 start -Snapshot race_go -Paused` / `cap` / `press` | reference frames from xemu |
| `tools\allpeak.ps1 [-Pilot ai\|autopilot]` | the end-to-end test: Conquer the Mountain's **All Peak Race**, Peak 3's summit to the bottom of Peak 1 (25:00 to beat), ridden by the AI pilot (default) or the autopilot; needs the `work\saves\allpeak` fixture (below). The AI pilot finishes it in about 22 of the 25 minutes, ridden at a far-behind computer rider's catch-up speed |

Scripted windows open on the second monitor when there is one, without
taking the focus (behind your other windows otherwise).

**Races ridden by the game's own AI.** `RECOMP_AI_PILOT=1` lets the
computer-rider AI ride player 1: its line, tuck, boost, jumps and tricks,
exactly as a computer rider rides (docs/AI-RIDER.md). With autonav:

```
RECOMP_AUTONAV=race,peak=0,mode=0,event=0
RECOMP_AI_PILOT=1
```

It finishes Snow Jam 2nd-3rd of 6 in about 3:17, wins the Peak 1 and 2
peak runs and places in freestyle; the session log ends each event with
`[AIPILOT] event done` lines comparing player 1 with every computer rider
(jumps, tricks, boost, crashes). `RECOMP_AI_TRACE=1` logs every rider's
input record. The autopilot below is the older, simpler alternative.

**Test races at full pace.** Races are ridden by the autopilot
(`RECOMP_AUTOPILOT=1`, F8): player 1 steers along the line the computer
riders follow. It does no tricks, so the boost meter stays empty unless the
race's own **Unlimited boost** rule is on; autonav sets the My Rules
modifiers before the race with `rules=` (rows: Continue, Super AI, AI
Headstart, Start with full boost, Unlimited boost, ...; the cursor skips
greyed rows):

```
RECOMP_AUTONAV=race,peak=0,mode=0,event=0,rules=down+down+down+down+right+up+up+up
RECOMP_AUTOPILOT=1
```

Snow Jam then finishes in about 3 minutes at 80-100 km/h. Add `down+right`
first for Super AI as well (faster, closer computer riders). The peak runs
are the last Race event of each peak: `peak=2,event=1` The Throne,
`peak=1,event=2` Ruthless, `peak=0,event=2` Happiness. Avoid the F7 boost
cheat for test rides: its top-speed straight line pins the rider into the
terrain on The Throne.

**The All Peak Race fixture.** Conquer the Mountain progress belongs to the
rider, and the race unlocks once that rider has Peak 3's races done. Copy a
`game\UDATA` with such a rider to `work\saves\allpeak\UDATA` and run
`tools\allpeak.ps1 -Rider N` (N = right presses from Zoe on Select
Character: Zoe, Moby, Psymon, Griff, Viggo, Elise, Nate, Mac, Allegra,
Kaori; default 5, Elise).

## Known issues

- **Effects DSP.** The game's audio effects processor (reverb etc.) is a
  stub, so there is no reverb. The level meter shows sound in races, menus
  and the intro movies.
- **Peaks 2 and 3** are locked on a fresh save, as in the original game.
  Unlock them in game or with the cheat.
- **Untested.** Audio hasn't been checked by ear in every mode.

## Screenshots of the journey

| | | |
|---|---|---|
| ![](docs/screenshots/01-black-window-no-draws.png) | ![](docs/screenshots/05-intro-movie.png) | ![](docs/screenshots/12-gameplay-race.png) |
| first boot: a black window | the intro movie plays | first race (software renderer, ~5 FPS) |
| ![](docs/screenshots/21-race-async-11fps.png) | ![](docs/screenshots/27-vulkan-race-57fps.png) | ![](docs/screenshots/29-metro-city-60fps.png) |
| asynchronous GPU executor, 11 FPS | Vulkan renderer, 57 FPS | Metro-City at 60 FPS |
| ![](docs/screenshots/17-title-screen.png) | ![](docs/screenshots/30-equip-gear.png) | ![](docs/screenshots/31-load-game.png) |
| title screen | Equip Gear | loading a hard-disk save |

## Legal

This is an unofficial fan project, not affiliated with or endorsed by
Electronic Arts or Microsoft. SSX and SSX 3 are trademarks of Electronic
Arts. The repository holds only original code, tooling and notes: no game
code or data. The build is generated from a copy of the game you own, and
the screenshots show this project running. The one set of assets is
`hd-textures/`: Bl4ckH4nd's HD texture pack, included with EA's approval.

## License

GPL-2.0-or-later (see [LICENSE](LICENSE)), copyright Koen Hendriks and
Corné Dorrestijn. One exception: `third_party/xboxrecomp` is the
[xboxrecomp](https://github.com/sp00nznet/xboxrecomp) toolkit under its own
licenses (MIT, and LGPL-2.1 for its APU files), so the fixes can go upstream.
The DDS files in `hd-textures/` are
not covered by the GPL: they are Bl4ckH4nd's work (see Credits).

## Credits

- **HD textures**: [Bl4ckH4nd](https://gbatemp.net/threads/my-ps2-packs.621422/),
  the SSX 3 HD texture pack made for the PS2 version (PCSX2), in
  `hd-textures/`. `tools/hdtex_match.py` pairs its files with the Xbox
  game's textures (`hd-textures/ssx3_map.txt`).

## More

- [docs/ROADMAP.md](docs/ROADMAP.md): the plan and tracker (phases, gates,
  progress log).
- [CLAUDE.md](CLAUDE.md): the bring-up history, every fix, the debugging
  workflow and the open investigations.
- [docs/VULKAN.html](docs/VULKAN.html) and [docs/LINUX.md](docs/LINUX.md):
  the Vulkan renderer and the Linux port, by Corné Dorrestijn.
