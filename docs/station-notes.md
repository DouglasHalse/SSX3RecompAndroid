# The station id behind a lodge / transport gate (`station_name()` fix)

Static analysis of the SSX 3 XBE for the station identity the port's
`station_name()` wants (`src/ssx3_overrides.c`). No builds, no runs. All
addresses are guest VAs; `established` = read off instructions or the XBE's
data, `inference` = a reading of the code's shape and said so.

## 0. Answer

- **`0x17` is not a station.** It is the "no current ride/station" sentinel
  that the phase-14 object's constructor (`sub_000D58C0`, 0x000D58DD) and
  enter (`sub_000D58F0`, 0x000D594C) write into `[phase14obj+0x18]`. The
  track/station table has 23 rows, ids `0x00..0x16`; `0x17` is one past the
  last row (`0x16` Debug Track) and reading row `0x17` lands in the world
  resource-name table (id 0, empty name). The port's
  `case 0x17: "Green Base Station"` names the wrong row: Green Base
  Station is row **`0x11`** (17 decimal).
- **The current place the game itself uses is the global `[0x00367F88]`**
  ("current track id", returned by `sub_0004FD70`): `0x00..0x10` = the 17
  runs, `0x11..0x15` = the five stations, `0x16` Debug Track. At a gate
  prompt it holds the station id: the transport branch of `sub_000D5A60`
  tests that row's id `>= 0x11`, the phase-10 enter saves it as "the
  station the player is at" when the row's `+0x58` flag is set, and the
  frontend lodge screen picks its `kT_TITLELodgePeak*` title from that saved
  value.
- The same id is mirrored in the ingame **world object** at
  `[[0x369534]+0x74]+0x78` field `+0x1B8` while an area is loaded, and
  `[0x367F88]` is updated from it when the station's world sections finish
  loading (`sub_000DFA70`, 0x000DFA98).
- There is no per-gate object in the world: `sub_000D5A60` is the tick of
  the one phase-14 object (inline at `ingame state + 0x1AC`). Gates are
  script triggers: the world script calls WScript native 0x44
  (`sub_00158170` → `sub_00157070`), whose action 4 requests phase 14 with
  arg 0 (lodge) and action 3 phase 14 with arg 2 (transport map).
