# High frame rates: 120 / 144 / 240 / unlimited without changing game speed

Goal (owner, 2026-12-12): show more than 60 frames a second -- 120, 144,
240 and "unlimited" -- while the game itself keeps running at exactly its
normal speed. Branch `high-fps`. Work queue below: take the first unticked
item, do it, verify it, tick it with a dated line in the log. Lean tests:
one scripted run per functional change (tools\live.ps1 + autonav; the AI
pilot RECOMP_AI_PILOT=1 rides races hands-free).

## What we know

- The game is a FIXED 60 Hz simulation: a self-correcting XAPI timer
  (sub_001AE480 sets it up; callback sub_001AE020 -> sub_001AE030, period
  1000/60 ms) wakes the main loop parked in sub_001ADF40; the app state
  machine sub_001AD880 runs the due updates (state vtable +0x14..., up to 12
  per frame, app+0x20) and then renders once (state render +0x18, gated by
  renderer +0x44 sub_001EA6A0). Game logic is also clocked by the input
  ring (60 Hz samples, sub_000E1AE0). Running the loop faster would make the
  game faster -- so extra frames must be RENDERED between game ticks, never
  simulated.
- Every frame reaches us as NV2A pushbuffer draws executed by the Vulkan
  back-end (src/vk/, vkr_backend.c): vertex programs run on the GPU
  (xbox_vsh.vert) with their constant registers c[0..191] (camera,
  object and bone matrices, lights). 2D (HUD, menus) are draws with w == 1.
- Presentation (PR #25/#26): frames are published to the window thread
  (fb_present.c / gpu_present.c, shared textures or readback), paced to the
  display (RECOMP_VBLANK_SYNC=display, RECOMP_PRESENT_TIMING=auto,
  docs/PACING.md); RECOMP_FRAME_STATS=1 prints [PRESENT] loops / new frames
  per second; F3 overlay "FPS n SHOWN n".
- The motion-blur scene pass (src/vk/shaders/scene.frag, vkr scene_camera)
  already fits the camera per frame and reprojects with depth.

## The approach (to be confirmed by item 2)

RT64-style DRAW INTERPOLATION in the Vulkan back-end: keep each game
frame's draw list (state, vertex data, constants); between game frame N-1
and N render K-1 extra frames at t = k/K by matching every draw of N to its
counterpart in N-1 (same program + vertex buffer + texture + order) and
interpolating its transform constants; unmatched draws come from frame N
as is; 2D/HUD draws are not interpolated. One game frame of extra latency
(~16.7 ms); the game never knows. Fallback for draws/frames that cannot be
matched: depth reprojection with the fitted camera (scene pass).

## Verification (every item that changes frames must pass these)

1. GAME SPEED UNCHANGED: game updates per second stays 60.0 +-0.1 (count
   the in-game update, sub_000CC8F0 wrapper) while the display shows more;
   and a fixed scripted race (AI pilot, Snow Jam) takes the same race
   time within the AI's run-to-run spread (3:17-3:21 so far).
2. FRAMES ACTUALLY NEW: [PRESENT] new frames per second = the target
   (120/144/240, or uncapped), and interpolated frames differ from both
   neighbours (a per-frame image-difference counter), not repeats.
3. LOOKS RIGHT: snapshots of an interpolated frame between two game frames
   (rider, camera, HUD, particles, shadows): no doubled HUD, no exploding
   geometry; worst-case frame time and 1% lows logged.
4. No regression at 60 (the default stays 60 until the owner decides).
5. AUDIO UNCHANGED: RECOMP_AUDIO_STATS=1 ([AUDIO] per second, toolkit
   XAudio2 output) -- 48000 samples/s and 0 underruns, as at 60
   (hifps_test.ps1 prints it; run with -Env @{RECOMP_MUTE='0'}).

## Queue

- [x] 1. Measurement first: log game updates/s ([FPS] line: updates,
      rendered game frames, presented frames, unique presented frames per
      second) and a frame-difference counter at the presenter; a script
      `tools\hifps_test.ps1 -Target 120|144|240|0` that runs a Snow Jam
      race on the AI pilot for N seconds and prints the verification
      numbers above. Baseline at 60.
- [x] 2. Confirm the timestep: is the game strictly fixed-step (fixed dt
      per update, no use of real elapsed time in physics/camera)? Read
      sub_001AD880 / the in-game update for dt; test by running the
      frame-timer faster for 10 s (RECOMP flag) and watching the race clock
      -- if the game speeds up, extra frames MUST be rendered, not
      simulated (expected). Write the verdict here.
- [x] 3. Decouple presentation from game frames: the window shows frames at
      the target rate (display refresh, or as fast as possible), each
      slot filled with the newest available image; still only game frames
      (repeats). Verification 1 + 4; [PRESENT] at the target rate.
- [x] 4. Frame capture for interpolation: keep the previous game frame's
      draw list in the back-end (per draw: pipeline key, vertex buffer
      address/stride/count, textures, constant block) and log how well
      frame N's draws match N-1's (matched %, per category: 3D world,
      riders, particles, 2D) in a race.
- [x] 5. Interpolated frame: render one extra frame at t = 0.5 from the
      matched draw lists (constants lerped; unmatched from frame N; 2D from
      frame N) into its own target; snapshot it next to N-1 and N.
      Verification 3. Steps (item 4 showed the transforms ride in vertex
      attributes, so inputs AND constants are blended):
  - [x] 5a. xbox_vsh.vert: optional previous-frame input/constant bases and
        t in push constants (vertex range 84..96); inputs and c[] =
        mix(prev, cur, t) when t > 0; unchanged at t = 0 (verify 60 + 240).
  - [x] 5b. Record the game frame's back-end calls (clears, targets, draws
        incl. offscreen shadow passes) and, after frame N's flip, REPLAY
        them into the main target and publish that image as the extra one;
        it must equal frame N (pixel diff ~0) -- proves replay.
  - [x] 5c. During the replay, matched draws (hifps.c key) get the previous
        frame's inputs/constants uploaded and blend at t = k/K; unmatched
        draws from N as they are; 2D not blended. Snapshot N-1 / t / N.
  - [x] 5d. Stamps: the in-between images at vbl + k/K and frame N one tick
        later (one frame of latency); verification 1-3.
