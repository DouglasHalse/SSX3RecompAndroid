# Toolkit rebase: v0.13.1 -> v0.18.0

Branch `toolkit-v0.18` (this repo) and `ssx3-v0.18` (toolkit worktree at
v18/xboxrecomp, from tag v0.18.0). Plan (2026-12-02):

- [x] 1. Rebase patches/xboxrecomp-local.patch onto v0.18.0 (23 files / ~165
      conflict blocks with `git apply --3way`). Take upstream for our merged
      PRs (#207, #210-#216); keep our behaviour only where SSX 3 needs it.
- [x] 2. Regenerate with the new lifter; compare functions / stubs / [ABI].
- [x] 3. Regression: race_par boot->race, saves, audio, 60 FPS on all peaks,
      autopilot Snow Jam + Metro City, menus / lodge / debug menu.
- [x] 4. Upstream: refresh #209, new PRs where useful.

Workspace: /home/koen/Code/Xbox/v18/{xboxrecomp,ssx3-recomp,SSX3 -> ../SSX3};
Windows copy C:\Code\Xbox\v18 (WIN_DEST=/mnt/c/Code/Xbox/v18 scripts/sync-windows.sh).

## Decisions

- nv2a_backend.h: upstream added its own back-end API (Nv2aSurface/Nv2aBatch,
  nv2a_backend_register) under the same type name as ours. Upstream's stays;
  ours moves to nv2a_exec_backend.h as Nv2aExecBackend (nv2a_exec_set_backend
  keeps its name), used by src/vk.

## Progress log
- kernel_xbox.c: upstream's EEPROM (our #216 as merged). XC_VIDEO flags are now opt-in upstream (RECOMP_VIDEO_WIDESCREEN / RECOMP_VIDEO_480P); we set WIDESCREEN|HDTV before -> main.c must default both to 1.
- src/vk/vkr_backend.c: include nv2a_exec_backend.h, type Nv2aExecBackend (TODO when building).
- nv2a_vsh_interp.c: ours whole (upstream: own decoder bc4ccb5, our #210, a trace; header unchanged).
- kernel_bridge.c: upstream whole + our software-method trap path (in both timer loops), xbox_TimerLastFire, xbox_KeSetEventFromHost, xbox_io_log, xbox_GuestCpuInfo; NoPreempt/loop-yield as names over upstream's scheduler. Dropped: our guest lock, CS keep-CPU, fair yield, priority trace, KEVENT_WATCH, DPC trace.
- xbox_memory_layout.c: merged; our async executor (nv2a_pb_run walk, idle wake, semaphore release, reg-ack thread, 1 ms KeTickCount thread, power-throttling opt-out) kept beside upstream's DMA walk / flip hold. Web build (__EMSCRIPTEN__) paths removed here and in ohci/xinput where they conflicted: the web build is NOT carried over (it was experimental; redo later if wanted).
- input: upstream's keyboard.c key table + input_map; our keys.ini bindings + any-input pad map on top in xinput_device.c (kb_poll resolves through xbox_InputMap_KeysResolve); xbox_FramebufferKeyPresses moved into keyboard.c (all hosts).
- apu: upstream's apu_core/apu_xaudio2 (per-voice locks, 32-sample VP frames, WAV taps, apu_sdl2.c); ours re-added: 5.1 (RECOMP_AUDIO_CHANNELS=6, surround FIFO), RECOMP_MUTE, [XA2] output device line. Dropped: our queue pacing / refill / 10 s stats line (upstream paces by queue depth now).
- translator.py: upstream (#207 entry stubs now opt-in: regen needs --entry-stubs; #192 --back-edge-yield replaces our RECOMP_LOOP_YIELD); ours kept: stable recomp_funcs.h.
- 2026-12-02: all conflicts resolved (toolkit branch ssx3-v0.18, commits on top of
  v0.18.0); builds with MSVC. Regen (--entry-stubs --back-edge-yield): 18,761
  functions, 0 failed, 0 unresolved stubs (was 19,134 / 80); all 63 overridden
  or wrapped functions still start where they did. First run crashed in
  nv2a_vsh_run (merge dropped the s_xf allocation) -> fixed. Then: boot ->
  Snow Jam briefing in 15 s, race 60.0 FPS avg (1% low 54, worst 19 ms), no
  warnings, no underruns; RECOMP_AUDIO_WAV tap of a muted race: RMS 3-4.5k,
  peaks ~25k (sound is there). Mute now zeroes at the XAudio2 submit, after the
  WAV tap.
- 2026-12-03: regression on the v0.18 build, all OK:
  * race_par 8 instances x 2: 16/16 reached the race briefing (no load stall,
    no crash) -- upstream's guest-CPU scheduler (#192) holds where ours did.
  * Autopilot + boost cheat, whole races to the finish line: Snow Jam (Peak 1),
    Ruthless Ridge (Peak 2), Gravitude (Peak 3) -- 60.0 FPS average on all
    three, 1% low 53-54.
  * Debug menu -> Green Base Station lodge prompt -> lodge (screen 39);
    Save Game -> overwrite -> "Save complete" ([SAVE] game saved, local time).
  * keys.ini remap (A = Space) applied; live keys F5/F6/F8/F12 work.
  * Sound: muted race WAV tap RMS 3-4.5k (see above).
- 2026-12-03: upstream. #209 rebased down to the delta v0.18 lacks (KeTickCount
  at 1 ms from one tick thread, joined at shutdown; periodic timers on their
  grid; new tests/kernel_tick_count) and marked ready. New: #383 RECOMP_MUTE
  silences only the device (after the WAV tap; mcpx_apu_set_device_muted),
  #384 xbox_FramebufferKeyPresses in keyboard.c (both used by this port).
  Fractional timer due times left out of #209 (not needed on the current loop).

- 2026-12-03: merged into main (fast-forward). ../xboxrecomp is v0.18.0 with
  the patch applied (the old base + patch is on its branch
  backup/v0.13.1-ssx3-patch); regenerated, rebuilt, boot -> Snow Jam race at
  60.0 FPS. README and CLAUDE.md point at v0.18.0.

## Not done / next
- Linux build of the rebase not built or run (SDL window kept ours, upstream's
  macOS main-thread window not used).
- Web (wasm) build dropped.
