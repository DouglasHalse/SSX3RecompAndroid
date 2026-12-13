# ComputerRider AI: reverse-engineering notes

Source: per-function disassembly in `decomp/asm/text/`, constants read from the
XBE. All addresses are VAs. "Verified" means read directly from the code;
"inferred" means a guess from context. Floats are written as decimals
(e.g. `[0x282268]` = 31.0).

## 0. Object model (corrects earlier notes)

- **"Slot 0x50" is really slot 0 of the derived class's primary vtable.**
  The tables are adjacent in .rdata: 0x00282520 + 0x50 = 0x00282570 and
  0x00282B08 + 0x50 = 0x00282B58. 0x282570 = {sub_1A330, sub_16750,
  sub_174C0} is the ComputerRider primary vtable, written at `[this+0]` by
  the ctor (0x19FDF). 0x282520 is the vtable of the virtual base (the rider
  base), written at `base+0` (0x19FE8). So `GetInput` is called as
  `derived->vtbl[0](&rec)`, with **ecx = the derived object (offset 0)**, not
  the base.
- Layout, ComputerRider (alloc 0x1AB0 bytes, sub_13C60 at 0x13CC5):
  - `+0x000..+0xE70`: the shared "rider" class built by sub_311A0 (also used by
    Player). Primary vtable at +0, vbptr at +0x28, many more mix-in vbptrs
    (+0x34, +0x80, ... +0xDA0), the state-object array (+0x1E0..+0x3B0),
    sub-state `+0xE60` and **state `+0xE64`**.
  - `+0xE70..+0xFB4`: ComputerRider-only AI fields (section 4).
  - `+0xFCC`: vtordisp (set to 0 at 0x1A018).
  - `+0xFD0`: **virtual base (rider base, 0xAE0 bytes)**. The vbtable at 0x28266C
    is {0xFFFFFFE8, 0x00000FA8}, so base = this+0x28+0xFA8 = this+0xFD0.
- Layout, Player (alloc 0x1980, sub_139C0 at 0x13A46): rider class 0..0xE70,
  controller pointer at +0xE70, Player fields up to 0xEA0, base at **+0xEA0**
  (sub_1CCE0 at 0x1CCF7, and the thunk sub_1C3A0 uses `[esi-0xE78]` = vbptr).
- **`base+0x74C` points back to the derived object** (the shared rider class at
  offset 0). sub_217D0 = `[[base+0x74C]+0xE64]` (state), sub_217C0 =
  `[[base+0x74C]+0xE60]` (sub-state).
- Per-frame input flow (verified): sub_11E90 (manager update) ->
  **sub_1F3F0(base)**: `rec = 0; [base+0x74C]->vtbl[0](&rec);
  sub_30970([base+0x74C], &rec)`. sub_30970 switches on `[derived+0xE64]`
  (states 0..13, jump table 0x30A18) and forwards the record to a state
  object inside the derived object:

  | state | state object | handler | state | state object | handler |
  |---|---|---|---|---|---|
  | 0 | +0x1E0 | sub_38700 | 7 | +0x2D0 | sub_3B8E0 |
  | 1 | +0x1F0 | sub_38220 | 8 | +0x2E0 | sub_41330 |
  | 2 | +0x210 | sub_3AD70 | 9 | +0x370 | sub_3BE50 |
  | 3 | +0x220 | sub_38450 | 10 | +0x380 | sub_38F60 |
  | 4 | +0x230 | sub_3A510 | 11 | +0x390 | sub_39DF0 |
  | 5 | +0x250 | sub_3D6C0 | 12 | +0x3B0 | sub_3F560 |
  | 6 | +0x2B0 | sub_39A40 | 13 | -- | none (ret) |

  The record is consumed only by these state objects. Player and AI
  records go through the same code, so an AI-made record is a valid
  player record by construction.
- Rider manager (`[[0x369534]+0x74]+0xC`): +0xC frame counter (sub_127D0),
  +0x28+i*4 rider bases (count +0x78), +0x40+i*4 Player objects (count
  +0x7C), +0x48+i*4 ComputerRider objects (count +0x80), +0x5C+i*4
  "ComputerActorRider" objects (count +0x84, made by sub_12910). Base vtable
  slot 0x18 = sub_11890 = `[base+0x83C]` = rider index; slot 0x1C = sub_118C0
  = byte `[base+0x844]` (meaning unknown).

## 1. The 8-byte input record

Two dwords: `d0 = rec[0]`, `d1 = rec[4]`. Every analog setter does
`v = _ftol(f * 31.0)` (`[0x282268]` = 31.0; sub_212388 is MSVC `_ftol2`,
which truncates toward zero) and stores the low 6 bits as a **signed 6-bit
field, range -31..+31**. Decoders divide by 31 again, e.g. sub_36BC0
(`d0 << 8 >> 26` / 31 = bits 18..23) and sub_36BE0 (`d1 << 26 >> 26` / 31).
Digital bits are 1 bit each, written as `bit = (u8)action != 0`.

### Setter catalogue (verified)