- [x] 6. Matrix interpolation done right: lerp breaks rotations (shrink,
      shear); decompose the transform constants (camera view/projection,
      object world, bone palettes) or slerp the rotation part; detect
      camera cuts / teleports (resets, replays) and do not interpolate
      across them.
- [x] 7. Pacing: K-1 interpolated frames per game frame at t = k/K for
      120 (K=2), 240 (K=4), 144 (K=2.4: fractional t from the present
      clock), unlimited (t from the real time between game frames);
      verification 1-3 at each.
- [x] 8. Effects that break: particles/point sprites, trails (line
      strips), shadows (render-to-texture passes), motion blur and the
      scene pass, the HUD; fix or exclude each.
- [x] 9. Settings: RECOMP_FPS=60|120|144|240|0 (unlimited), launcher
      dropdown "Frame rate" and the F1 menu; default stays 60 until the
      owner says otherwise. Performance: GPU time per interpolated frame at
      1440p/4K.
- [x] 10. Docs: README (players), CLAUDE.md (agents), this file's log.

## Log
- 2026-12-12: item 1. RECOMP_FPS_STATS=1 -> [FPS] once a second (src/hifps.c):
  game updates (sub_000CC8F0 wrapper), game frames (presenter flips),
  presented, new presented (toolkit xbox_FramebufferCounters, cumulative
  counters in fb_present.c; Windows presenter only). tools\hifps_test.ps1
  -Target N [-Seconds S] [-Full]: Snow Jam on the AI pilot, averages over
  the race. Baseline (60): updates 60.0, game frames 60.0, presented 60.0,
  new 60.0 per second (46 s of race).
- 2026-12-12: item 2. VERDICT: fixed-step, the frame timer is the clock.
  RECOMP_HF_TIMER_DIV=2 (test knob in the sub_001AE030 wrapper: the frame
  timer object's period +0x1C = 16.67 ms / N) -> game updates 119.9/s (the
  game runs at double speed: each update is a fixed 1/60 s step, the input
  ring does not hold it back), while game frames stay ~60.9/s (the flips are
  vblank-bound). So more FPS can only come from frames RENDERED between the
  game's frames (items 3-8), never from more updates.
