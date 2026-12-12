# AI rider: player 1 ridden by the game's own computer-rider AI

Goal (owner, 2026-12-12): a test race is ridden exactly as a computer rider
would ride it -- its line, boost, jumps, tricks, punching nearby opponents --
by reverse engineering the computer-rider AI and feeding its decisions to
player 1, instead of the autopilot's line-following and hand-tuned recovery
(src/autopilot.c). Normal races first (Snow Jam, Metro City, the peak runs);
the All Peak Race (tools/allpeak.ps1) only once those work. Separate from
the GitHub PR work: branch `ai-rider`.

Work queue: take the first unticked item, tick it with a dated line in the
log below. Lean tests: one scripted run (`tools\live.ps1` / autonav) per
functional change.

## Known so far

Full static notes: [ai-rider-notes.md](ai-rider-notes.md) (object model,
record layout per state, the AI handlers, AI fields, construction).
Implementation: src/ai_rider.c (+ two wrappers in src/ssx3_overrides.c).

- Rider classes: "Player" vtable 0x00282B08 (ctor sub_0001CCE0, made by the
  rider manager's sub_000139C0 for [0x00367F7C] humans, controller slot at
  +0xE70) and "ComputerRider" vtable 0x00282520 (sub_00019E80, made by
  sub_00013C60). Rider manager vtable 0x0028216C; slot pointers at
  manager +0x28 + i*4 (bases), +0x40 + i*4 (players).
- CORRECTED: 0x00282520 / 0x00282B08 are the vtables of the riders'
  VIRTUAL BASE; each derived class's own vtable follows at +0x50
  (ComputerRider 0x00282570 = {sub_1A330 GetInput, sub_16750, sub_174C0},
  Player 0x00282B58 = {sub_1C430, ...}) at [this+0]. vbptr at this+0x28,
  vbtable {-0x18, off}: rider base = this+0xFD0 (ComputerRider, alloc
  0x1AB0) / this+0xEA0 (Player, alloc 0x1980). base+0x74C points back to
  the derived object; rider state = derived+0xE64 (sub_217D0 on the base).
- Per frame: sub_11E90 -> sub_1F3F0(base) -> [base+0x74C]->vtbl[0](&rec)
  (GetInput) -> sub_30970 applies the record through per-state handler
  objects. Player and AI records take the same path: the 8-byte record is
  THE interface between a rider's "brain" and its physics.