| setter | field | setter | field |
|---|---|---|---|
| sub_170A0, sub_1C190 | d0 bits 12..17 | sub_15770, 17070, 17100, 17190, 1C0E0, 17220 | d1 bits 0..5 |
| sub_1C1C0 | d0 bits 14..19 | sub_157A0, 1BFC0, 1BFF0, 1C050, 1C110 | d1 bits 6..11 |
| sub_17130, sub_1C080 | d0 bits 15..20 | sub_17250 | d1 bits 12..17 |
| sub_17040 | d0 bits 18..23 | sub_1C140 | d1 bits 18..19: -1 if f < -0.5, +1 if f > 0.5, else 0 |
| sub_15740 | d0 bits 20..25 | byte `rec[2]` (direct store) | d0 bits 16..23 = trick index 0..14, -1 = none |
| sub_17160, sub_1C0B0 | d0 bits 21..26 | sub_1BD30 << 17 (`& 0x1FE0000`) | d0 bits 17..24 = grab direction 0..3, -1 = none |
| sub_1C020 | d0 bits 23..28 | sub_1BD30 << 15 (`& 0x7F8000`) | d0 bits 15..22 (same, state 12) |
| sub_17010, 171C0, 171F0 | d0 bits 24..29 | | |
| sub_170D0 | d0 bits 25..30 | | |
| sub_16FE0 | d0 bits 26..31 | | |

Helpers: sub_1BBC0 returns the trick index (actions 0x1F..0x2D -> 0..14,
none -> -1). sub_1BD30 returns the grab direction (actions 0x1B..0x1E ->
0..3, none -> -1). Bits 0..11 of d0 are never set by either class.

### Per-state meaning (Player sub_1C430, jump table 0x1CCA8, states 0..12)

`aN` = EA analog axis id N (sub_1B0F00), `#N` = digital action id N
(sub_1B0F60). The "AI use" column is what the ComputerRider writes there
(sections 2/3). Proposed state names are **inferred**.

| state (inferred name) | d0 digital bits | analog / multi-bit fields | AI handler and its use |
|---|---|---|---|
| 0 riding on snow | b12 #2E, b13 #19, b14 #11, b15 #12, b16 #13, b17 #14, b18 #5, b19 #6 | b20-25 a0 (steer), b26-31 a1 (tuck), d1 0-5 a2 (brake), d1 6-11 a3 | sub_198F0: all of these except #19 |
| 1 ? (rail/wall?) | b12 #2E, b13 #13, b14 #14, b15 #12, b16 #11, b17 #16 | b24-29 a17, b18-23 a0, d1 0-5 a3, d1 6-11 a4 | sub_19980: a0, a3, a17 only |
| 2 crouched / pre-wind (jump held) | b12 #2E, b13 #12, b14 #14 | b15-20 a8, b21-26 a9, d1 0-5 a7, d1 6-11 a17 | sub_17520: #12 held, #14, a7 steer, a8/a9 pre-wind |
| 3 ? | b12 #2E, b13 #13, b14 #14 | b15-20 a0, b21-26 a17 | none: record stays 0 |
| 4 airborne (before trick) | b12 #2E, b13 #19, b14 #5, b15 #6 | byte2 trick, b24-29 a0, d1 0-5 a1 | sub_178D0: a0 air steer, byte2 trick |
| 5 airborne trick | b12 #2E, b13 #19, b14 #15, b15 #C | byte2 trick, b24-29 aE, d1 0-5 aF, d1 12-17 aB, d1 6-11 aA, d1 18-19 a3 (3-way) | sub_1A040: aE spin, aF flip, byte2 trick, #15, aB=-1, #2E |
| 6 start gate | -- | b12-17 a1A | sub_17AA0: a1A lean back / push |
| 7 ? (rail grind?) | b12 #2E, b13 #11, b14 #12, b15 #13, b16 #14 | b17-24 grab dir, b25-30 a17, d1 0-5 aD, d1 6-11 a3 | sub_19AE0: #11+#12 jump off, #14, a17, aD, grab dir = -1 |
| 8 crashed / recovering | b12 #2E, b13 #10 | -- | sub_19CE0: #2E only |
| 9 ? | none | none | none |
| 10 ? | -- | b12-17 a0 | none |
| 11 ? | b12 #2E, b13 #19 | b14-19 a18 | none |
| 12 ? | b12 #2E, b13 #13, b14 #14 | b15-22 grab dir, b23-28 a17 | none |

Action roles, inferred from how the AI uses them:
- **#2E (bit 12 in almost every state) = reset to the track.** The AI sets it
  from sub_18A20 (wrong way or stuck for too long) and from the airborne
  timeout in sub_1A040. The state consumers test bit 12 first: sub_38220
  at 0x38245 passes `(d0>>12)&1` to sub_2E360.
- **#14 = boost.** The AI sets it when the boost meter `base+0x364` is at
  least 0.9 (0x15E07), and in states 1/2/7 when below the line's target speed.
- **#12 = jump.** Held while crouched in state 2 and released near the end
  of the ramp (sub_17520). #11 is always set together with #12 by the AI
  (0x16069 `|= 0xC000` in state 0, 0x19B47 `|= 0x6000` in state 7).