- **Port change**: stop reading `[o+0x18]`; read `MEM32(0x00367F88)` in the
  `sub_000C4C20` wrapper (or `sub_000D5A60`'s), check the row's `+0x58`
  flag, and print the name from the XBE row (or a 5-entry embed). Code in
  section 7.

## 1. The track/station table at 0x002FE0D8 (established)

23 rows of `0x64` bytes, `id 0..0x16`; row base = `0x002FE0D8 + id*0x64`.

| off | type | meaning | evidence |
|---|---|---|---|
| +0x00 | u32 | row id (== index) | `sub_0004FD60` returns base, `sub_000D5A60` reads `[eax]` as the id; `sub_0004FE00` returns `[rec+0]` |
| +0x04 | char[0x30] | name, ASCII (`Snow Jam`, `Green Base Station`, …) | inline bytes; `sub_0004FCF0` copies a string to `+4` |
| +0x34 | char[0x10] | course/section code (`ARA1`, …, `A`..`E` for stations, `dbg`) | inline bytes; `sub_0004FCF0` → `+0x34` |
| +0x44 | char[0x10] | world archive tag (`BAM`, Debug `DBG`) | inline bytes; `sub_0004FCF0` → `+0x44` |
| +0x54 | u32 | classifier 0..2 (for the station rows it matches the lodge-title Peak 1/2/3; for runs not identified) | `sub_0004FDE0` returns `[0x2FE12C + id*0x64]` = `[rec+0x54]` |
| +0x58 | u32 | **is_station** (1 for rows 0x11..0x15) | `sub_0004FDF0(id)` = `[0x2FE130 + id*0x64]` = `[rec+0x58]`; tested `== 1` in `sub_000D4FB0` 0x000D5086 |
| +0x5C | u32 | key used by `sub_0004FE00` (0..4,6..22,-1; 5 unused) | `sub_0004FE00` scans `0x2FE134` by 0x64 to `0x2FEA30` |

Accessors: `sub_0004FD60()` → row for `[0x367F88]` (base);
`sub_0004FD90()` → base+0x24; `sub_0004FDE0()` → `[rec+0x54]`;
`sub_0004FD70()` → `[0x367F88]`; `sub_0004FDF0(id)` → `[rec+0x58]`;
`sub_0004FE00(key)` → row id whose `+0x5C == key`, else `0x16`.

The table (name / code / +0x54 / is_station / +0x5C):

| id | name | code | +0x54 | is_station | +0x5C |
|---|---|---|---|---|---|
| 0x00 | Snow Jam | ARA1 | 0 | 0 | 0 |
| 0x01 | Metro-City | BRA2 | 0 | 0 | 1 |
| 0x02 | Ruthless Ridge | CRA3 | 1 | 0 | 2 |
| 0x03 | Intimidator | DRA4 | 1 | 0 | 3 |
| 0x04 | Gravitude | ERA5 | 2 | 0 | 4 |
| 0x05 | R&B | ASS1 | 0 | 0 | 6 |
| 0x06 | Style Mile | DSS2 | 1 | 0 | 7 |
| 0x07 | Kick Doubt | ESS3 | 2 | 0 | 8 |
| 0x08 | Crow's Nest | ABA1 | 0 | 0 | 9 |
| 0x09 | Launch Time | CBA2 | 1 | 0 | 10 |
| 0x0A | Much-2-Much | EBA3 | 2 | 0 | 11 |
| 0x0B | The Junction | BHP1 | 0 | 0 | 12 |
| 0x0C | Schizophrenia | CHP2 | 1 | 0 | 13 |
| 0x0D | Perpendiculous | EHP3 | 2 | 0 | 14 |
| 0x0E | Happiness | ABC1 | 0 | 0 | 15 |
| 0x0F | Ruthless | DBC2 | 1 | 0 | 16 |
| 0x10 | The Throne | EBC3 | 2 | 0 | 17 |
| **0x11** | **Green Base Station** | A | 0 | **1** | 18 |
| **0x12** | **Blue Base Station** | B | 0 | **1** | 19 |
| **0x13** | **Yellow Mid Station** | C | 1 | **1** | 20 |
| **0x14** | **Red Mid Station** | D | 1 | **1** | 21 |
| **0x15** | **Black Top Station** | E | 2 | **1** | 22 |
| 0x16 | Debug Track | dbg | 0 | 0 | -1 |

Row 0x17: `0x002FE9D4` is the first row of the world resource table
(`ARA1` at +4) — reading it as a track row gives id 0, empty name, code
`\x02`. Confirms 0x17 is out of range (established).

## 2. The five stations and their world data (established)

The station world table is at `0x00312DE4`, stride `0x28`, indexed by the
**same id** (0..0x16): `{count(+0x00), first(+0x04), 43(+0x08), list[count]
(+0x0C..)}` (`sub_000E0250` / `sub_000E0370`: `edi = id*0x28`,
`[edi+0x312de4]` count, `[edi+0x312de8]` first, `[edi+0x312dec]` = 43,
list at `[edi+0x312df0]`). "first" is the area's skybox resource
(44..48 = `ASKY`..`ESKY`; inference from the names, the code only loads
it). The list entries index the 50-entry world
resource table at `0x00312AC4` (0x10-byte state entries) whose names are at
`0x002FE9DC` (0x18-byte rows: name[0x14], u32 category, u32 index;
`sub_0004FE50(id)`).

Resource names: 0..16 = run sections (`ARA1`..`EBC3`, ids equal the run
ids), 17..21 = the five station sections `A`..`E`, 22..42 = connectors
(`EBC3_E`, `E_ERA5`, …, `B_BHP1`), 43 = `TRANSP`, 44..48 = `ASKY`..`ESKY`,
49 = `dbg`.

| id | station | code | row+0x54 | sky (res) | second (res) | world sections (res ids) | section names |
|---|---|---|---|---|---|---|---|
| 0x11 | Green Base Station | A | 0 | 44 ASKY | 43 TRANSP | 17, 37, 38, 39, 35, 36 | A, A_ARA1, A_ASS1, A_ABA1, DRA4_A, ABC1_A |
| 0x12 | Blue Base Station | B | 0 | 45 BSKY | 43 | 18, 41, 42, 40 | B, B_BRA2, B_BHP1, ARA1_B |
| 0x13 | Yellow Mid Station | C | 1 | 46 CSKY | 43 | 19, 28, 29, 30, 27 | C, C_CRA3, C_CHP2, C_CBA2, ERA5_C |
| 0x14 | Red Mid Station | D | 1 | 47 DSKY | 43 | 20, 33, 34, 31, 32 | D, D_DRA4, D_DSS2, CRA3_D, DBC2_D |
| 0x15 | Black Top Station | E | 2 | 48 ESKY | 43 | 21, 23, 24, 25, 26, 22 | E, E_ERA5, E_ESS3, E_EHP3, E_EBA3, EBC3_E |

(`sub_000E0250` loads: every resource state reset (`sub_000E0120`, skips
0x2B and 0x2C..0x30), then `sub_000E0000` for the list, the sky and 43;
`sub_000E0370` unloads the same set through `sub_000E0060` and sets
`world+0x1BC = 1`.)

The world data (`data/worlds/bam.big` → `bam.xdb`) places the five lodge
buildings as models `mdl_A_lodge_1000`, `mdl_B_lodge_0`, `mdl_C_lodge_1000`,
`mdl_D_lodge_1000`, `mdl_E_lodge_1000` (plus `mdl_<A..E>_NIS_Lodge_0`) —
geometry only; no station id/name/gate record lives in the world data.

**Lodge title per station (established).** When the ingame state enters
phase 10 (`sub_000D4FB0`) it saves `[0x367F88]` into the player's state via
`sub_00051B40(player, 0, id)` **only if** `sub_0004FDF0(id) == 1`
(`[rec+0x58]`, the is_station flag): 0x000D5079..0x000D50A6. The lodge
screen (frontend screen 0x27, vtable 0x2938C0, ctor `sub_000B4350`) reads it
back with `sub_00051B00(player, 0)` and maps `id - 0x11` through the jump
table at 0x000B45F0 (sub_000B4470, 0x000B45A1..0x000B45DF):

| station id | title text key | string VA |
|---|---|---|
| 0x11, 0x12 | `kT_TITLELodgePeak1` | 0x00293950 |
| 0x13, 0x14 | `kT_TITLELodgePeak2` | 0x0029393C |
| 0x15 (and anything else) | `kT_TITLELodgePeak3` | 0x00293928 |

So the game's own station→peak mapping is 0x11/0x12 → Peak 1,
0x13/0x14 → Peak 2, 0x15 → Peak 3.

## 3. The current-place fields

| field | meaning | evidence |
|---|---|---|
| `[0x00367F88]` (u32) | **current track/station id** (0..0x16) | `sub_0004FD70`: `mov eax,[0x367F88]; ret`; every table access goes through `sub_0004FD60`/`4FD90`/`4FDE0`; `sub_0004FDF0(id)`/`sub_0004FE00` take it |
| `[[0x369534]+0x74]+0x78` = ingame `state+0x78` (world object) | the station/world loader object | `sub_000E0490` runs on it; `sub_000DFCF0` resets it |
| `world+0x1B8` (u32) | id the world object is loading / has loaded | written by `sub_000E0250` 0x000E02EB and `sub_000E0370` 0x000E040B (arg 1 = the id); reset to `0x16` by `sub_000DFCF0` 0x000DFDE2; read by `sub_000DFA70`/`DF900`/`D3F40`/`D4B50`/`D4FB0`/`D5E30` |
| `world+0x1BC` (byte) | 0 = this request is a load, 1 = unload | `sub_000E0250` 0x000E02F1 / `sub_000E0370` 0x000E0411 |
| `world+0x1B0/+0x1B4` | loader poller state / group | `sub_000E0490`; `sub_000DF890` |
| `world+0x1C4` (byte) | transport-arrival flag (read by `sub_000D5E30` to relaunch `sub_000E0370`) | set in `sub_000D5A60` 0x000D5AF7; read at `sub_000D5E45` |
| `world+0x1A4` (byte) | another loader flag (script native action 5 sets it) | `sub_0015710E`, `sub_000CC29B` |
| `world+0x1AC` | back-pointer to the ingame state | `sub_000DFA70` 0x000DFA75, `sub_000DFF10` 0x000DFF56, 0x000CC041 |
| `[0x00302164]` (u32) | "selected track id for a ride" (event start; saved in the player state at +0xC5C) | writers: `sub_000BCBC0` 0x000BCE3E/0x000BCE97/0x000BD11C, `sub_000C68F0` 0x000C6B0D, `sub_000B5E60`; save pair in `sub_0004F690`/`sub_0004F990` |
| `[0x00302160]` (byte) | "has a current track id" flag saved with 0x302164 | `sub_000DFA70` 0x000DFA9E, save/load in `sub_0004F690`/`sub_0004F990` |
| `[0x00367F88]` readers at a gate | `sub_000D5A60` state 0 kind 2 compares the current row's id with `0x11` (0x000D5C8E); state 1 compares the row id with `[phase14obj+0x18]` (0x000D5B71); screen 0x21 confirm copies the row id into `+0x18` (0x000BD24F/0x000BD258) | established |

How `[0x367F88]` and `world+0x1B8` relate (established): the script native
`sub_00157070` action 0/2 calls `sub_000E0250` / `sub_000E0370` with the
station/run id, which writes `world+0x1B8`; the loader poller `sub_000E0490`
when the set is ready calls `sub_000DFA70`, which copies `world+0x1B8` into
`[0x367F88]` (0x000DFA92/0x000DFA98), sets `[0x302160]=1`, requests phase 11
and re-enters phase 10. So during normal play both hold the station id at a
gate; `[0x367F88]` is the one the game's gate code and the lodge save
actually read.

## 4. The phase-14 object: what `+0x18` really is (established)

`state+0x1AC` (phase 14; vtable `0x29A8F4` = dtor `0x0D66D0`, stubs
`0x0C9920/9930/9940`, enter `0x0D58F0` at +0x10, tick `0x0D5A60` at +0x14,
leave `0x0C9970`, `0x0C9980`, `0x0C9990`). The only xrefs to `0x0D58F0` and
`0x0D5A60` in the image are vtable slots `0x29A904` and `0x29A908`; the
only call site is `sub_000CABD0` through that vtable (tick: 0x000CAC17;
enter: 0x000CAF31 with `arg = state+0x20C`, set by `sub_000CAFC0`).

| field | value at a station prompt | evidence |
|---|---|---|
| +0x10 | state machine: 0 = rider at gate (opens the prompt), 1 = prompt up, 2 = answered / second stage, 3 = done | `sub_000D5A60` 0x000D5A64 dispatch; 0x000D5C6A/0x000D5CDB set 1; 0x000D5C08 sets 2; 0x000D5BAA sets 3 |
| +0x14 | **kind = enter arg**: 0 lodge (screen 0x1F), 1 ride/event (no prompt), 2 transport (screen 0x21) | `sub_000D58F0` 0x000D5943; `sub_000D5A60` 0x000D5C3C (0x1F), 0x000D5C74 (kind==2), 0x000D5CDB (kind 1) |
| +0x0C | "answered" flag (screens set it; enter sets it for arg 1) | `sub_000B58C0` 0x000B58E8, `sub_000BCBC0` 0x000BCE67/0x000BD157/0x000BD24B, `sub_000C13D0` 0x000C13FA; enter 0x000D5956 |
| +0x1C | confirm toggle for the in-gate input path | `sub_000D5ACC`/`0x000D5AE7` |
| **+0x18** | **track/station id for a ride; `0x17` sentinel otherwise** | see below |

Writers of `[phaseobj+0x18]` (complete set found):

1. `sub_000D58C0` (ctor): `0x17` — 0x000D58DD.
2. `sub_000D58F0` (enter): `0x17` always (0x000D594C); if **arg == 1**
   (0x000D593D) also copies `[0x302164]` over it (0x000D5965/0x000D596A)
   and sets `+0xC = 1`.
3. `sub_000BCBC0` (event-select/start flow):
   - 0x000BCE6D..0x000BCE97: if `state+0x204 == 0xE` (phase 14 current),
     `[phaseobj+0x18] = [event record +0x98]` (the event's track id) and
     `[0x302164]` = same.
   - 0x000BD151..0x000BD161: same, other branch.
   - 0x000BD225..0x000BD258 (the transport-map confirm popup's Yes
     handler): if `[0x368AC8] == 3` and `[0x368AD0] == 0`, sets
     `[phaseobj+0xC] = 1` and **`[phaseobj+0x18] = *sub_0004FD60()` = the
     current row's id** (established).

So `+0x18` is `0x17` for both prompt kinds (0 and 2) until the confirm
handler in 3. overwrites it for the transport map. `+0x18` is **not** the
station id at prompt time. In the sibling class at `state+0x14C` (phase 10,
vtable 0x29A8D0, ctor `sub_000D4A00`) `+0x18` is a step counter
(`sub_000D4B50` 0x000D4B5A..0x000D4B65), so `+0x18` is not a stable "id"
field across the phase objects either.

What `0x17` is: one past the last track row (0x16 Debug Track). The
phase-14 tick treats it as "id matches nothing": the `+0x18 == current row
id` test in state 1 (0x000D5BA0) is false while `+0x18 == 0x17`, and
`sub_000E0250(world, 0x17, 7)` would index the station table out of range
(row 0x17 = the map-group table at 0x31317C, garbage). The state-2 branch
that calls `sub_000E0250(world, [esi+0x18], 7)` (0x000D5B0E) is the ride
entry path (kind 1, `+0x18` = `[0x302164]`); normal transport confirm goes
through the state-1 equal branch → request phase 15 (0x000D5BD3).

## 5. The prompts, their text, and what they say (established)

Both prompts are opened from `sub_000D5A60` state 0 (`sub_000C4C20(type)`):
`0x1F` for kind 0 at 0x000D5C3C, `0x21` for kind 2 at 0x000D5CAB.

**Screen 0x1F — lodge prompt.** 0x50-byte object, vtable `0x298650`
(alloc 0x50 at 0x000C5456, vtable at 0x000C5479). Its setup method
`0x000B5800` (vtable +0x0C) looks up the UI layout/text key
**`98enterlodge`** (0x00293C38, 0x000B5809) via `sub_001AAEE0` (hash) +
`sub_002020F0` (make layout); buttons are the `yes`/`no` keys (0x000B5840,
0x002894AC / 0x0028B87C). The Yes handler `sub_000B58C0` (0x000B5936) sets
`[0x0036843C] = 0x27` and leaves ingame (`sub_000CBA80(state, 0)`) →
frontend opens screen 0x27 (lodge). The prompt text is generic ("enter the
lodge?"): it does **not** name the station.

**Screen 0x21 — transport map.** 0x174-byte object, vtable `0x298788`
(alloc 0x174 at 0x000C54E3, vtable at 0x000C5515, sub-object ctor
`sub_000B5F40` at 0x000C551B). It is the mountain map / peak-select screen
class reused in-game: `sub_000BC110` init (`MapPic`, `sub_000B65B0`
confirm popup: `ConfirmPopup` 0x29544C, `ConfirmMenu` 0x295440,
`kT_BTNOK` 0x2953B4, `kT_MAPTransArea` 0x2953F4,
`kT_OVRCMNGoPeakNow` 0x295404, `P2_TransportNow` 0x295418), map text
`P%dyou are here` 0x295368, layout key `Map` 0x0028B608 in `sub_000BC990`.
Its state globals are `[0x368AC8]` (mode), `[0x368ACC]`, `[0x368AD0]`
(selected map area), `[0x368AD4]`, `[0x368AD8]`; `sub_000D5A60` sets
`[0x368AC8]` = 3 when the current track row is a station (`id >= 0x11`) and
`[0x367F90] == 4`, else 4 (0x000D5C8E..0x000D5CA5). Confirm handler
`sub_000BCBC0` message 6 (0x000BD20B) → 0x000BD225 as in §4.

**Where text comes from.** Key names are ASCII in the XBE (`98enterlodge`,
`yes`, `Map`, `P2_TransportNow`, …); `sub_001AAEE0` → `sub_001AAEA0` hashes
the key (shift-4/add/xor-23 rotate, 32-bit) and the UI layer
(`sub_002020F0`, `sub_00202B50`, `sub_00202EA0`) resolves the hash against
the UI layouts (`data/ui/fe.lui` = `IYF` binary) and the localisation
archives (inference that the `.lui`/`.loc` lookup uses the same key hash —
the loader was not traced). `data/locale/feamer.loc` (and fefren/fegrmn/
fespan, ovamer, …) is
a binary hash table: `LOCH {0x14, 0, 1, 0x140C}` at 0, `LOCT` at 0x14
(entry size 0x10), `LOCLD` at 0x140C (count + offset table, then the text
data). None of the locale files contain plain ASCII text (only 3 ASCII runs
in the whole 45 KB file: the tags), so the English prompt strings cannot be
read statically out of the XBE — and they would not help anyway: both
prompts are generic. The station *names* are not in the .loc path here:
they are the ASCII strings in the XBE track table (§1), English in this PAL
build.

## 6. The gate trigger path (code established, script call sites inference)

`sub_000D5A60` has no direct callers (manifest `called_by = []`): it is
reached only through phase 14's vtable when phase 14 is current. The gates
are script events. In the WScript native table at `0x003319F0`:

- native **0x44** = `sub_00158170` (0x00158170): reads 3 script args,
  calls `sub_00157070(a1, a2, a3)`.
- native **0x43** = `sub_00157F90` (0x00157F90): calls `sub_000DF900(world,
  arg)` (uses `[world+0x1B8]`).

`sub_00157070`:

| a2 | action | evidence |
|---|---|---|
| 0 | `sub_000E0250(world, id, a3)` — load track/station `id` (row lookup: `sub_0004FE00(a1)`) | jump table 0x00157118 → 0x001570BE |
| 1 | no-op (ret) | → 0x00157115 |
| 2 | `sub_000E0370(world, id, a3)` — unload/leave `id` | → 0x001570CA |
| 3 | `sub_000CAFC0(state, 0xE, 2, 0)` — **phase 14 arg 2 = transport map/prompt**; then `sub_000FD470` + `sub_00119CD0` | → 0x001570D6..0x001570F3 |
| 4 | `sub_000CAFC0(state, 0xE, 0, 0)` — **phase 14 arg 0 = lodge prompt** | → 0x001570F8..0x00157106 |
| 5 | `byte [world+0x1A4] = 1` | → 0x0015710E |
| >5 | return | 0x001570B5 |

`a1` → `sub_0004FE00`: row whose `+0x5C == a1` → row id (fallback 0x16).
`a3` → `[0x32F34C + a3*4]` (0..7), passed as `sub_000E0250`/`0370` arg 2
(7 selects the `0x31317C[id]` remap inside `sub_000E0250`/`0370`).
Note the lodge/transport actions **do not pass the id to the prompt**; the
prompt uses the current place state (`world+0x1B8` / `[0x367F88]`) that the
earlier action-0/action-2 calls set. The script bytecode that issues these
calls is in `data/scripts/scdat.big` (BIGF archive of numbered script
archives, strings include `transport\lodge_arr3` etc.) and was **not**
decoded here: the mapping of script call sites to actions is inference from
the native's code.

## 7. Recommended port change

Replace the one-entry `station_name()` table and stop reading `[o+0x18]`.

```c
/* Track/station table in the XBE image (guest .rdata, ASCII names), see
 * docs/station-notes.md: 23 rows of 0x64 bytes, id 0..0x16. */
#define TRACK_TABLE 0x002FE0D8u
#define TRACK_SZ    0x64u
#define TRACK_N     0x17u          /* ids 0..0x16; 0x17 = sentinel */

/* The game's current track/station id: sub_0004FD70() = [0x367F88]. */
static uint32_t current_station(void)
{
    uint32_t id = MEM32(0x00367F88u);
    if (id >= TRACK_N) return 0xFFFFFFFFu;
    if (!MEM32(TRACK_TABLE + id * TRACK_SZ + 0x58u))   /* is_station */
        return 0xFFFFFFFFu;
    return id;
}

static const char *station_name(uint32_t id)
{
    static char buf[40];
    if (id >= TRACK_N) {
        snprintf(buf, sizeof buf, "no station (id 0x%X)", id);
        return buf;
    }
    /* row+4 is the ASCII name inside the guest image */
    snprintf(buf, sizeof buf, "%s", (const char *)XBOX_PTR(TRACK_TABLE + id * TRACK_SZ + 4u));
    return buf;
}
```

- In the `sub_000C4C20` wrapper (the prompt log), call
  `station_name(current_station())`; the `sub_000D5A60` wrapper's
  `s_station_id = MEM32(o+0x18)` can be dropped (it is 0x17 at the prompt
  and only becomes real for the transport-map confirm / a ride).
- If touching guest strings is unwanted, embed the five names from §1
  (`0x11` Green Base Station, `0x12` Blue Base Station, `0x13` Yellow Mid
  Station, `0x14` Red Mid Station, `0x15` Black Top Station) and key
  `switch (id)` on `0x11..0x15`; keep the `+0x58` check so a wrong id is
  logged as such rather than named.
- Alternative source: `state = MEM32(0x003694BC)` (or
  `MEM32(MEM32(0x00369534)+0x74)`), `world = MEM32(state+0x78)`,
  `id = MEM32(world+0x1B8)`. It agrees with `[0x367F88]` once the area has
  loaded and is the value the loader writes first; `[0x367F88]` is the one
  the game's gate code reads (and what the transport-map confirm copies
  into `+0x18`), so it is the first choice.
- Don't use `[phase14obj+0x18]` for the station.

## 8. Corrections for `docs/ingame-state-notes.md`

That file lives on the `docs/ingame-state-notes` branch (not in this
branch); corrections to make there:

- §4, phase 10 row: "blk1: D58F0 / D5A60" is wrong. The phase-10 vtable
  (`0x29A8D0`, set at 0x000D4A0F) has 9 slots (`0D66B0, D4A30, D4B50,
  D4F70, D4FB0, D5170, D51C0, D4FA0, 0C9990`); `0D58F0`/`0D5A60` occur only
  at `0x29A904`/`0x29A908` = phase 14's vtable `0x29A8F4` slots +0x10/+0x14.
  Phase 10 does not implement the station-gate interface.
- §4, phase 14 row/note: `+0x18` is not "station id" in general: ctor and
  enter write `0x17` (one past the 23-row table at `0x2FE0D8`); enter arg 1
  overwrites it with `[0x302164]`, and the event/transport-map confirm
  handlers in `sub_000BCBC0` overwrite it with the event's track id or the
  current row id. At a lodge/transport prompt it is `0x17`.
- §9 "Which field carries the station id": resolved — `[0x367F88]`
  (`sub_0004FD70`), with `world+0x1B8` (`[[0x369534]+0x74]+0x78`) as the
  loader's copy. `0x17` in the port's `station_name()` is a sentinel, not
  Green Base Station (that is `0x11`).

## 9. Ruled out / not established

- `[phase14obj+0x18]` as the station at a gate: established false for both
  prompt kinds (always the `0x17` sentinel unless overwritten at confirm).
- Per-gate world objects for `sub_000D5A60`: not present — single phase-14
  object; no direct callers; the world data only has the lodge models.
- `state+0x48` text table: `state+0x48` is the in-game screen manager; the
  prompt strings go through hashed UI keys into the `.lui`/`.loc` archives.
- Prompt text carrying the station name: not found — `98enterlodge` and the
  map texts are generic.
- The WScript call sites that issue native 0x44 actions 3/4: not decoded
  (script bytecode in `scdat.big`).
- Whether `sub_000E0250(world, 0x17, 7)` (state 2 of `sub_000D5A60`) is ever
  reached with the sentinel: the station table has no row 0x17, so reaching
  it would load a garbage section set; the transport confirm sets `+0x18`
  first and takes the state-1 branch to phase 15.