- 2026-12-12: item 3. RECOMP_FPS=N (120 -> K=2, 240 or 0 -> K=4 images
  per game frame; 60/unset = off): vkr copies each finished frame into K
  shared textures in the same submit (keyed mutexes for all), the flip
  thread publishes them stamped k/K of a tick apart, the presenter (high-FPS
  branch of shared_present_pending, toolkit) shows each at its stamp +
  12 ms, bypassing the refresh-based pacer. Shared textures: 20 when
  RECOMP_FPS is above 60 (4 otherwise: a tick's K images stay queued up to
  ~25 ms past it, with 2 ticks in flight on the renderer); presenter queue
  SHQ 8 -> 32; a present that fails hands its texture back (a leaked one
  made the renderer's keyed-mutex acquire time out and the readback fallback
  kick in). Tests on the 59.95 Hz test monitor (RECOMP_VSYNC=0,
  RECOMP_PRESENT_TIMING=timed, set by hifps_test.ps1 for targets != 60):
  240 -> 239.8 presented/s; 120 -> 120.1/s over 97 s; 60 unchanged
  (60.0); game updates 60.0/s in all. Frames are still REPEATS (item 5).
- 2026-12-12: item 4. RECOMP_HF_MATCH=1 ([HFMATCH] per second, hifps.c,
  noted from be_draw_vsh, matched at each flip): Snow Jam race ~1250 3D,
  ~120 2D, ~50 offscreen (shadow) draws per frame. Key = program +
  primitive + vertex/index counts + textures: 3D 99.8%, 2D 100%, offscreen
  100% matched to the previous frame. With the first vertices' inputs in
  the key 3D matched 0%: per matched draw, vertex 0's attributes a2..a5
  change in 89-96% of draws (avg |d| 30-50) while a0 (position) changes in
  2% -- the meshes are object space and the WORLD TRANSFORM comes as
  constant vertex attributes (a 4x4 in a2..a5, SET_VERTEX_DATA-style).
  Constants c[] differ on every matched draw (global per-frame registers).
  2D: inputs static; offscreen: a3/a4 change. So interpolation = for each
  matched draw (same n, same layout) lerp ALL vertex inputs and the
  constants between N-1 and N (static data lerps to itself; the transform
  attributes move); unmatched draws from N.
- 2026-12-12: item 5a + fixes. xbox_vsh.vert: push constants 84..96
  (prev_in_base, prev_const_base, hf_t; new vertex range in the pipeline
  layout, pushed with every draw, 0 = off): inputs and c[] =
  mix(prev, cur, hf_t) when hf_t > 0. Picture unchanged (snapshot).
  Shared-texture CLAIM (toolkit gpu_present_shared_claim, renderer via
  vkr_shared_claim_fn): a texture is free once the presenter has shown or
  skipped it; the renderer copies only into claimed ones (none free = fewer
  extra images that tick) -- no more keyed-mutex timeouts, even across a
  170 ms presenter stall. Title bar adds "shown: N" when RECOMP_FPS is on
  (FPS there = the game's own frames, 60). Audio check added
  (RECOMP_AUDIO_STATS). 240: presented 239.5/s (min 231), game 60.0/60.0,
  audio 48000 samples/s, 0 underruns; 60: all 60.0, audio 48000, 0 underruns.
- 2026-12-12: item 5b. vkr_backend.c records each game frame (clears,
  main-target vsh draws with the finished VkrDrawState -- textures bound at
  call time, from the executor's live state, so not re-run through be_* --
  and CPU-path draws; inputs/vertices, indices, program words, constants in
  an arena reset per frame; offscreen/shadow targets not recorded) and after
  the frame's flip replays it K-1 times, each into an EXTRA submit
  (vkr_hf_extra: resolve + one claimed shared texture, no guest copy, no
  readback) published by the flip thread at vbl + k/K. RECOMP_HF_CHECK=1
  ([HFCHECK]): full readback of the frame and of each image, mean/max diff.
  120: 120.1 presented/s, game 60/60, audio 48000/0 underruns; replay vs
  frame: mean |diff| 0.000, max 0 every second; control
  RECOMP_HF_REPLAY_TEST=1 (replay clears only): mean 131-157 -- the replay
  really redraws the frame, identically.
- 2026-12-12: items 5c + 5d (item 5 done). Two recordings (this frame and
  the previous); hf_pair() pairs each vsh draw with the previous frame's
  (key = program, primitive, counts, nin, texture objects; k-th with k-th,
  hash chains): 99%+ as measured in item 4. The replay at t = k/K hands the
  pair's previous inputs + constants to vkr_draw_vsh (vkr_hf_blend: copied
  into the draw's own upload block, so a mid-frame buffer flush cannot
  orphan them; bases in push constants 84..96) and the shader mixes them.
  Stamps: in-between images at vbl + k/K, the game frame at vbl + 1 tick
  (one frame of latency). RECOMP_HF_BLEND=0: replays unblended.
  Verification at 120: game 60.0 updates/s, presented 119.8/s, audio
  47992-48000 samples/s, 0 underruns; [HFCHECK] image vs N = 55-75% of the
  game step N-1 -> N (t = 0.5; image differences are not linear in motion);
  RECOMP_HF_DUMP=<frame> wrote N-1 / between / N (work\hifps\hf_*.ppm):
  riders (one in the air, one near) and camera in between, HUD steady, no
  broken geometry. Not yet judged on a real 120 Hz display (owner's main
  monitor) -- the test monitor is 60 Hz.
