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

- Rider classes: "Player" vtable 0x00282B08 (ctor sub_0001CCE0, made by the
  rider manager's sub_000139C0 for [0x00367F7C] humans, controller slot at
  +0xE70) and "ComputerRider" vtable 0x00282520 (sub_00019E80, made by
  sub_00013C60). Rider manager vtable 0x0028216C; slot pointers at
  manager +0x28 + i*4 (bases), +0x40 + i*4 (players).
- The vtables share the base rider methods; they differ in slot 0x00
  (dtor 0x198C0 / 0x1CEC0), 0x3C-0x4C (AI 0x19690, 0x196A0, 0x196B0,
  0x196C0, 0x198E0; player stubs 0x11710-0x11750) and 0x50-0x58 (AI
  0x1A330, 0x16750, 0x174C0; player 0x1C430, 0x1BDE0, 0x1BDF0).
- sub_00018C20 decodes the AI's decision word (from the 2026-12-11 notes).
- Rider base fields: +0x180 position, +0x250 velocity, +0x364 boost meter,
  +0x368 boost strength, +0x4F0 nearest AI-line point, +0x500 look-ahead,
  +0x528 off the line, +0x530 distance to the finish.
- All-players-AI (human count 0) breaks the race (null player object).

## Queue

- [ ] 1. Map the AI's update chain: what slots 0x50/0x54/0x58 and
      0x3C-0x4C do for each class; where the AI decides (steer, boost,
      prewind/jump, trick buttons, grab, punch) and in what form (a virtual
      pad, a decision word, direct state writes).
- [ ] 2. Map how a Player turns its pad into the same rider actions (the
      +0xE70 controller slot, EA's action map), so AI output can be
      expressed as player input.
- [ ] 3. Pick the hook: (a) run the AI's decision code on player 1's rider
      and translate the result into pad input (xbox_PadAuto; extend the
      toolkit for digital buttons if tricks need them), or (b) make player
      1's rider take the AI's own control path directly. Write the choice
      and why here.
- [ ] 4. Implement it behind RECOMP_AI_PILOT=1 (F8 cycles autopilot / AI
      pilot / off?) and get Snow Jam ridden start to finish.
- [ ] 5. Verify the behaviours: tricks (score rises), boost used, jumps
      cleared, punches on nearby riders, finishing position; compare with a
      computer rider's stats in the same race.
- [ ] 6. Other races: Metro City, the three peak runs (The Throne, Ruthless,
      Happiness), a freestyle event.
- [ ] 7. The All Peak Race with the AI pilot (tools/allpeak.ps1).
- [ ] 8. Docs: README Testing, CLAUDE.md, this file's findings.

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