- **#5 / #6 = punch** to one side or the other (state 0 bits 18/19). Both
  together (`|= 0xC0000`) is a reaction to a nearby rider in animation 0xD
  (inferred: block or counter).
- **#13**: in state 0 the AI sets it only together with #14 at full tuck
  (sub_18260 `|= 0x30000`). Meaning unknown.
- **#15** (state 5) = trick modifier, set for uber tricks (E8D) or randomly (E8E).
- **a0** = steer. **a1** (state 0) = tuck/forward, 1.0 or 0.97. **a2**
  (state 0) = +1.0 when faster than target (brake/slow).
- **a8 / a9** (state 2) and **aE / aF** (state 5) = spin and flip directions.

## 2. ComputerRider handlers (GetInput = sub_1A330)

sub_1A330: `memset(rec,0,8)`; `f = sub_193B0()`; `sub_1F290(base, f)`;
`switch (state)`, jump table 0x1A440:

| state | handler | state | handler |
|---|---|---|---|
| 0 | sub_198F0 | 5 | sub_1A040 (E98 not cleared) |
| 1 | sub_19980 | 6 | sub_17AA0 |
| 2 | sub_17520 | 7 | sub_19AE0 |
| 3 | none | 8 | sub_19CE0 |
| 4 | sub_178D0 | >8 | none |

After every case except 5, `[this+0xE98] = 0`.

**Rubber band** (sub_193B0 + sub_1F290). The target rider comes from
sub_19390/sub_16DD0: the first i in 0..5 with bytes `base+0x90+i*0x20` and
`+0x91` both set, looked up in the manager list. Then
`d = target.dist_to_finish (sub_35660 = [b+0x530]) - own [base+0x530]`.
- If mode `base+0x15C` is 2 or 3 and `d <= base+0x154` (negative, i.e. we
  are behind): returns `d/[+0x154] * 1.1`.
- If mode is 1 or 3 and `d > base+0x158` (we are ahead): returns
  `[+0x158]/d / 1.1`.
- Otherwise it returns 1.0. It also returns 1.0 when there is no target,
  when mode is 0, when own distance >= 50000, or when byte `[0x367F91] == 2`.

sub_1F290 moves the **speed scale `base+0x36C`** toward that factor
(sub_1E9B0, rate 0.05/60 per call). The base reset sub_256A0 sets
+0x36C = 1.0.

### State 0: sub_198F0, riding

1. **Bit 12, reset**, from sub_18A20. The heading error is `base+0x52C`
   minus atan2 of `base+0x220`'s x/y, wrapped.
   - While no rider is targeted (ED0 < 0) and |error| > 60 deg
     (`[0x282438]`), ED8++; otherwise ED8 = 0. It counts as wrong-way when
     ED8 > 60 frames.
   - ED4++ while sub-state == 2 or `base+0x528` >= 1000 (far off the line).
     It is reset in sub-state 1 or when near the line.
   - Sub-state 4 with ED8 > 0 fires. Sub-state 1 fires when
     `[[base+0x758]+0xA0] > 30`.
   - Result: wrong-way, or ED4 > 3.7*60 frames (`[0x2FC830]`*60). Outside
     state 8 it fires only when no rider is targeted.