- 2026-12-12: item 6. (a) Rotations: frames are 1/60 s apart; even a
  720 deg/s spin turns 12 deg per frame, where lerping a rotation shrinks
  by cos(6 deg) = 0.5% at most -- no decomposition needed (snapshots show
  no shrink). (b) Pairing: among the previous frame's unused draws with the
  same key, the one with the closest vertex-0 inputs (instances of one mesh
  do not keep their order; the k-th-with-k-th pairing blended one tree into
  another and made 30% of draws look like jumps). (c) Per-draw guard: a
  matched draw whose vertex-0 attribute changed by > 50% of its own size
  (RELATIVE: the values are camera-relative/large; RECOMP_HF_JUMP) is not
  blended. (d) Camera cuts from the game's own camera: the scene pass's
  fitted camera (s_cam: eye + view-projection, from the terrain program each
  frame) moved > 4 m or turned > 25 deg in one frame -> nothing blended that
  frame ([HFPS] camera cut). Constants were no use for this (many registers
  change sharply every frame: c54, c57, c144 ...). 60 s race at 120: 2
  camera cuts -- the fly-over -> race start (14.9 s, right after the
  briefing) and an Uber trick's flash + trick camera (67.9 s, dump
  checked) -- 0 false cuts in riding; game 60.0/60.0, presented 120.0/s,
  audio 48000, 0 underruns. Diagnostics: RECOMP_HF_JUMPLOG ([HFJUMP],
  [HFJUMPC] histograms), RECOMP_HF_DUMP_CUT.
- 2026-12-12: item 7. Images per tick on a grid at the target rate:
  multiples of 60 -> k/K anchored on every tick; others (144, 165) -> one
  session-wide grid (or the display's own refresh grid from #25,
  xbox_VblankDisplayGrid, when it runs at the target rate): each grid point
  in (tick, tick+T] gets one image -- the game frame itself at a point on
  its own time, a blended image at the others; a game frame with no point
  on its time is not shown (most at 144) and its texture is handed back
  THROUGH THE PRESENTER'S QUEUE (xbox_FramebufferSharedRelease = a marker
  entry: a direct keyed-mutex release from the flip thread raced the window
  thread's D3D11 context and crashed nvwgf2umx.dll after ~3 min). The game
  frame is published AFTER its tick's images (held by the flip thread):
  they are stamped before it, and FIFO order made the presenter drop it
  (240 showed ~125/s). Unlimited (0): as many images as the measured replay
  cost (~2.7 ms each on the dev PC: ~1300 draws re-issued) fits in 8 ms.
  Results (dev PC: Ryzen 9 3900X + RTX 4080 SUPER, 1440x1080 MSAA 4x):
  full races 144 -> 143.6/s (197 s), 120 -> 120.0/s (192 s), no crash;
  240 -> ~220/s and unlimited ~220/s (CPU-bound replays; game frames dip to
  ~50-55 under load, game speed stays 60.0); game updates 60.0 and audio
  48000 / 0 underruns in every run. Next lever for 240: record a replay once
  and resubmit it per image with t from a buffer instead of re-issuing.
