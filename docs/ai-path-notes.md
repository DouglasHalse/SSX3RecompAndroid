# AI path network ("AI line"): loading, choice, All Peak Race

Static analysis of the XBE plus a decode of the AI path data in
`data/worlds/bam.big`. All addresses are VAs. **Verified** means read
directly from code or data. **Inferred** means a guess from context.
Distances are in game units (cm): 300144 = 3001 m.

Short answer for the All Peak Race:
- There is **no dedicated All Peak path set**. The race streams the normal
  per-section path sets one after another. Each newly streamed set replaces
  the old one.
- The data does contain a route past every finish. In ERA5 (the course whose
  finish is the "next finish with the podium") that route starts 41-57 m
  beside the finish lanes and **no path links the lanes to it**.
- The fork chooser only looks at the 6 nearest paths. At the lane ends those
  6 slots are always filled by the 7 finish lanes, so the route past the
  finish (ERA5 `ai4`, which ranks 8th) is never offered.
- That explains section 3 of the observed lines. Details and fix options in
  sections 5-6.

---

## 1. Path manager and path objects (verified)

**Manager: global object at 0x371C98** (`ecx = 0x371C98` in every caller).

| off | meaning |
|---|---|
| +0x00, +0x04 | start-record count, array (0x28 bytes each) |
| +0x08, +0x0C | **AI path** count, array (0x40 bytes each, vtable 0x2E12EC) |
| +0x10, +0x14 | **track path** count, array (0x3C bytes each, vtable 0x2E12FC) |
| +0x18..+0x47 | 6 "distance marks" {int id, float dist} (sub_EC1C0). In the data they are all 0, so unused. sub_36040 calls sub_2F2B0 when a rider's distance crosses one. |
| +0x48 | pointer to the loaded blob (paths point into it; nodes and events are not copied) |
| +0x4C | byte: the blob is owned (freed by sub_EBA50) |

**Blob parse:** sub_EC3D0 / sub_EC420 / sub_EC440 / sub_EC470.
- u32 magic 0x69696969 ("iiii"), read and ignored.
- AI paths: sub_EC120. Track paths: sub_EC330. Each path is read by
  sub_EB880.
- Marks: sub_EC1C0. Start records: sub_EC230.

**One path** (sub_EB880):
- u32 nChunks, then {u32 type, u32 size, data} per chunk. Each chunk goes to
  vfunc 0xC.
- u32 nNodes, u32 nEvents.
- vec3 start (+0x10), vec3 AABB min (+0x20), vec3 AABB max (+0x2C).
- Nodes (+0x1C), 16 bytes each: {unit direction xyz, segment length}. The
  points are rebuilt from the start point. sub_EB710 = total length = sum of
  the segment lengths.
- Events (+0x08, count +0x04), 16 bytes each: {type, int value, float from,
  float to}. sub_EAC90 maps the raw type to an index through table 0x314A08
  (21 entries). The stored type is that index.

The index-to-raw mapping:

| index | raw type | meaning |
|---|---|---|
| 0x10 | 0x6E | jump |
| 0x11 | 0x6F | speed |
| 0x12 | 0x70 | fork trigger (see below) |
| 0x13 | 0x71 | side hazard |
| 0x14 | 0x12C (300) | fork trigger (see below) |

The "type 0x10/0x11/0x13" in ai-rider-notes.md are therefore indices, not the
raw file values. Raw 300 events are point events (from == to), placed on
many paths.

**AI path extras** (vtable 0x2E12EC):
- Init sub_EAAF0: `+0x38 = 0x2E`, `+0x3C = 1`.
- Chunk handler sub_EAB00: chunk type 0x64 sets the **flags at +0x38**.
  Chunk type 0x65 sets **+0x3C**, the "proximity eligible" flag. sub_EBAC0
  ignores a path whose +0x3C is 0 when its last argument is 1.
- vfunc 0 = sub_EB510: event query.
- vfunc 1 = sub_EB7A0: "a fork event of index 0x12 or 0x14 lies in
  (prev, cur]".

**Track path extras** (vtable 0x2E12FC):
- Chunk type 0 sets the float **+0x38 = distance to the finish at the
  path's start** (sub_EC4E0).