2. `E8C = 0`.
3. **Punch**, sub_191C0. Runs every 6th frame (`frame % 6`). For each other
   rider i, using the base's per-rider table, it needs all of:
   - distance `base+0x94+i*0x20` < 200;
   - relative angle `base+0x98+i*0x20` minus own heading in (30 deg, 150 deg);
   - `sub_4BEB0(idx)->sub_4BF80() >= 3` (unknown per-rider value);
   - `frame > base+0x16C + 120`.

   Then it **writes `base+0x16C = frame`** and returns the side
   (angle > 0). Bit 19 (#6) if that side flag is true, else bit 18 (#5).
4. Otherwise, **block/react**, sub_19050. Timer F90 counts down by 1/60.
   While it runs it returns F94; when it reaches 0 it scans every 6 frames
   for a rider with dist < 200, `vfunc 0x1C` true and
   `[rider+0x754]->sub_1A7410(1) == 0xD`. Then F94 = (rand%100 < 25),
   F90 = 2 s. True gives bits 18+19.
5. **Ground behaviour**: calls the MSVC pointer-to-member at `this+0xFA8`
   {fn, this-adjust -0x10, vbtable index 0}. Static init sub_21D340 fills
   the 12-byte table at 0x344988; sub_15830(i) selects an entry and stores
   `F96 = i`.
   - **mode 1, sub_15C50 = follow the line** (initial mode).
     - Steer: `sub_15980(sub_15BF0())`. sub_15BF0's target is
       `base+0x510 + 0.1*(base+0x4F0 - base+0x180)`. sub_15980 turns that
       into a signed angle in the rider's plane (forward `base+0x230`, up =
       base vfunc 4, position = vfunc 0x10) times 6.29, with a dead zone of
       0.02 and a limit of 0.98. The result goes to d0 bits 20..25.
     - Speed: sub_17D70 looks for a line event of type 0x11 within 600
       ahead; `E70 = value * 27.78` is the target speed, and the event's
       flag is also read. With `speed = |base+0x250|`:
       - speed > E70 + 138.9 and flag: d1 bits 0..5 = +31 (brake).
       - speed < E70 - 138.9: flag -> sub_18260 (a1 = 1.0, or 0.97 above
         833.3, plus #13+#14), no flag -> sub_181B0 (a1 = 1.0/0.97, but 0
         if E78 <= 20).
     - No speed event: sub_17E50 looks for an event of type 0x13 within 50
       ahead.
       - Found: a3 (d1 bits 6..11) = -31*side on the first frame and EA4 =
         60, then sub_157A0(-side) for 60 frames, then sub_157A0(+side).
       - Not found: EA4 = 0. If boost meter `base+0x364` >= 0.9 and
         `base+0x35C` > 0 and **E78 > 50**, set **bit 17 (#14 boost)**.
         Then sub_181B0.
     - Transitions:
       - sub_17C20 finds a jump event (type 0x10 within 300) -> mode 0,
         ED0 = -1.
       - Otherwise sub_17F50 picks a target rider. If the target is attacking
         us -> mode 3. Otherwise, if `target vfunc 0x1C` is false -> mode 2.
   - **mode 0, sub_15F30 = approach a jump.**
     - Without a jump event it falls back to mode 1 and runs it.
     - Otherwise it steers along the line. Speed control as in mode 1.
     - If the event wants an ollie (flag byte), `base+0x528 < 10000` and
       |steer| < 1, it sets bits 14+15 (#11+#12, starts the crouch) and calls
       sub_180F0 to plan the jump's tricks.
   - **mode 2, sub_16450 = chase target rider `ED0`.** Relative angle to the
     target is `base+0x98+ED0*0x20 - base+0x52C`.
     - Target ahead: follow the line. Full tuck (sub_18260) if not faster
       than the target, otherwise sub_181B0.
     - Target behind: compare the angle with atan2(150, dist). If the target
       is in front and slower and `vfunc 0x20` is true, and both are on the
       same path `base+0xA78`, it calls **sub_35B30(base, 0)**, which
       re-picks the path.
   - **mode 3, sub_160D0 = a rider is targeting us.**
     - Attacker ahead: follow the line. If dist < 200 and we are faster,
       brake (d1 bits 0..5 = +31).
     - Attacker behind: steer toward a point 300 units along the attacker's
       direction and match speed (sub_18260 / sub_181B0 / brake).
   - Modes 2 and 3 return to mode 0 on a jump event and to mode 1 when the
     target is lost.
   - sub_17F50 (target pick) runs every 12 frames when ED0 < 0 and
     `base+0x528` < 540. Candidates: flag `base+0x90+i*0x20`, dist
     (`+0x94`) < 700. Score = dist*(1-cos(rel)), or dist*(1+|cos|) if that
     rider targets us (sub_16E00: `base+0x168` set and `base+0x170 == i`).
     ED0 is dropped at dist >= 1050 or off-line >= 600.

### State 1: sub_19980

- d0 bits 18..23 (a0) = line steer.
- If sub_17E50 finds a 0x13 event: d1 bits 0..5 (a3) = -1 or +1 by the
  event's side. a17 (d0 bits 24..29) = clamp(2 * `base+0x210`.z, -1, 1) if
  |value| > 0.1.
- Otherwise a3 = 0.

### State 2: sub_17520, crouched before a jump

- Queries line events within 50 ahead.
- If E70 - 138.9 > speed: bit 14 (#14).
- **Jump hold/release:** if E8B (jump-event bit 0) is set, it holds bit 13
  (#12) until `|pos - EB0| >= |EC0 - EB0| - 50`, then releases it, which
  jumps at the lip. Otherwise it holds bit 13 while a type 0x10 event is in
  the window and steers toward it (a7, d1 bits 0..5).
- a8/a9 (d0 bits 15..20 / 21..26) = E9C / EA0 (pre-wind spin/flip).

### State 4: sub_178D0, airborne before a trick

Airtime `t = [[base+0x758]+0x98] - [+0xA0]` when `[+0xAC]` is 1 or 3.
- Resets E88/E89/E8C = 0, E8A = 1, E84 = -1.
- t > 1: E88 = 1 and E9C = ±1 (random sign).
- t > 3: EA0 = ±1 (random sign).
- t > 0.5 with no spin/flip planned: a0 (d0 bits 24..29) = -steer, byte2 = -1.
- Otherwise byte2 = E84.

### State 5: sub_1A040, airborne trick

Same airtime t, or 100 if the air object is missing.
- **Air timeout:** while t > 15, `base+0x4E4`++ (**a write to the base**).
  Above 30, it zeroes the counter and sets bit 12 (reset).
- **E89 = 0 (planned):** sub_17790 cancels a spin or flip that cannot finish
  in time (uses sub_3C180/3C280 on `[base+0x774]+0x250`). E98 defaults to
  15. On the first frame (E8A), E98 = t.
  - When E84 = -1, 0.5 < t < E98 and `[base+0x77C]->sub_1A7410(2) != 0x14`:
    **E84 = sub_19D00(t)**.
  - E84 is ended (-1) when E8C is set and t <= 1, or when the trick's time
    window (E90/E94) has run out.
- **E89 = 1 (random mode):** E84 = rand%15, E8E = rand&1.
- Output:
  - aE (d0 bits 24..29) = E9C, aF (d1 bits 0..5) = EA0.
  - byte2 = E84.
  - bit 14 (#15) = E8D || E8E.
  - If E8C: d1 bits 12..17 = -31 (aB).
- **Trick choice, sub_19D00(t):** needs t > 0.75 and (not E8C or t > 1).
  It tries three pickers in order:
  - Uber: sub_182F0 roll, then sub_18860.
  - Second: sub_16820 roll, then sub_18680.
  - Random: sub_168A0 roll, then sub_18580.

  The rolls all have the form `rand%100 < lo + (100-lo)*E7C`:
  - sub_182F0: lo = `[0x344984]`, and it needs `base+0xAD4` bit 0 and
    `sub_4FD70() != 0xE`.
  - sub_16820: lo = 30.
  - sub_168A0: lo = 60.

  The pickers choose among the character's 15 tricks (data from
  `sub_4BD50(6)`, sub_4C7E0/4C720/4C780). They use the animation lengths
  (sub_1A78D0 on `[base+0x77C]`) scaled by sub_1F250, pick the least-used
  trick that fits in t, and set:
  - E90, E94 and E98 (timing);
  - E8D = 1 for uber, E8E = 1 for the modifier;
  - the usage counters F18[15], F54[15] (alias F58) or EDC[15].

  sub_18860 also needs `base+0x35C > 0` and `base+0x360 >= 5`.

### State 6: sub_17AA0, start gate

`t = 180 - frame`, the frames left in a 3 s countdown. Output field d0
bits 12..17 (a1A):
- +31 when t < 33 - (10*idx - 10) and idx < 4.
- -31 when t < 72 and idx < 3.
- Otherwise a random wiggle: every 20 frames E70 = ±rand/100.

The rider index is `base+0x83C`.

### State 7: sub_19AE0

- E8C = jump-event flag. Grab direction field = 0xFF (-1).
- If a jump event with the ollie flag lies ahead: bits 13+14 (#11+#12) and
  sub_180F0 (trick plan), then return.
- Otherwise:
  - a17 (d0 bits 25..30) = clamp(2*`base+0x210`.z).
  - If `base+0x390` is not 3 or 4 and the animation is not 0xE:
    aD (d1 bits 0..5) = (E9C < 0) ? +1 : -1.
  - If the speed event's flag is set and speed < E70 - 138.9: bit 16 (#14).

### State 8: sub_19CE0

Bit 12 = sub_18A20() (reset when stuck).

### Plan helper sub_180F0 (jump flags a, b, c, d)

- E84 = -1, E88 = a||b.
- E89 = sub_167A0(): rand roll with lo `[0x344980]` scaled by E7C.
- E8C = c, E8A = 0, E8B = d.
- If E88: E9C = a ? ±1 : 0 and EA0 = b ? ±1 : 0, each with a random sign.

### Line events (verified mechanism; meaning inferred)

`[base+0xA78]->vtbl[0](seg = [base+0x520], to = [base+0x524] + range, buf, 12)`
returns up to 12 16-byte entries {type, value, from, to}.
- Type 0x10 = jump. `value >> 4` * 27.78 = speed; bits 3/2/1/0 are the flags
  the AI uses (sub_17C20). EB0/EC0 = the line points at `from`/`to`
  (sub_EB5B0).
- Type 0x11 = target speed (`value * 27.78`; flag = we are past `from`).
- Type 0x13 = side hazard or feature (side = `value > 0`).

## 3. Helper functions

| fn | role |
|---|---|
| sub_15BF0 | look-ahead target point (base only) |
| sub_15980 | steer value toward a world point, -0.98..0.98 (base only) |
| sub_15870 | unused alt-steer using E74 (no callers) |
| sub_17C20 | jump-event lookup, fills EB0/EC0 |
| sub_17D70 | speed-event lookup -> E70 |
| sub_17E50 | type 0x13 event lookup |
| sub_17F50 | choose target rider (ED0) |
| sub_16E00 | "rider i targets me" |
| sub_181B0 / sub_18260 | tuck / full tuck + #13 + #14 |
| sub_18A20 | reset decision |
| sub_191C0 | punch decision |
| sub_19050 | block/react |
| sub_193B0 / sub_1F290 | rubber band |
| sub_15830 | set ground mode |
| sub_180F0 | jump trick plan |
| sub_17790 | cancel infeasible rotation |
| sub_19D00 + sub_182F0/16820/168A0 + sub_18860/18680/18580 | trick choice |
| sub_167A0 | random-trick roll |
| sub_1AAE40 | shared RNG (state at 0x3A92F4) |
| sub_127D0 | frame counter |
| sub_217C0 / sub_217D0 | sub-state / state |
| sub_18C20 | path-fork scoring (see below) |

**sub_18C20** is base-vtable slot 0x4C, reached through the vtordisp thunk
sub_198E0, with ecx = base. It scores a path option: the argument is a
path, whose `+0x38` holds packed flags. Base code sub_35B30 calls it at
0x35D0E.
- The score combines E80/E82/E83 and a distance term (sub_16D30,
  sub_16EF0, sub_143A0).
- It returns 100 if the rider being followed (`base+0x168` / `+0x170`) is on
  that path.
- Player's slot 0x4C is sub_11760, which returns 0.0, so humans do not
  score forks.

AI slots 0x3C..0x48 (sub_19690..196C0) are empty. Player's versions
(sub_1BD90/1BDA0/1BDD0/1C3A0, through thunks 0x11710..0x11740) touch Player
fields at +0xE7C/+0xE80 (inferred: rumble/feedback).

## 4. AI fields at `this` (derived object, not through the vbptr)

The AI code touches **only `this+0x28` (vbptr) and `this+0xE70..0xFB3`**
directly. Everything else goes through the vbptr:
`base = this + 0x28 + [[this+0x28]+4]`. The one exception is sub_18C20,
which is entered with ecx = base and uses fixed negative offsets
(`[edi-0xFA8]` = vbptr, `[edi-0x14E]` = E82, and so on); it is not on the
GetInput path. sub_16750/sub_174C0 (vtable slots 1/2) save and restore
`this+0xE70`, 0x130 bytes, and then rebuild FA8 from F96. This is the AI
state block.

| off | type | meaning |
|---|---|---|
| E70 | f32 | target speed (line event 0x11 * 27.78); start-gate wiggle in state 6 |
| E74 | f32 | 1.0 (init); only read by unused sub_15870 |
| E78 | f32 | **aggression/speed skill 0..100**: tuck needs > 20, boost needs > 50 |
| E7C | f32 | **trick skill 0..1** (table value / 100) |
| E80 | u16 | path-preference mode 0..2 (sub_16920 / [0x367F92]) |
| E82, E83 | u8 | path-scoring flags (E83 = game mode [0x367F90] in {1,5,6}) |
| E84 | s32 | chosen trick 0..14, -1 = none -> record byte 2 |
| E88 | u8 | spin/flip planned |
| E89 | u8 | random-trick mode |
| E8A | u8 | first frame of the air phase |
| E8B | u8 | jump wants a crouch/ollie (event bit 0) |
| E8C | u8 | event flag: stop tricks at t <= 1, aB = -1 |
| E8D | u8 | uber trick |
| E8E | u8 | trick modifier (#15) |
| E90, E94, E98 | f32 | trick end margin, airtime at pick, re-pick threshold (E98 zeroed by GetInput outside state 5) |
| E9C, EA0 | f32 | spin / flip direction -1/0/+1 |
| EA4 | s32 | type 0x13 event timer (60 frames) |
| EB0, EC0 | vec4 | jump start / end points |
| ED0 | s32 | target rider index, -1 = none |
| ED4, ED8 | s32 | stuck counter, wrong-way counter (frames) |
| EDC[15], F18[15], F54[15] | s32 | per-trick usage counters (zeroed by sub_16D10) |
| F90, F94 | f32, u8 | block-react timer (s), result |
| F96 | u16 | ground mode 0..3 |
| FA8..FB3 | ptr-to-member | ground mode fn: {fn, -0x10, 0}; table 0x344988 = 15F30, 15C50, 16450, 160D0 |
| FCC | s32 | vtordisp (0) |

**Base fields the AI reads** (offsets relative to base): see the table in
appendix A at the end. **Base fields the AI writes:**
- `+0x16C`: last punch frame (0x1937C).
- `+0x4E4`: air timeout counter (0x1A096 / 0x1A0A3).
- `+0x36C`: speed scale (via sub_1F290).
- sub_35B30(base, 0) from mode 2 (path re-pick).

Per-rider setup also writes `+0x154/+0x158/+0x15C`: sub_169B0, and
sub_183A0's debug branch.

**Globals:**
- 0x369534: game root. `+0x74` = race; race `+0xC` = rider manager.
  `[0x369534]+0xC0` -> int, a setting read by sub_183A0.
- 0x367F84: number of computer riders.
- 0x367F90/91/92: game-mode bytes.
- 0x367FB4: bit 2 = all AI at full skill (E78 = 100, E7C = 1, rubber band
  -100/100/mode 2).
- 0x344980/0x344984: trick-roll base percentages (BSS, set at runtime).
- 0x344988: ground-mode table.
- 0x3A92F4: RNG.
- `sub_4BD50(n)->sub_4BBA0()`: game-data singletons (0 options, 1 race
  slots, 3 per-rider settings, 6 trick data).

## 5. Construction

- **sub_13C60** (manager, ecx = manager):
  - For i = [mgr+0x80] .. [0x367F84]-1: `idx = [mgr+0x78]`;
    `charId = slots->sub_51DF0(idx)`.
  - **`operator new(0x1AB0, "ComputerRider", 0x80000000, 0)`**
    (sub_1A9BD0), then `ctor(this, 0, 1)` (sub_19E80, ret 8; arg2 = 1 = most
    derived).
  - `mgr[0x28 + idx*4] = base`; `base+0x83C = idx` (rider index);
    `slots->sub_51D50(idx,-1)`, `sub_51DB0(idx, charId)`;
    `base+0x840 = -1`.
  - sub_1EB20(base) (base init), **sub_16CA0(this)**, **sub_183A0(this)**.
  - **sub_134C0(mgr, this)** (registers the rider with the manager);
    `sub_4FE90(idx, idx)`.
  - `mgr[0x48 + aiCount*4] = this`, aiCount++. Finally
    `[mgr+0x78] = idx`, `[mgr+0x14] = 1`.
- sub_12910 makes "ComputerActorRider" the same way (ctor args (1,1) ->
  `base+0x86D = 1`, list +0x5C). It skips sub_16CA0, sub_183A0 and
  sub_134C0.
- **sub_19E80** (ctor):
  - If most-derived: writes the 31 vbptrs (0x28266C.. at +0x28, +0x34, ...)
    and constructs the base at +0xFD0 (sub_243B0).
  - sub_311A0(this, 0): the rider class.
  - Sets the vtables (`[this] = 0x282570`; `base+0 = 0x282520`;
    `base+0x10 = 0x282508`; `base+0x1C = 0x2824EC`) and vtordisp = 0.
  - If arg1: `base+0x86D = 1`.
  - sub_196E0 (AI init).
- **sub_196E0**:
  - Zeroes E84 (= -1), E88..E8E, E90..EA0, **E70** (shared offset name; the
    Player's controller slot) and ED4/ED8/F96/F90/F94.
  - EB0/EC0 = [0x3A9240] (zero vector); EA4 = 0.
  - sub_183A0 (skills) via sub_18570.
  - E74 = 1.0, ED0 = -1.
  - FA8 = table[1] (mode 1) with F96 = 1.
  - memset EDC/F18/F54 (0x3C each); sub_16D10.
- **sub_183A0** (skills; idx = base vfunc 0x18, < 0 -> 1):
  - E80 = sub_16920(idx, [[0x369534]+0xC0]); E82, E83.
  - **sub_169B0(idx, slots->sub_51260(...))** sets, per rider index 1..5:
    E78, E7C, `base+0x154` (behind threshold), `+0x158` (ahead threshold),
    `+0x15C` (band mode).

    | idx | E78 | E7C | +0x154 | +0x158 | +0x15C |
    |---|---|---|---|---|---|
    | 1 | 100 | 86.9 | -49670 | 47500 | 0 |
    | 2 | 80.4 | 79.6 | -70000 | 45000 | 1 |
    | 3 | 51 | 68.9 | -81571 | 40000 | 1 |
    | 4 | 46.6 | 56.8 | -80321 | 37500 | 1 |
    | 5 | 14 | 42.4 | -92500 | 32500 | 1 |

    Second-argument 0 and 2 override E78/E7C/+0x158 from two more tables at
    0x2FC760.. and 0x2FC79C... At the end E7C /= 100. For idx 0 (or > 5)
    nothing is written except `E7C /= 100`.
  - [0x367F92] 4/5 -> E80 = 0/2.
  - Debug bit [0x367FB4]&4 -> max skill.
  - Otherwise E7C *= 1.25 (`sub_4FD70() == 4`) or 1.1 (== 2 or 3), capped
    at 1.0.
- sub_16CA0: `sub_56AF0(idx, 7 | 4 | 1)` on settings object 3, keyed by
  `sub_4FDE0()` (inferred: per-rider difficulty flag).

## 6. Feasibility: driving player 1 with the AI

**Short answer: yes, it should work with a small "shadow" ComputerRider
whose vbptr points at player 1's base.** The AI code does not depend on
the rest of the derived object.

Facts that make it work:
- The AI touches only `this+0x28` and `this+0xE70..0xFB3` (section 4).
- Every rider-state lookup goes base -> `[base+0x74C]` -> the derived
  rider's +0xE60/+0xE64, which for player 1 is the Player object, so it
  sees player 1's real state.
- The record format and its consumer (sub_30970 and the state objects) are
  shared by both classes.

Recipe (shadow object `S`, at least 0xFB4 bytes, zero-filled):
1. vbtable: `vbt[2] = { 0xFFFFFFE8, (P1base) - (S+0x28) }`, and
   `*(u32*)(S+0x28) = &vbt`. **vbt[0] must be -0x18.** The ground-mode
   member pointer call at 0x1996A computes
   `ecx = [vbt+0] + (-0x10) + S + 0x28`, and only -0x18 gives ecx = S.
2. Initialise it like sub_196E0. You can call sub_196E0(S): it touches only
   E70..FB3, and sub_183A0 resolves idx 0 for P1, so sub_169B0 writes
   nothing. But then **set E78/E7C yourself** afterwards. sub_169B0 leaves
   them 0, and sub_183A0 then scales/divides E7C. Suggested: the idx-1
   values E78 = 100, E7C = 0.869.
   - Beware: with debug bit [0x367FB4]&4, sub_183A0 writes P1's
     `base+0x154/158/15C`.
   - After init, F96 = 1 and FA8..FB0 = table[1]. Table 0x344988 is
     filled at startup by sub_21D340.
3. Each frame, for player 1: `sub_1A330(S, &rec)` (thiscall, ret 4)
   **instead of** the Player's sub_1C430. Hook points: the call
   `[base+0x74C]->vtbl[0]` in sub_1F3F0 (0x1F403) when base == P1base, or
   the start of sub_1C430 when `this` == P1. Do not patch vtable
   0x282B58: it is shared by both Players.

What could break / must be watched:
- **Rubber band:** sub_1A330 calls sub_193B0 and then
  `sub_1F290(P1base, f)`. P1's `+0x15C` (band mode) is not set by the AI
  setup, so f is 1.0 if it is 0, and `+0x36C` stays near its reset value
  1.0 (sub_256A0). Check `+0x15C` at runtime. Or skip sub_193B0/sub_1F290
  by calling the per-state handlers yourself:
  - `switch (state)` -> sub_198F0 / 19980 / 17520 / 178D0 / 1A040 /
    17AA0 / 19AE0 / 19CE0, each thiscall(S, rec);
  - `S+0xE98 = 0` after every state except 5.
- **Base writes to P1:** `+0x16C` (punch cooldown), `+0x4E4` (air counter),
  and sub_35B30(P1base, 0) from chase mode (re-picks the path through base
  vfunc 0x4C = Player's 0.0 stub). These are all fields the real AI writes
  on its own base, so they should be harmless.
- **Fork choice:** AI riders pick branches through base-vtable slot 0x4C
  (sub_18C20). P1's base uses the Player stub (0.0), so P1 will follow the
  base's default branch choice, not the AI's. Changing that means a
  per-rider override of slot 0x4C. The Player base vtable 0x282B08 is
  shared, so hook sub_11760 with a base check.
- **States 3 and 9..12** get an all-zero record from the AI. Real AI riders
  apparently never need more there. If a human-only state (9..12) can
  occur for P1, the pilot gives neutral input there.
- **Per-rider-index logic** uses `base+0x83C` (P1 = 0): the start-gate
  timing in sub_17AA0 gives idx 0 the earliest push (t < 43 frames).
  Self-skip in the punch and target loops uses vfunc 0x18, so it is fine.
- **RNG:** the AI draws from the shared RNG (sub_1AAE40 / 0x3A92F4), which
  changes the game's random sequence (replays/ghosts).
- **Player post-filter:** sub_1C430 ends with `if ([this+0xE78])
  sub_F0110(rec)` (Player field; inferred: demo/tutorial input filter).
  Bypassing sub_1C430 skips it.
- The AI's inputs must exist for a human base. That means the line fields
  (+0x4F0/+0x510/+0x520/+0x524/+0x528/+0x52C/+0x530), the event object
  +0xA78, the per-rider table +0x90.., and the air/anim objects
  +0x754/+0x758/+0x774/+0x77C. The autopilot already uses the line fields,
  so they are updated for humans. The others are base-class members and
  should be too, but this is **not verified at runtime**.

Smaller reusable pieces (thiscall, need only a valid vbptr at S+0x28):
- sub_15BF0 + sub_15980: steer value toward the line.
- sub_191C0: punch side + cooldown. Needs only the frame counter and base;
  writes base+0x16C.
- sub_17C20 / sub_17D70 / sub_17E50: line-event queries. They write
  EB0/EC0 or an output.
- sub_18A20: reset decision. Needs ED0/ED4/ED8.

No function takes just the base and writes a full record. Every per-state
handler needs the AI field block, so the shadow object is the smallest
complete unit.

## Appendix A: base fields seen in the AI (offsets from base = this+0xFD0)

| off | meaning |
|---|---|
| +0x00 | vtable 0x282520 (vfunc 4 = up vector, 0x10 = position, 0x18 = rider index, 0x1C = byte +0x844, 0x20 = ?, 0x4C = fork scoring) |
| +0x90 + i*0x20 | bytes: per-other-rider flags (+0x90, +0x91) |
| +0x94 + i*0x20 | distance to rider i |
| +0x98 + i*0x20 | angle to rider i (6 entries) |
| +0x154, +0x158, +0x15C | rubber band: behind threshold, ahead threshold, mode |
| +0x168, +0x170 | "a rider targets me" flag + its index |
| +0x16C | last punch frame |
| +0x180 | position |
| +0x210 | vector, .z used as the a17 lean |
| +0x220 | heading vector |
| +0x230 | forward |
| +0x250 | velocity |
| +0x35C | ? (> 0 needed for boost/uber) |
| +0x360 | int (>= 5 for uber) |
| +0x364 | boost meter |
| +0x36C | speed scale |
| +0x390 | int (3/4 block aD) |
| +0x4E4 | air timeout counter |
| +0x4F0 | nearest line point |
| +0x510 | line look-ahead point |
| +0x520, +0x524 | line segment, distance along line |
| +0x528 | off-line distance |
| +0x52C | line heading |
| +0x530 | distance to finish |
| +0x74C | -> derived rider (state +0xE64, sub-state +0xE60) |
| +0x754, +0x77C | animation objects (sub_1A7410 / sub_1A78D0) |
| +0x758 | air timing object (+0x98, +0xA0, +0xAC) |
| +0x774 | rotation object |
| +0x83C | rider index |
| +0x844 | flag |
| +0x86D | actor flag |
| +0xA78 | line-event / path object |
| +0xAD4 | bit 0: uber allowed |
| +0xADC | character stat id |