- sub_00018C20 is NOT a decision-word decoder (earlier note was wrong): it
  is base-vtable slot 0x4C and scores path forks (Player's returns 0).
- Rider base fields: +0x180 position, +0x250 velocity, +0x364 boost meter,
  +0x368 boost strength, +0x4F0 nearest AI-line point, +0x500 look-ahead,
  +0x528 off the line, +0x530 distance to the finish.
- All-players-AI (human count 0) breaks the race (null player object).

## Queue

- [x] 1. Map the AI's update chain: what slots 0x50/0x54/0x58 and
      0x3C-0x4C do for each class; where the AI decides (steer, boost,
      prewind/jump, trick buttons, grab, punch) and in what form (a virtual
      pad, a decision word, direct state writes).
- [x] 2. Map how a Player turns its pad into the same rider actions (the
      +0xE70 controller slot, EA's action map), so AI output can be
      expressed as player input.
- [x] 3. Pick the hook: (a) run the AI's decision code on player 1's rider
      and translate the result into pad input (xbox_PadAuto; extend the
      toolkit for digital buttons if tricks need them), or (b) make player
      1's rider take the AI's own control path directly. Write the choice
      and why here. CHOSEN (b'): a "shadow" ComputerRider in guest memory
      (only the AI's own fields, this+0xE70..0xFB3, are touched directly;
      everything else goes through the vbptr) whose vbtable points at
      player 1's rider base. After the Player's sub_1C430 fills the record
      from the pad, sub_1A330 runs on the shadow and overwrites it. No
      translation layer: the AI's record is exactly what the physics
      consumes, so jumps, tricks, tuck and boost come out as the AI does
      them. Rejected: (a) translating AI decisions into pad input (lossy,
      state-dependent bit meanings), and making slot 0 a real ComputerRider
      (human count 0 breaks the race: code expects a Player at mgr+0x40).
- [x] 4. Implement it behind RECOMP_AI_PILOT=1 (F8 cycles autopilot / AI
      pilot / off?) and get Snow Jam ridden start to finish.
- [x] 5. Verify the behaviours: tricks (score rises), boost used, jumps
      cleared, finishing position; compare with a computer rider's stats in
      the same race. (Punches: skipped by the owner, 2026-12-12.)
- [x] 6. Other races: Metro City, the three peak runs (The Throne, Ruthless,
      Happiness), a freestyle event.
- [x] 7. The All Peak Race with the AI pilot (tools/allpeak.ps1).
- [x] 8. Docs: README Testing, CLAUDE.md, this file's findings.

## Log
- 2026-12-12: slot 0x50 confirmed as the shared input interface: both
  sub_0001C430 (Player, pad via EA action ids at +0xE70) and sub_0001A330
  (ComputerRider) zero and fill the caller's 8-byte record per frame,
  switching on the rider state (sub_000217D0). `_gen` wrappers on both +
  src/ai_rider.c, RECOMP_AI_TRACE=1 ([AIREC] per rider every 500 ms: the
  record and the dword-0 bits seen). Snow Jam with the autopilot: computer
  riders keep bits 27-30 (0x78000000..) set nearly all the time and the
  player never does (likely the tuck/forward axis: the autopilot's ly is
  0); AI records also show 0x00054000, 0x1F004000, 0x21014000 and dword 1
  values 0x1F / 0x0D / 0x02 (tricks/grabs?); the autopilot's boost shows
  as bit 17 (0x00020000). Static decode of the record and the AI handlers
  in docs/ai-rider-notes.md (in progress).
- 2026-12-12: static analysis (subagent) -> docs/ai-rider-notes.md; the
  shadow-AI pilot implemented (src/ai_rider.c, RECOMP_AI_PILOT=1). First
  Snow Jam: player 1 ridden start to finish by the AI -- 3rd of 6, 3:18.92,
  bronze, score 11935, "top 5 record time" (autopilot + Unlimited boost
  rule: 1st, 3:01.47, no tricks). Records look like the computer riders'
  (tuck held, tricks in byte 2). Second run with stats: 18 jumps, 26
  tricks, boost held 850 frames, 1 reset, 0 punches.
- Pitfalls found on the way: (1) after the finish the replay behind the
  results replays player 1 through the same GetInput path -- piloting it
  broke the replay (the rider rode off again); the pilot now latches off
  once the distance is 0 and an in-game menu is up (like the autopilot),
  until the next event. Replay records carry bits 0..11 (e.g. 0x242), which
  neither brain ever sets. (2) The skill setup sub_169B0 also writes the
  rubber-band fields base+0x154..0x15C, so the pilot copies computer rider
  index 1's skill (E78 = 100.0, E7C = 86.9 from 0x2FC738/0x2FC73C) instead
  of running it; base+0x36C (speed scale) then stays 1.00. (3) Calling
  guest code from a wrapper: save/restore g_esp, push args + a dummy return
  address, set g_ecx, call the generated function; put back the wrapped
  function's g_eax/g_ecx/g_edx for its caller.
- Punches: the AI punches only riders with rivalry level >= 3
  (sub_4BF80: table 0x3475B2 by the two riders' characters; the human
  player always counts 3 -- so computer riders always punch the player).
  With player 1 on the AI the others rarely qualify; a sub_4BF80 wrapper
  makes every opponent a rival while the pilot runs
  (RECOMP_AI_PILOT_PUNCH=0: the table). Not verified (owner: skip punches).
- 2026-12-12: item 5. The pilot's summary now covers every rider slot
  (each computer rider's own records, counted the same way). Snow Jam, at
  player 1's finish -- player 1 (AI pilot): finished, 19 jumps, 24 tricks,
  boost 805 frames, 0 crashed frames; the five computer riders: -4..418 m
  to go, 14-19 jumps, 18-24 tricks, boost 71-890 frames, 362-1831 crashed
  frames. Result 2nd of 6, 3:17.28, silver. Player 1 rides inside the
  computer riders' range on every measure.
- 2026-12-12: item 6, one AI-piloted run each (tmp batch script: start,
  wait for "[AIPILOT] event done", A through the results): Metro City 2nd
  of 6 3:08.32; Happiness won 3:16.82; Ruthless won 3:19.53; The Throne
  lost by a hair 3:08.37 (both at the line; player 1 17 jumps / 25 tricks
  vs the rival's 3 / 16); Peak 1 slopestyle R&B 2nd of 6, 157789 points.
  No crashes, every event finished. Autonav `aipilot` step added (the
  pilot on from a point in a route; RECOMP_AI_PILOT unset until then).
- 2026-12-12: item 7 (All Peak Race, tools/allpeak.ps1 -Pilot ai, the
  `aipilot` autonav step turns the pilot on at the race) -- NOT DONE, 3 runs,
  all DNF at the 25:00 limit, 60 FPS, no crashes:
  1. AI only: past Peak 3's arch on its own (the autopilot needed forced
     left-holds there), then stuck at the next finish (with the podium).
  2. + AI fork scoring for player 1 (see CLAUDE.md "AI RIDER": human riders
     never score forks): no change -- stuck 28-32 m before the end of
     section 3 (lines: 3001 m, ~1015 m, ~3700-3970 m) for 17 min; the AI's
     own reset (bit 12) keeps putting it back on the same approach.
  3. + fallback to the autopilot's recovery after 20 s without progress
     near a section's end: got past the end (-72 m) but the game never
     handed over the next section in 17 min.
  Each section's line ends inside that peak's race-finish funnel, which is
  fenced. Next steps: (a) check in xemu whether that fence blocks a rider in
  the All Peak Race (if not, our collision is wrong -- a real bug); (b) find
  how the game hands a rider the next section (a gate/trigger at the arch,
  or proximity to the next line's start: sub_35B30 and its callers, the path
  list the line fields at base+0x4F0.. come from).
- 2026-12-12 (owner): the race-finish fences DO collide in the real game
  and must be ridden around; a full AI path for the rival All Peak / peak
  races should exist in the game data/code. Item 7 continues as: find how
  an event's AI path set is chosen and loaded, whether the All Peak Race
  (rival challenge) has its own continuous path, and why player 1 gets the
  per-peak race lines that end in the fenced finishes.
- 2026-12-12: All Peak Race, path sets ([AIPATH] log, sub_12B30 wrapper):
  peak runs load ONE set each -- Happiness 0x06 (ABC1), Ruthless 0x1E
  (DBC2), The Throne 0x2A (EBC3): the BACKCOUNTRY worlds (xdb names), not
  whole peaks. The All Peak Race loads 0x0C (free ride), 0x2A EBC3, 0x24 v1
  (station), 0x2D ERA5, 0x12 v1 (station), 0x18 CRA3, ...: backcountry and
  race courses alternate, and the backcountry sets do not cover the race
  courses, so there is no whole-mountain AI route to chain -- no AI ever
  rides from a course's finish into the next course. Bridging stays a rule:
  (1) dead-end continuation (sub_35B30 wrapper, docs/ai-path-notes.md):
  ERA5 finish lane 75 -> path 4 (ai4, as the static analysis predicted),
  kept until reached; the rider got past ERA5 for the first time and ran
  out of time on Metro City (owner watched: it still dips into each finish
  / start gate once). Now: looks from 150 m before a dead end (was 60), and
  (2) a new section's paths no longer put the rider on the course's
  START-GRID path when it is > 30 m from it (sub_356A0 does that
  wherever the rider is): the nearest path that leads on instead.
  Idea from the owner for later: run the pilot at the rubber band's
  catch-up speed (base+0x36C) for the time challenge.
- 2026-12-12: item 7 DONE. tools/allpeak.ps1 (AI pilot, RECOMP_AI_TRACE)
  FINISHED the All Peak Race: race end at +1425 s (race from ~+90 s, so
  ~22:15 of the 25:00), 60 FPS, no crash; 62 jumps, 115 tricks, boost
  10220 frames, 7 resets. What it took, on top of the AI pilot:
  - dead-end continuation (sub_35B30 wrapper + 4x a second from the
    pilot, from 150 m before a dead end): the choice over ALL AI paths,
    aimed at the race route -- the rider's track path (base+0xA74) 60 m
    ahead -- not the nearest line (that once picked another event's line,
    a halfpipe, and the rider bounced in it for 15 min); kept until reached;
  - new section: no snap to the course's start-grid path when the rider is
    > 30 m from it (the nearest path that leads on instead);
  - RECOMP_AI_PILOT_CATCHUP=1.3 (owner's idea): player 1's speed scale
    base+0x36C pinned at a far-behind computer rider's rubber-band value;
    without it the AI's normal pace reached only the second-to-last course
    by 25:00.
  Leftovers: a 20 s "no progress" fallback still fires at the end of the
  Peak 3 backcountry and of CRA3 (the next section streams in ~15 s later);
  in Metro City the dead-end rule switches often (paths 35-40 -> 101).