- sub_36040: `base+0x530 = track[+0x38] - along(track)`.
- Track paths chain: for a connector, `fin == len`. For the path before
  it, `fin = len + next.fin`. For paths with no finish, `fin = -1`.

**Start record** (0x28 bytes, sub_EC230):
- +0 slot (rider index).
- +4 kind index: the raw file value -1/0/1 mapped through 0x31686C to 0/1/2.
- +8 position, +0x14 direction.
- +0x20 track path pointer, +0x24 AI path pointer. The file stores indices.
- sub_EBEF0(kind, slot) finds a record and **falls back to record 0** when
  none matches.
- Kind 1 (raw 0) = race grid lanes. sub_356A0 uses kind 1.
- Kind 2 (raw 1) = drop-in / checkpoint points. sub_23510, sub_25E90 and
  sub_25F80 use them. **Inferred**: respawn or free-ride drop-in.

### Flags at AI path +0x38 (decoded at 0x18C3C..0x18C8D, verified)

| bits | name | use in sub_18C20 |
|---|---|---|
| 0 | b0 | path needs E82 ("expert"). With E82 == 0 the score is 0.0 |
| 1 / 2 / 3 | b1 / b2 / b3 | allowed for path-preference mode E80 = 2 / 1 / 0 (sub_16D30). Weight = (4 - b1 - b2 - b3) * k, so more specific paths score higher. A disallowed path gets 0.0 |
| 4-6 | kind | 0 and 3 compare a speed term with sub_16EF0(level) |
| 7-9 | level | input to sub_16EF0 |
| 10+ | bonus | adds `bonus * 10` to the score |