- 2026-12-12: item 8. RECOMP_HF_DUMP takes a list of frames (numbered
  files). Six moments of a Snow Jam race at 120 (start, tricks with trails,
  a sign, a rail with sparks, slow riding): 3D in-between images right
  (terrain, riders, signs, sky, sparks). Broken were the HUD DIGITS (score
  3750 -> 3840 showed half-glyphs): 2D draws (draw_is_2d) are now never
  blended, they come from frame N -- digits crisp. Particles/point sprites
  and trails (line strips): their counts change, so they are unmatched and
  come from frame N unblended (looks natural). Shadows: not replayed, the
  images use frame N's shadow maps (a shadow lags by up to one game frame;
  not visible in the dumps). Motion blur (off by default) is not applied to
  the images -- it would flicker with RECOMP_FPS: settings (item 9) turn it
  off with high FPS. Fixed on the way: the 2D test (a CPU run of the vertex
  program) ran for every draw even at plain 60 since item 4; now only with
  RECOMP_HF_MATCH or RECOMP_FPS.
- 2026-12-12: item 9. Launcher: "Frame rate" dropdown under Frame pacing
  (60 the game's own / 120 / 144 / 165 / 240 / Unlimited; launcher.ini
  frame_rate, index; default 60) -> RECOMP_FPS; motion blur is not passed
  with it. F1 menu: "Frame rate" (next start: the presenter makes 4 or 20
  shared textures at start); turning motion blur on there is refused with
  a frame rate above 60; main.c turns RECOMP_MBLUR off with RECOMP_FPS.
  Found on the way: (1) at the native resolution (480p, RECOMP_RES=1) there
  are no shared textures, so the images went nowhere while the replays
  still ran -- hf_rec_on() now also needs vkr_shared_active() (off at 480p,
  also after a live resolution change); (2) the presenter claim flags are
  only installed with high FPS: at 60 (4 textures) the keyed mutex's wait
  is the back-pressure. A "60 FPS -> 5.7" scare during this item was the
  test monitor asleep (vsync presents block; main 191dbbe shows the same;
  RECOMP_VSYNC=0 -> 60.0) -- not a regression. [FPS] "presented" counts
  only the shared/image paths (0 at 480p, also at 60).
  GPU cost (RTX 4080 SUPER, GPUPROF_FRAME: per submit; MSAA 4x, Snow Jam
  race): 2880x2160 -- 60: 3.2 ms/frame = ~190 ms/s; 120: 2.2 ms/image =
  ~265 ms/s (+40%). 1440x1080 -- 120: ~2.7 ms/image, 240: ~1.35 ms/image,
  ~325-340 ms/s at every rate (the GPU clocks up; per-frame numbers at low
  load are inflated by low clocks). The GPU is not the limit; the replay's
  CPU cost is (~2.7 ms per image on the 3900X).
- 2026-12-12: item 10. README: a "Frame rates above 60" paragraph under
  Features and RECOMP_FPS in the settings table; docs/PLAYER-README.txt:
  "Frame rate above 60" (latency, CPU, pick the display's rate on 144/165
  without VRR, not at 480p, motion blur off); CLAUDE.md: HIGH FPS section
  (design, test tool, knobs, the sleeping-monitor trap). All items done.
- 2026-12-12: after v0.2.12 was tagged: high FPS stuck at 60 after the
  window was dragged (the owner moved it to the 120 Hz monitor). A drag's
  modal loop holds the window thread; the renderer, finding no shared
  texture handed back, read frames back instead; afterwards the window loop
  took the shared path only if one was published in the last 500 ms, so it
  served the readback images and never drained the 20 queued textures.
  Now it drains the shared queue while it is non-empty: a 5 s simulated
  drag (WM_SYSCOMMAND SC_MOVE) -> back at 118-120 in the first second (60:
  back at 60 too). Also: the game keeps the display awake while it runs
  (SetThreadExecutionState) -- controller input is not user activity to
  Windows, and with the displays off DWM composes ~1 frame/s and every
  present is throttled (the "5.7 FPS" and "4 FPS" test runs).
