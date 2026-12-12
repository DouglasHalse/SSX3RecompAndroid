SSX 3 -- static recompilation for Windows
=========================================

1. Unzip this folder anywhere (keep launcher.exe next to ssx3_recomp.exe).

2. You need your own copy of SSX 3 for the original Xbox, PAL version,
   as files: default.xbe and the data folder next to it (for example
   extracted from your disc image with extract-xiso). No game files are
   included here.

3. Run launcher.exe, press Browse and pick the folder that holds
   default.xbe. The launcher checks that it is SSX 3 (PAL). This download
   plays the PAL disc only; for NTSC-U, build from source (docs/PORTS.md).
   Choose resolution, aspect ratio, CRT shader and so on, then press Play.

Requirements
  - Windows 10 or 11, 64-bit
  - A graphics card with Vulkan support and an up-to-date driver
  - Windows "N" editions: install the Media Feature Pack

Controls
  An Xbox / XInput controller works without setup (rumble included);
  plug in two or more before pressing Play for Multi Play.
  Keyboard (player 1): Enter = Start, Z X A S = A B X Y, arrows = d-pad,
  numpad 8/4/2/6 = left stick, 1 / 3 = triggers. To change the keys or the
  controller layout, press Controls... in the launcher: click a box, then
  press the key or controller button, trigger or stick direction to use.
  Any input can be used for any control (saved as keys.ini).
  F11 or Alt+Enter: fullscreen.  F3: FPS counter.
  F1 (or Back + Start on a controller): settings menu. Change the launcher's
  settings while playing: resolution, anti-aliasing, texture filtering, draw
  distance, shadows, HD textures, motion blur, CRT filter, camera, HUD,
  FPS counter, fullscreen, log detail, boost cheat, autopilot. Up/Down to
  choose, Left/Right to change, Esc/B or F1 to close. Opening it in a race
  pauses the game. "Save as launcher defaults" keeps the choices for the
  next start (launcher.ini). Shadow quality and audio output change from
  the next start.
  F12 (or both thumbsticks clicked together): mark a problem, see below.
  While playing, to try a setting on a problem as it happens (shown on
  screen and written to the log; the next start uses the launcher's again):
    F4 HD textures on/off, F5 draw distance Normal / Far / Maximum,
    F6 rider shadows on/off.
  For testing whole courses (kept on through every event until pressed again):
    F7 the game's boost cheat: a full boost meter that never drains; while
       boost is held the rider goes at top speed in a straight line (you
       still steer).
    F8 autopilot: player 1 rides the course on its own, along the line the
       computer riders take. With F7 as well a race takes about 2.5 minutes.
       It stops at the finish line.

HD textures
  The hd-textures folder holds Bl4ckH4nd's HD texture pack for SSX 3
  (made for the PS2 version, used with permission:
  https://gbatemp.net/threads/my-ps2-packs.621422/). The game draws the
  matching textures from it; the "HD textures" box in the launcher turns
  them off.

Saves are written next to the game files (UDATA). Logs go to a logs
folder next to the game folder; "Open logs" in the launcher shows them.

Smoothness and variable refresh
  The game runs at 60 frames a second, and "Frame pacing: Auto" in the
  launcher shows them evenly:
  - On a 60, 120 or 240 Hz display every frame is on screen for the same
    time.
  - On a G-Sync / FreeSync / HDMI VRR display (turn it on in the graphics
    driver, and on the monitor or TV) the frames arrive exactly 1/60 s
    apart and the display follows them. G-Sync only works for the window
    in front.
  - On a 144 or 165 Hz display without variable refresh, 60 frames cannot
    be spread evenly over its refreshes: the launcher says so under Frame
    pacing. Turn variable refresh on, or set the display to 120 Hz.

Frame rate above 60
  "Frame rate" in the launcher (also in the F1 menu, from the next start)
  shows 120, 144, 165, 240 or as many frames a second as the PC can draw.
  The game still runs at 60 -- same speed, same physics -- and the extra
  frames are drawn between the game's own, blended from one to the next.
  - It adds one game frame (17 ms) of delay; on a fast display that is
    usually a fair trade, on a 60 Hz display keep it at 60.
  - It needs a fast CPU for 240 / Unlimited; 120 and 144 are easy.
  - For a 144 or 165 Hz display without variable refresh, pick the
    display's own rate: every frame then lands on a refresh.
  - Not at 480p, and motion blur is turned off with it.

Reporting a problem
  Every session writes a log: the settings, the menus and events you
  played, results, saves, frame rate per event, warnings and errors, and
  how the session ended. "Open logs" in the launcher opens the folder with
  the newest log selected (latest.txt names it too) -- send that file.
  - Saw something wrong? Press F12 right away (or click both thumbsticks).
    That marks the moment in the log and saves a picture of the screen
    next to it (mark_<time>.png); send that too.
  - "Log detail" in the launcher: Normal is right for playing. Detailed or
    Everything write much more (and bigger files); use them when asked to.
  - After a crash the log ends with the crash report, and a crash_<time>.dmp
    is left next to it; send both.