- The default is 0x2E: b1 = b2 = b3 = 1, kind 2, allowed everywhere.
- E80 is set in sub_183A0. **Sub-mode [0x367F92] == 4 ("Rival Time
  Chall.") forces E80 = 0** (0x18461), and 5 forces E80 = 2.
- The pilot's shadow keeps the memset 0, so E80 = 0 and E82 = 0, the same as
  a rival.
- **There is no per-event mask and no "finish branch" flag.**

## 2. Loading per event / section (verified)

- The world is one file, `bam.big`, holding `bam.xdb` (index), `bam.xsb`
  (stream) and others.
- `bam.xsb` is a run of 0x8000-byte blocks with magic "CBXS" or "CEND", each
  followed by a RefPack (0x10FB) stream. The total unpacked size is
  152,627,355 bytes.
- Unpacked, it is a run of chunks: u8 type, u24 size, u32 id
  (`id = section | variant << 8`).
- **AIPATH = chunk type 0x0E.** "BxStream AIPATH" is the allocator tag
  (sub_20D6B0 at 0x20D76C).
- Dispatch: stream callback sub_20F090, jump-table case 14 (0x20F30D).
  It calls `sub_12B30(riderMgr = [[0x369534]+0x74]+0xC, a = id & 0xFF,
  b = id >> 8, data)`.

**sub_12B30 (verified):**
- `esi = sub_DFB30(a)` maps the section to an event-world index. Stations
  are 0x11..0x15; 0x16 and up are not loaded.
- Variant filter:
  - Stations (0x11..0x15):
    - load b == 1 if game mode [0x367F90] == 5 (time challenge) or
      [0x367F92] == 0xB;
    - load b == 2 if mode == 6 (points challenge);
    - load b == 0 otherwise.
  - Every other section: only b == 0.
- Load: sub_EBA50 frees the old arrays, then sub_EC420 parses the new blob.
  **The manager holds exactly one chunk's paths. Every load replaces them.**
- Then **every rider** gets `sub_356A0(rider, 0)` (rider list at
  mgr+0x28, count mgr+0x78).
- The unload handler sub_12C10 calls sub_EBA30, which is a bare `ret`. An
  unloaded section's paths stay active until the next load.

**sub_356A0(rider, reposition):**
- `rec = sub_EBEF0(1, rider+0x83C)`: the grid record for this rider index,
  or record 0.
- `base+0xA74 = rec.track`, `base+0xA78 = rec.aiPath`.
- Cursor caches `[a7c+0x14] = [a80+0x14] = -1`.
- `0x530 = 0x534 = track.fin - along`.
- `0x4F0 / 0x528 / 0x524 / 0x520` from sub_EAF70 on the AI path.
- `0x500` = the look-ahead point from sub_EB5B0 at along + 796.
- **So the "next section" is handed over when the next chunk streams in,
  not by proximity.** The rider is re-targeted to that chunk's grid path
  for its slot, wherever the rider is.
- What makes the streamer load a section (position, zone, portal) was
  **not traced**. Observed: a section loads ahead of the rider (ERA5 loaded
  while the rider was still upstream), but nothing new loaded while the
  rider sat in the ERA5 finish (run 3, 17 min).

**Event-table "xxxpath" names** (0x293F37.., 0x64-byte records) are only
used by sub_B7560 / sub_B81F0 / sub_BA310 to show or hide map objects by name
(sub_202EA0 + vfunc 0x28). **Inferred**: the MCOMM mountain map. They are
**not** the AI data. `kT_EventAllPeakRace` is UI text only (sub_C0BB0 and
sub_93AC0: event kind 8, where 6/7/8 = Pk1/Pk2/AllPeak race).

**Game-mode bytes (verified)** from tables 0x2FF100 (0x54 bytes per entry)
and 0x2FEE88:
- [0x367F92] = sub-mode:
  - 0 Race, 1 Slope Style, 2 Half Pipe, 3 Big Air;
  - 4 Rival Time Chall., 5 Rival Points Chall.;
  - 6/7/8 Time Chall. Peak 1/2/3;
  - 9/10/11 Points Chall. Peak 1/2/3;
  - 12 Free Ride, 13 Mission.
- [0x367F90] = that entry's mode: 0 race, 1 slopestyle, 3 halfpipe,
  2 big air, **5 time challenge**, 6 points challenge, 4 free ride.
- [0x367F91] = 0 World Circuit, 1 Quick Play, 2 Multiplayer.
- **Inferred**: the All Peak Race is mode 5 / sub-mode 4. Check
  [0x367F90] / [0x367F92] at runtime.

## 3. Path choice at runtime (verified)

Every frame, rider update sub_24D60 calls sub_36150 (track) and sub_36300
(AI path).

**sub_36300:**
- Nearest point on `a78` via the cursor (sub_EAF70). sub_35650 always
  returns 0, so the cursor path is always used.
- Sets 0x524 / 0x520 / 0x4F0 / 0x528, 0x500 = point at along + 200
  (sub_35600), 0x52C = heading.
- Then, only while `0x534 > 0`, it calls **sub_35B30** in three cases:
  1. off-line `0x528 > 500.0` ([0x284C90]) and frame % 60 == 0:
     `sub_35B30(0)`;
  2. else, `along >= len - 200` (near the end): **`sub_35B30(1)`**, which
     excludes the current path;
  3. else, a fork event (index 0x12/0x14) was crossed (vfunc 1):
     `sub_35B30(0)`.
- sub_36150 does the same for the track path with sub_358E0, which uses
  sub_EBC70.

**sub_35B30(base, excludeCurrent), the chooser:**
- `la = pos + vel * (796/|vel|)`.
- `n = sub_EBAC0(&la, out[6], 6, 0)`: **the 6 paths whose AABB
  (sub_EB390) is nearest to `la`**.
  - Paths whose box contains `la` (distance 0) go in first, in file order.
  - The rest fill up by box distance.
  - The output array is fixed at 6 (`[esp+0x44..0x5B]`; `[esp+0x5C]` is
    another local).
- Per candidate:
  - skip it if it is the current path and excludeCurrent is set;
  - `along = sub_EAD00(candidate, la)`; skip it if
    `along >= len(candidate) - 200` (near its own end);
  - `d = |la - point(along + 796)|^2 + |pos - nearest|^2`.
- Selection:
  - Human (base vfunc 0x20 = sub_118D0 = `[+0x844] == 0` is false): the
    lowest d.
  - Otherwise: the highest `vfunc 0x4C(candidate)`. The best score starts
    at -1.0, so a path that scores 0.0 still beats "none".
- If the best is the current path, nothing changes. If no candidate
  survives, **nothing changes and the rider stays on the current path.**
- Otherwise (tail 0x35D7C..0x35E02):
  - `a78 = best`;
  - `[a7c+0x14] = -1`;
  - sub_EAF70 refreshes 0x4F0 / 0x528 / 0x524;
  - sub_EB5B0 at +796 sets 0x500;
  - `0x520 = 0x524`.
- Callers: sub_36300, and sub_16450 (AI mode 2) as `sub_35B30(base, 0)`.

**Reset re-acquire:**
- sub_3BE50 calls sub_35E20.
- Same 6-nearest box search (sub_EC0F0, proximity flag), pure geometry.
- Skips paths near their end unless vfunc 0x1C.
- Same blind spot as sub_35B30.

## 4. The data for the All Peak route (verified from bam.xsb)

Section ids are `bam.xdb` indices:
- Stations: 1 A, 12 B, 18 C, 27 D, 36 E.
- Courses: 6 ABC1, 8 ARA1, 16 BRA2, 24 CRA3, 30 DBC2, 32 DRA4, 42 EBC3,
  45 ERA5, ...
- Connectors: X_YYYn / YYYn_X, e.g. 43 EBC3_E, 39 E_ERA5, 46 ERA5_C.

| chunk | paths | content |
|---|---|---|
| race/peak course v0 | 54-129 AI, 6-11 track, 7-14 starts | grid lanes, the whole course, finish lanes, **and** a path from the finish on to the next station. The tracks include both connectors. |
| connector v0 | 1-7 AI, 1 track | one leg |
| station v0 | free ride | track fin = -1 |
| station v1 | time challenge, loaded in mode 5 | tracks chain: entry connector -> station -> exit connector, `fin` = distance to the next course's start gate. E v1: tr1 134201 -> tr0 99749 -> tr2 50044 = E_ERA5 |
| station v2 | points challenge | A and D only |

Course and station chunks hold only v0 (stations also v1/v2). Nothing else
is selected by event, so the All Peak Race uses the normal race sets. The
distance-to-finish `+0x530` is **per chunk**, measured to that chunk's own
finish. It is not an All Peak total.

The observed line lengths match the data:

| observed | data | status |
|---|---|---|
| 3001 m | EBC3 tr0 fin = 300144 | exact |
| ~1015-1089 m | E v1 tr0 fin = 99749, rider still above its start | |
| ~3700-3970 m | ERA5 grid slot 0, tr0 fin = 355192, rider still in E_ERA5 | |
| ~697-732 m | D v1 tr0 fin = 69682 | |
| ~4197 m | | unclear; CRA3 grid tr0 = 338102 plus an offset? |

**Dead-end scan** over the route chunks EBC3, EBC3_E, E v1, E_ERA5, ERA5,
ERA5_C, C v1, C_CRA3, CRA3, CRA3_D, D v1, D_DRA4, DRA4, DRA4_A, A v1, A_ARA1,
ARA1, ARA1_B, B v1, B_BRA2, BRA2. A dead end is a path end where the
simulated sub_35B30 finds no candidate.
- Every dead end is the final exit of its chunk (it ends where the next
  chunk's paths start), except **one place: ERA5's finish.**
- EBC3: the finish leads on through ai8 -> ai11, which are 2 m apart, into
  E. That is why the pilot got past Peak 3 on its own.
- CRA3: the continuation ai2 starts at the lane ends and is in the
  candidate list. The pilot should pass.
- **ERA5:**
  - The seven finish lanes ai68 and ai73..ai78 end at the finish plane,
    z = 253127, at x -181.4k..-182.3k, y 32.2k..33.1k.
  - The continuation **ai4** (flags 0x2E, 11379 long) runs from
    (-185710, 29433, 253132) south-east to (-183879, 20340, 249899). It
    then feeds ai12, 57473 long, which ends at the C station start
    (-176227, -9897, 230550).
  - **No path ends at ai4's start.** The closest paths are the finish
    lanes, 41-55 m away.
  - At a lane's end, the 6-slot list is always lanes. All of them are near
    their end and get skipped.
  - **ai4 ranks 8th** by box distance, 23-50 m away, from 30 m before the
    lane end to the end itself. ai12 ranks 9th.
  - So the chooser keeps the lane, the look-ahead clamps to the lane end in
    the funnel, and the pilot rides into the fence. The AI reset
    (sub_35E20) has the same 6-slot blind spot.
- The ERA5 track tr3 (fin 55382) passes through the finish line at
  (-181771, 32383) and then turns back 55 m west-south-west to ai4 at
  (-184762, 27747). Whether that leg crosses the fence is unknown: there was
  no collision data.
- The ERA5 kind-2 record slot 0 (-182879, 26748, 252573) lies on ai4 (along
  3997, 1.5 m off). **Inferred**: the respawn / drop-in point past the
  finish.

Flags do not explain the failure. ai4 is 0x2E (allowed for E80 = 0 and
E82 = 0), and a human-style chooser would also take it if it were offered.
The cause is the 6-candidate cap.

## 5. Answers to the four questions

1. **Loading.** The stream chunk type 0x0E is parsed by sub_12B30 ->
   sub_EC420 into manager 0x371C98. The object layout is in section 1. The
   "<x>path" names are map UI, not AI data.
2. **Assignment.**
   - At a chunk load: sub_356A0 assigns the grid record for the rider's
     slot.
   - Per frame: sub_36300 calls sub_35B30 near a path's end, on fork events
     (index 0x12/0x14), and once a second when more than 5 m off the line.
   - Choice: the 6 nearest boxes. Humans take the lowest geometric d; AIs
     take the highest vfunc 0x4C score.
   - Reset: sub_35E20 re-acquires by geometry.
   - There is no PATHACTION_BRANCHTO / "intersect info" in this path code.
     Those strings belong to other systems (sub_18C340 is a scripted event
     path; sub_243B0 is debug).
3. **All Peak.** No dedicated set, and kT_EventAllPeakRace is UI only.
   - In mode 5 the stations load their v1 variant, which links one peak's
     exit to the next course's start (track distances chain).
   - Courses load their normal v0 race set.
   - No per-event path mask exists. Flags only gate AI scoring, and a 0.0
     score can still win.
   - A human chooser ignores flags (it uses geometry). That is not the
     cause here.
4. **What would make player 1 continue (inferred, needs a test):**
   - a) **Widen the search for player 1.** When sub_35B30 ends with no
     choice (edi == 0 at 0x35D74), redo the same loop over **all** AI paths
     (count [0x371CA0], array [0x371CA4], stride 0x40): same
     `len - 200` skip, same d. Then apply the 0x35D7C..0x35E02 tail.
     - For ERA5 this picks ai4 at any lane end.
     - The stack array cannot just take `push 8`; it holds only 6.
     - Doing the same for the reset path (sub_35E20) also helps.
   - b) **Switch before the funnel.** If ai4 is behind the fence as seen
     from the lane end, re-target earlier. For example: while on a dead-end
     path (no other path starts within ~10 m of its end), run (a) once the
     remaining length is under ~60 m, or once a path not in the 6-list has
     a nearer point than the current one.
     - Specific fallback: in chunk section 45 (ERA5), on lanes
       68/73/74/75/76/77/78 (manager index = file index), set
       `a78 = [0x371CA4] + 4 * 0x40` with the tail above.
   - c) No flag, mask or other set to choose: the data has none. sub_18C20
     scoring for player 1 (already done) does not help, because the cap
     comes first.
   - d) Optional: steer on the track path (`a74`) in the gap; ERA5 tr3 runs
     on to ai4.

## 6. How the data was decoded (to redo it)

1. Unpack `bam.big`: BIGF entries hold a big-endian offset, a big-endian
   size and a name. `bam.xsb` is at 0x8680, size 0x5F10000.
2. For each 0x8000-byte block: 4-byte magic (CBXS / CEND), u32 0x8000, then
   RefPack.
3. Concatenate the unpacked blocks.
4. Walk the chunks: u8 type, u24 size, u32 id.
5. AIPATH = type 0x0E. The data starts with "iiii". Parse it as in section
   1.
6. The xdb records are 0x58 bytes from offset 0x50; index = section id.
   The stations are named "A".."E".

50 AIPATH chunks were found, 1214 AI paths in all.
