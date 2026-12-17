# The in-game state: phases, `state+0xA8`, modal screens, widescreen (#51)

Static reverse engineering of the ingame app state (vtable `0x00299D7C`) for
issue #51 ("stutter with the picture shifting between 4:3 and widescreen").
No builds, no runs: everything below comes from the byte-exact disassembly in
`decomp/asm/` (main checkout), `decomp/manifest.json` and the XBE's raw
bytes. Addresses are guest VAs. "established" = read directly off the
instructions; "inference" = a reading of the code's shape and marked so.

## 1. Summary

- **`state+0xA8` is not a phase.** It is a *count of gameplay ticks since the
  last rendered frame*: incremented once per tick in `sub_000CBC00`
  (0x000CBDC1), read as `count / 60.0f` seconds at the head of both render
  paths and zeroed there (`sub_000D3880` 0x000D3E51 / 0x000D3E81,
  `sub_000D30E0` 0x000D33D4 / 0x000D3405), and zeroed by the state
  constructor (0x000CD08B). The values `game_state.c` recorded (5 at the
  briefing, 8..0xC in a race) are 60 / FPS: 12 FPS and 5-7.5 FPS, the
  software-rasteriser era. At a locked 60 FPS it reads 1.
- **The real phase is `state+0x204`** (0 = none, 1..16), object pointer at
  `state+0x1F0` (16 inline objects at `state+0xAC` .. `state+0x1DC`), previous
  index `+0x208`, requested next `+0x200`, enter argument `+0x20C`.
  `sub_000CAFC0(state, phase, arg, now)` requests a switch, `sub_000CABD0`
  applies it. Entering the state requests phase 10 (`0xA`). Phase 14 is the
  station-gate ("riding") state machine (`sub_000D5A60` is its tick); phase
  10 carries the same gate interface as a secondary block; phase 11 is the
  world-stream load (`sub_000D5E30`); phase 6 is the leave/forward phase.
  Phases 1-5, 7-9, 12-16 are listed with what is known and not (section 4).
- **The app state does not drop mid-race.** `app+4` is written only at
  0x001AD932 (`= app+8`) and 0x001AD989 (`= 0`); `app+8` only by
  `sub_001AD5E0`. Pause is in-game screen type 5 (vtable `0x2981D8`,
  `sub_000C6080`); the briefings, results and replay are phases or in-game
  screens of the *same* ingame state. Only event exit (`sub_000CBA80` ->
  event_exit `0x29AD64`) and restart (`->` event_enter `0x29AD48`) change the
  state. A shape flip at pause/results/replay is therefore the port's own
  heuristic.
- **The game keeps an authoritative modal-screen list.** The ingame screen
  manager `mgr = [state+0x48]` holds the modal screens (`sub_000C4C20(type)`)
  in the container at `mgr+0x18` (list anchor `mgr+0x24`); the HUD
  (`0x00293000`) is added once by the constructor to the *other* list
  (`sub_00203E50`). `sub_00204300(mgr+0x18)` returns the screen with bit
  `0x20` of byte `[scr+0x1C]` set; a screen's type is at `scr+0x4C`.
  `ssx3_FullScreenPanelUp()` can read that list instead of whitelisting
  vtables.
- **One camera aspect place.** `sub_001EAB40` (renderer vtable +0x64)
  computes the aspect from the viewport and the game's display mode
  (`renderer+0x16C0`: 0 = 4:3, 1 = 16:9, 2 = Anamorphic; factor at +0x16CC)
  and calls D3DX `PerspectiveFovLH` `sub_0024EA13` — the only call site in
  the image (0x001EACA0). No 640/480 constant is involved.

## 2. Function and field reference

| VA / field | Role | Evidence |
|---|---|---|
| `[0x3A930C]` -> `0x00369550` | app object (ctor `sub_001AD580`; vtable `0x2DDE64`, set by `sub_000E0AC0`) | `sub_001AD5B7` |
| `app+0x04` | current state object; only writes 0x001AD932 (`= app+8`), 0x001AD989 (`= 0`) | `sub_001AD880` |
| `app+0x08` | pending next state; only write `sub_001AD5E0` (0x001AD5E4) | `sub_001AD5E0` |
| `app+0x0C` | frame-pacer object (`sub_001AD6F0`, via `sub_001AD870`) | `sub_001ADAD5` |
| `app+0x20` / `+0x24` | update counter / cap 12 updates per frame | `sub_001AD580` (`[eax+0x24] = 0xC`) |
| `app+0x28` | game speed 1.0 | `sub_001AD5A3` |
| `app+0x38` | 30 Hz render flag (the port's FPS30 wrapper clears it) | `sub_001AD880` 0x001ADA01 |
| `app+0x3C` | frame-timing object (`sub_001AD740/760`) | `sub_000CC9D0` 0x000CC9EF |
| `app+0x5C` | app loop phase: 0 normal, 1 entering (fade), 2 switching, 3 exiting | `sub_001AD880` (0x1AD8D0, 0x1AD954, 0x1AD9B0) |
| `[0x369534]` | root object: `+0x74` = ingame state, `+0x68` opts/save, `+0x7C`, `+0xC0` | `sub_000E1B50`, `sub_000CC9D0` |
| `[0x3694BC]` | the ingame state while it is alive (0x000CD201); phase code uses it as `this` | `sub_000CC9D0`, `sub_000D3FE0` |
| `[0x369528]` | renderer object, vtable `0x2F7E50` | `sub_000CC9D0` |
| `[0x369530]` | input / pad manager (`0xF9300`, `0xFAC70`, `0xFAFC0`, `0xFAA50`, ...) | `sub_000CC8F0`, `sub_000D5170` |
| ingame state vtable | `0x00299D7C` (ctor `sub_000CB800`, only caller `sub_000E1B50`) | `sub_000CB80B`, `sub_000E1B6F` |
| `state+0x48` | in-game screen manager (`sub_00202180`) | `sub_000CC9D0` 0x000CD0C6 |
| `state+0x84` | players/riders list (`+0x10` count, `+4` pointers) | `sub_000D3880`, `sub_000CBC00` |
| `state+0x94` | in-game UI helper object | `sub_000CA72A` |
| `state+0x98` | state checker object (`vtbl+8` = "may leave?") | `sub_000CAB46` |
| `state+0x9C/0x9D` | render start/stop flags | `sub_000D3880` 0x000D38C6 |
| `state+0xA0` | transition/cinematic object (`0x1265B0` = busy) | `sub_000CC6C0` 0x000CC6CF |
| **`state+0xA8`** | **tick counter since the last render** (section 3) | `sub_000CBC00`, `sub_000D3880` |
| `state+0xAC..0x1DC` | the 16 inline phase objects (section 4) | `sub_000CB800` |
| `state+0x1EC` | previous phase object | `sub_000CABD0` 0x000CAD5E |
| `state+0x1F0` | current phase object | `sub_000CABD0` 0x000CAF30 |
| `state+0x1F4` | phase object being closed | `sub_000CABD0` 0x000CACFB |
| `state+0x1F8` | index of the object about to be closed | `sub_000CABD0` 0x000CAC1A |
| `state+0x1FC` | the index last closed | `sub_000CABD0` 0x000CAF09 |
| **`state+0x200`** | requested next phase (1..16); only writer `sub_000CAFC0` | `sub_000CAFC8` |
| **`state+0x204`** | current phase index (0..16) | `sub_000CABD0` 0x000CAD77.. |
| `state+0x208` | previous phase index | `sub_000CABD0` 0x000CAD58 |
| `state+0x20C` | argument passed to the next phase's enter | 0x000CAFD4, 0x000CAF2E |
| `state+0x210/+0x214/+0x218` | misc (0x218 byte used when opening screen 2) | `sub_000CB800` |
| `sub_000CAFC0(state, phase, arg, now)` | request a phase switch (`now` != 0 applies it at once) | `sub_000CAFC0` |
| `sub_000CABD0(state)` | apply it: tick current (`vtbl+0x14`), close pending, leave old (`+0x18`), enter new (`+0x10(arg)`) | `sub_000CABD0` |
| `sub_000CBC00(state)` | gameplay tick body; ends `state+0xA8++` | 0x000CBDC1 |
| `sub_000D3880(state)` | ingame render (vtable +0x18); reads and zeroes `state+0xA8` | 0x000D3E51, 0x000D3E81 |
| `sub_000D30E0(state)` | second render path (taken when `[0x369530]+0x508` is set); same A8 read+zero | 0x000D33D4, 0x000D3405 |
| `sub_0010C8C0(obj [0x372300], secs, int)` | consumer of `count/60` (seconds since last frame) | `sub_000D3880` 0x000D3E71 |
| `sub_0011EC40(obj [0x3723F0])` | second consumer, called right after | `sub_000D3880` 0x000D3E7C |
| `sub_000E1B50(root)` | creates the ingame state (`sub_000CB800`), stores `root+0x74`, requests it | called by `sub_000D7D60` |
| `sub_000E1B90(root)` | requests the frontend (`sub_0007E4D0`) or the debug menu (`sub_00070F80`) | called by `sub_000D8420` |
| `sub_000CBA80(state, restart)` | leave ingame: phase 6 + app state event_enter (restart) or event_exit | `sub_000CBA80` |
| `sub_000CB050(state)` | wait loop in the ingame ctor | 0x000CD238 |
| `sub_000C4C20(type)` | opens an in-game screen; sets `scr+0x4C` = type, word `[scr+0x1C]` state = 1, adds to the modal list | 0x000C5637..0x000C5653 |
| `sub_002046A0(container, scr, a, b)` | insert a modal screen (deactivates the previous active one) | `sub_002046A0` |
| `sub_00204300(container)` | active screen = first node with byte `[scr+0x1C] & 0x20` | `sub_00204300` |
| `sub_002043A0(screen)` | screen lifecycle: 2 -> 4 -> 3 -> 5 (up) -> 6 -> 7 -> 8 | jump table 0x204634 |
| `sub_00204650(container)` | tick / close the screens | `sub_00204650` |
| `sub_00203E50(container, hud)` | add the HUD to the other list | `sub_00203E50` |
| `sub_001E7270(mode)` | renderer vtable +0xA4: set display/widescreen mode | 0x001E7276 |
| `sub_001F06E0()` | renderer vtable +0xA8: `&renderer+0x16C0` | `sub_001F06E0` |
| `sub_001EAB40(fovy, zn, zf)` | renderer vtable +0x64: camera setup, aspect, `sub_0024EA13` | 0x001EACA0 |
| `sub_0024EA13(out, fovy, aspect, zn, zf)` | D3DX `PerspectiveFovLH`, single call site 0x001EACA0 | manifest |
| `sub_001E8770(renderer, camera)` | builds the frustum from the projection | 0x001EAD06 |

## 3. `state+0xA8` — the tick counter (not a phase)

All writers (every `+ 0xa8]` store in the ingame-state code):

| VA | code | when |
|---|---|---|
| 0x000CD08B `sub_000CC9D0` | `mov [esi+0xa8], ebx` (0) | state constructor |
| 0x000CBDC1 `sub_000CBC00` | `inc edx; mov [esi+0xa8], edx` | end of each gameplay tick (the body `sub_000CC6C0` let through) |
| 0x000D3E81 `sub_000D3880` | `mov [esi+0xa8], 0` | after the full-frame render |
| 0x000D3405 `sub_000D30E0` | `mov [esi+0xa8], ebx` (0) | after the second render path |

Readers: only `sub_000D3880` (0x000D3E51) and `sub_000D30E0` (0x000D33D4):
`fild dword ptr [esi+0xa8]`, `fdiv dword ptr [0x282414]` (= 60.0f), then
`sub_0010C8C0([0x372300], secs, 1)` and `sub_0011EC40([0x3723F0])`, then
the reset.

Value = `60 / rendered FPS` while the gameplay tick runs: the game ticks at
a fixed 60 Hz (one input sample per update, `app vtbl+0x14 = sub_000E1A80`),
and renders as often as it can. 5 at the briefing and 8/0xC in a race are
12 FPS and 5-7.5 FPS — the software rasteriser. At 60 FPS it is 1 (2 in
30 Hz-flagged frames) and 0 whenever a render did not complete or the tick
gate refused.

Consequence: `game_state.c`'s `sub` column (field 5 of `game_state.txt`,
`sub=` in `[STATE]` lines) is a frame-rate counter, not a sub-state; it must
not drive anything. The other `+0xa8` stores in `text/` belong to unrelated
classes.

## 4. The in-game phase machine (`state+0x204`)

### Mechanics (established)

- `state+0x204` = current phase index (0 before the first request and after
  leaving), 16 inline objects, one per index:

  | idx | object | vtable (ctor) | enter (`vtbl+0x10`) | tick (`+0x14`) | leave (`+0x18`) | other blocks |
  |---|---|---|---|---|---|---|
  | 1 | `+0xAC`  | `0x29A89C` (`sub_000D4410`) | 0x000D4440 | 0x000D62E0 | 0x000D45A0 | — |
  | 2 | `+0xC4`  | `0x299C44` | 0x000D6000 | 0x000D6050 | 0x000D6710 | blk1: D60D0 / D6140 / D6160; blk2: D6190 / D61C0 / D61F0 |
  | 3 | `+0xD4`  | `0x299BB4` | 0x000D65F0 | 0x000D4850 | — | blk1: D4970; blk2: D5320 / D54D0 / D56E0 |
  | 4 | `+0xE4`  | `0x299BD8` | 0x000D4970 | — | — | blk1: D5320 / D54D0 / D56E0; blk2: D5780 / D5880 |
  | 5 | `+0xF4`  | `0x29A878` (`sub_000D4050`) | 0x000D4080 | 0x000D40E0 | 0x000D4330 | blk1: D4440 / D62E0 / D45A0 |
  | 6 | `+0x10C` | `0x299B48` | 0x000D3FE0 | — | 0x000D4000 | blk2: D5FD0 |
  | 7 | `+0x11C` | `0x299C68` | 0x000D60D0 | 0x000D6140 | 0x000D6160 | blk1: D6190 / D61C0 / D61F0; blk2: D6230 / D6270 / D6280; blk3: C9EE0.. |
  | 8 | `+0x12C` | `0x299B6C` | — | — | — | blk1: D5FD0; blk2: D65F0 / D4850 |
  | 9 | `+0x13C` | `0x299B90` | — | — | 0x000D5FD0 | blk1: D65F0 / D4850; blk2: D4970 |
  | 10 | `+0x14C` | `0x29A8D0` (`sub_000D4A00`) | 0x000D4FB0 | 0x000D5170 | 0x000D51C0 | + slots 1-3,7: D4A30 D4B50 D4F70 D4FA0; blk1: D58F0 / D5A60; blk2: D5DB0 / D5E30 / D5FA0 |
  | 11 | `+0x16C` | `0x29A918` (`sub_000D5D90`) | 0x000D5DB0 | 0x000D5E30 | 0x000D5FA0 | — |
  | 12 | `+0x180` | `0x299C8C` | 0x000D6190 | 0x000D61C0 | 0x000D61F0 | blk1: D6230 / D6270 / D6280; blk2/3: C9E20..C9F70 |
  | 13 | `+0x190` | `0x299BFC` | 0x000D5320 | 0x000D54D0 | 0x000D56E0 | blk1: D5780 / D5880; blk2: D6000 / D6050 / D6710 |
  | 14 | `+0x1AC` | `0x29A8F4` (`sub_000D58C0`) | 0x000D58F0 | 0x000D5A60 | — | blk1: D5DB0 / D5E30 / D5FA0 |
  | 15 | `+0x1CC` | `0x299C20` | 0x000D5780 | 0x000D5880 | — | blk1: D6000 / D6050 / D6710; blk2: D60D0 / D6140 / D6160 |
  | 16 | `+0x1DC` | `0x299CB0` | 0x000D6230 | 0x000D6270 | 0x000D6280 | blk1..3: C9E20..C9F60 (largest method set) |

  `sub_000CABD0` only ever calls the **primary** vtable (offset 0 of the
  object): `+0x14` every tick (0x000CAC17), `+0x18` on the object being left
  (0x000CAD43), `+0x10(arg)` on the entering object (0x000CAF31). Blocks
  1..3 are secondary MI vtable slices — other interfaces the same class
  implements (e.g. phase 14's primary interface *is* the station-gate
  machine, `sub_000D5A60`; phase 10 carries the same interface as block 1
  and the stream interface as block 2). Who calls through those secondary
  pointers was not traced.

- `sub_000CAFC0(state, phase, arg, now)`: only writer of `state+0x200`;
  `arg` -> `state+0x20C`; with `now != 0` it calls `sub_000CABD0` at once.
- `sub_000CABD0(state)` runs on every gameplay tick (from `sub_000CBC00`, and
  in the ctor's `sub_000CB050` wait loop): tick current, close
  `state+0x1F4` if `state+0x1F8` says so, leave the current (`+0x18`), then
  if `state+0x200` is set map index -> object, save `+0x208 = +0x204`,
  `+0x1EC = +0x1F0`, clear `+0x200`/`+0x20C`, and `enter(arg)`.
- State entry (`sub_000CC9D0`): `+0x200..+0x20C` zeroed, then
  `sub_000CAFC0(state, 0xA, 0, 0)` at 0x000CD24C after the `sub_000CB050`
  wait loop -> **default phase 10**; when byte `[0x3680DC]` != 0, phase 16
  (0x000CD21B) instead.

### Who requests what (all `call 0xcafc0` sites in `.text`)

| site | requested (phase, arg, now) |
|---|---|
| 0x000CD24C `sub_000CC9D0` | (10, 0, 0) — ingame ctor default |
| 0x000CD21B `sub_000CC9D0` | (16, 0, 0) — ctor when `[0x3680DC]` set |
| 0x000D3FEC `sub_000D3FE0` (phase 6 enter) | (10, 0, 0) |
| 0x000D6154 `sub_000D6140` (phase 2/7 block `enter`) | (14, 2, 0) when byte `[obj+0xC] == 1` |
| 0x000D588E `sub_000D5880` (phase 4/13/15 enter) | (1, 0, 0) |
| 0x000D5BD3 `sub_000D5A60` (phase 14 tick / station gate) | (15, 0, 0) |
| 0x000BB921 `sub_000BB8B0` | (15, 0, 0) |
| 0x000C633C `sub_000C6260` | (13, 0, 1) |
| 0x000C6573 `sub_000C64A0` (tick gate, `[0x368B18] == 4` case) | (14, 2, 0) |
| 0x000C6A5D `sub_000C68F0` | (13, 0, 1) |
| 0x000BCE49 `sub_000BCBC0` (`[0x368AC8] == 1`) | (14, 1, 0) |
| 0x0001567E `sub_00015650` | (5, 0, 0) |
| 0x000CBA93 `sub_000CBA80` (leave ingame) | (6, 0, 0), then app state event_enter/exit |
| 0x000CBA64 `sub_000CBA10` | (1, 2, 1) |
| 0x000DFA42 `sub_000DF900` | (1, 1, 0) |
| 0x000DFA7F `sub_000DFA70` (phase-14 object = `[state+0x1AC]`; called by `sub_000E0490`) | (11, 0, 1) |
| 0x000DFF62 `sub_000DFF10` (phase-14 object; called by `sub_000E0490`) | (10, 0, 0) |
| 0x001570E5 `sub_00157070` | (14, 2, 0) |
| 0x000D3F84 `sub_000D3F70` | (`[obj+4]`, `[obj+8]`, 0) — generic "request from a record" helper |

### Phase meanings

| phase | meaning | confidence / evidence |
|---|---|---|
| 0 | none (before first switch / after leave) | established (`+0x204` read at 0x000CAD46) |
| 1 | not identified. Requested by `sub_000CBA10`, `sub_000DF900` and phases 4/13/15's enter (`sub_000D5880`). Enter `sub_000D4440`, tick `sub_000D62E0` are rider/script heavy (`0x113A0..`, `0x155A0`, script VM `0x166E30`/`0x168000`, screen close `sub_002041A0`) | inference: event/script setup |
| 2 | not identified. Enter `sub_000D6000` pushes a screen-stack entry (value 1, flags `[0x30FFFC]`), `sub_000C7E40(2)`; block1 enter `sub_000D6140` requests 14 when `[obj+0xC]==1` | inference: a presenting step |
| 3 | not identified (enter `sub_000D65F0`, tick `sub_000D4850`, no leave) | |
| 4 | not identified | |
| 5 | not identified; requested by `sub_00015650` (rider code) | |
| 6 | **leave/forward**: enter `sub_000D3FE0` requests phase 10; only requester `sub_000CBA80` (leave-ingame path) | established request; inference on the role |
| 7 | not identified; enter `sub_000D60D0`, tick `sub_000D6140`, leave `sub_000D6160`; block2 enter `sub_000D6230` opens in-game screen 0x11, block2 leave `sub_000D6280` closes it | inference: a dialog/prompt phase |
| 8, 9 | not identified (8: no enter/tick/leave at all; 9: only leave `sub_000D5FD0`) | |
| **10** | **default entry phase.** Primary interface has 7 methods (slots 1-3, 4-6, 7: `D4A30 D4B50 D4F70 D4FB0 D5170 D51C0 D4FA0`; `D4B50` is a step machine on `[obj+0x10]` with a 5-case table at 0xd4f50 and a timer `[obj+0x18]`, `D4FA0` = "step == 5"); tick `D5170` polls `0xF9300(1)` and forwards to `sub_000D3F70`; **block1 = the station-gate interface** `D58F0 / D5A60`; block2 = the stream-load interface | established methods; inference: the phase in which the event is prepared/started |
| **11** | **world-stream load**: enter `D5DB0`, tick `D5E30` (`0xDFE40`, `0xE0370`, `0x20B9F0`, `0x20C520` = the world resource loader), leave `D5FA0`; requested by the phase-14 object when the resource poller reports | established request; inference on the role |
| 12 | not identified | |
| 13 | not identified; requested by `sub_000C6260` / `sub_000C68F0` (the `[0x368B18]` event-flow cases) | inference: an event-outcome / results phase |
| **14** | **the station-gate ("riding") phase**: its primary interface is `enter = sub_000D58F0`, `tick = sub_000D5A60` (the gate state machine: `+0x10` state 0 = rider at gate -> 1 prompt up -> 2 answered -> 3 said no; `+0x14` = the enter argument, 1 or 2; `+0x18` = station id, set to 0x17 by the ctor `sub_000D58C0` and by the enter); block1 = the stream interface | established methods; inference on the role |
| 15 | not identified; requested by `sub_000D5A60` (gate prompt answered/closed) and `sub_000BB8B0` | inference: resume after the prompt |
| 16 | not identified; requested by the ctor when `[0x3680DC]` is set; largest method set (`0xC9E20..0xC9F70`) | inference: multiplayer / debug variant |

Notes:

- The station-gate object the port's `sub_000D5A60` wrapper logs is this
  **phase object** (`state+0x1AC` while phase 14 is current), not one object
  per gate: `sub_000D58C0` (ctor) and `sub_000D58F0` (enter) write
  `[obj+0x10] = 0`, `[obj+0x14] = arg`, `[obj+0x18] = 0x17` (a constant).
  The port's `station_name(0x17)` = "Green Base Station" was derived from
  this field; if every prompt shows 0x17 the real station id is elsewhere.
- "Stable for the whole live 3D view": `state+0x204 != 0 && state+0x1F0 != 0`
  for the whole ingame lifetime (briefings, results and replay are phases or
  in-game screens of the same state). `+0x204 == 10` is the entry phase;
  whether the live race view is 10 or 14 (or either depending on the
  moment) was **not** established — instrument `+0x204` / `+0x1F0` (section 8).

## 5. The app state machine and mid-race drops

`sub_001AD880` (app loop, `app` = this):

- `app+0x5C == 0`: if `app+8` pending -> `sub_001AD740(app+0x3C, 10.0f)`,
  `renderer vtbl+0x20(pending)`, `app+0x5C = 1`;
- `app+0x5C == 1` (0x1AD8C1): `renderer vtbl+0x24` ("loaded?"); until then
  draws the loading screen `sub_001AD7B0`; then `app+0x5C = 2`,
  `sub_001AD820(app+0x3C)` (fade 100.0f);
- `app+0x5C == 2` (0x1AD8EB): `current state vtbl+0xC` ("may leave?"); when
  true: old `vtbl+8`, release, **`app+4 = app+8`, `app+8 = 0`**, new
  `vtbl+0x10`, `app+0x5C = 0`;
- `app+0x5C == 3`: waits `vtbl+0xC`, `app+4 = 0`, returns.

Update/render: while `app vtbl+0x14` (`sub_000E1A80`, consumes an input
sample) says more, up to `app+0x24` (12) updates of `state vtbl+0x14`;
then render `state vtbl+0x18` = `sub_000D3880` when `app+0x38`/updates allow.

Write sites (complete): `app+8` only `sub_001AD5E0` (0x001AD5E4); `app+4`
only `sub_001AD880` 0x001AD932 and 0x001AD989.

`sub_001AD5E0` callers (state requests): `0x0007ECA0/7EDB1/7EE15/7EE17`,
`0x0007FB60`, `0x0007FE88`, `0x0007FF26`, `0x00092F40`, `0x000A3A50`
(event_enter via `sub_000D7510`), `sub_000D7280` (intro `0x29ACD8`),
`sub_000D8890` (loading `0x29B0DC`), `sub_000D8980` (to_frontend
`0x29B0F8`), `sub_000E1B50` (ingame `0x299D7C`), `sub_000E1B90` (frontend
`0x289618` / debugmenu `0x28825C`), `sub_0006FED0`, `sub_000E1DB0`.

Leave-ingame path `sub_000CBA80(state, restart)` (0x000CBA80):

```
sub_000CAFC0(state, 6, 0, 0)
restart != 0: alloc + sub_000D7510 -> event_enter (0x29AD48)
restart == 0: alloc + sub_000D7560 -> event_exit  (0x29AD64)
sub_001AD5E0(root, newstate)
```

Callers: `sub_000A3A50` (0), `sub_000B58C0` (lodge prompt Yes, 0),
`sub_000BCBC0` (1 -> event_enter = restart), `sub_000C1A70` (0),
`sub_000C68F0` (3 sites, 0), `sub_000C6E60` (0).

**Conclusion (established).** Between the swap into ingame (`0x299D7C`) and
an exit request nothing writes `app+4`. Pause (screen type 5), the briefing
screens, results, race end and the replay viewer are phases or in-game
screens of the same ingame state. The state changes only at event
boundaries: exit -> event_exit `0x29AD64` -> to_frontend `0x29B0F8` ->
frontend; restart/next -> event_enter `0x29AD48` -> loading `0x29B0DC` ->
a fresh ingame state (`sub_000E1B50` -> `sub_000CB800`). So `ssx3_InGame()`
cannot flip mid-race; a mid-race shape flip must be the port's own logic
(the `ssx3_FullScreenPanelUp()` whitelist, the `WS_HOLD_S` hold,
`ssx3_InGameMenuUp()` feeding `hud_edges_on`/`clip2d`).

## 6. Modal in-game screens: the authoritative list

`screens`: the ingame screen manager `mgr = [state+0x48]` (`sub_00202180`,
0x70 bytes).

- `mgr+0x18` = **container of modal screens**. `sub_000C4C20(type)` ends
  with `scr->word[+0x1C] = (word & 0xC1FF) | 0x100; sub_002046A0(mgr+0x18,
  scr, 0, 0)` (0x000C5637-0x000C5653). `sub_002046A0` queries the active
  screen (`sub_00204300`), deactivates it if it was up (state bits 7-10 =
  0xE/0xF) and inserts the new one via `sub_00202780` (list anchor
  `container+0xC` = `mgr+0x24`).
- `mgr+0x34` = the second list: the **HUD** (`0x00293000`, built by
  `sub_000A70F0` in the ingame ctor, word `[+0x1C] = 5`) is added once with
  `sub_00203E50(mgr+0x18, hud)` (which inserts via `sub_002027A0` at
  `mgr+0x34+0x14`); 0x000CD1A5-0x000CD1C2. So the modal list == the screen
  manager's primary list and the HUD is not in it.
- Screen object: `+0x00` vtable, `+0x04` prev, `+0x08` next, `+0x0C` id
  (frontend), `+0x1C` word (bit `0x20` = active/visible; bits 8-13 =
  lifecycle state), `+0x4C` = **type** as opened, `+0x50..` per class.
- `sub_00204300(container)` returns the first node with `byte[scr+0x1C] &
  0x20` set (`[node+8]` link, sentinel self-linked; 0 if none). It is
  called every tick from `sub_000C64A0`.
- Lifecycle (`sub_002043A0`, jump table 0x204634 on `state-2`): 2 (created)
  -> 4 (opening) -> 3 -> 5 (up) -> 6 (closing) -> 7 -> 8 (gone); 0xE/0xF in
  the same 6 bits = a displaced screen. Writes seen: 0x100 (add), 0x400
  (0x00204417), 0x300 (0x0020446E), 0x500 (0x002044AF, "up"), 0x700
  (0x002044EC), 0x800 (0x00204528, gone).
- Openers: `sub_000C6080` (from the tick gate `sub_000CC6C0`) opens type 5 =
  pause menu (vt `0x2981D8`), 6, 1..4; `sub_000CC6C0` opens 0x1D (`0x2986B8`),
  0x1E (`0x298720`), 0x22 (`sub_000A0740`); `sub_000D5A60` opens 0x1F
  (`0x298650`, lodge prompt) and 0x21 (`0x298788`, transport prompt); 8 =
  0x297E30 (race briefing), 9 = 0x297E98 (freestyle), 0x14 = 0x297F68
  (one-on-one), 0x18 = 0x297B60 (quit dialog), 0x0B = 0x298378 (event
  results), 0x0C = 0x298448 (race end), 0x0D = 0x2984B0 (run result).

For `ssx3_FullScreenPanelUp()`: the vtable-free test is `mgr =
MEM32(state+0x48)`; active modal screen = `sub_00204300(mgr+0x18)` (or walk
by hand: first node `MEM32(mgr+0x24)`, next `+8`, active =
`MEM8(scr+0x1C) & 0x20`); the type is `MEM32(scr+0x4C)` (0x1F, 0x21 = the
two full-screen 4:3 prompt panels).

## 7. The camera aspect and widescreen hooks

- Renderer vtable `0x2F7E50` (`[0x369528]`): `[41] +0xA4 = sub_001E7270(mode)`
  sets `+0x16C0` and the factors — mode 0: `+0x16C4=0, +0x16C8=1, +0x16CC=1,
  +0x16D0=1`; mode 1 (16:9): `+0x16C4=0.125, +0x16C8=0.75, +0x16CC=1,
  +0x16D0=1`; mode 2 (Anamorphic): `+0x16C4=0`, `+0x16C8=1`, `+0x16CC=0.75`,
  `+0x16D0=1`; `[42] +0xA8 = sub_001F06E0` returns `&renderer+0x16C0`;
  `[25] +0x64 = sub_001EAB40` is the camera setup; `[23] +0x5C =
  sub_001EA7A0` also reads the mode.
- Aspect in `sub_001EAB40` (established): from the viewport (`renderer
  vtbl+0x24` twice: `(v - 0x50)/v`), then for modes 0..2 divided by
  `renderer+0x16CC` (0x001EAC3E-0x001EAC4E: `1.0 / [esi+0x16CC] * (vw/vh)`),
  i.e. Anamorphic (0.75) gives `(vw/vh)/0.75` = 1.7778 for a 4:3 viewport
  (matches the port's `[PROJ]` trace). Push order `zf, zn, aspect, fovy,
  out` -> `sub_0024EA13(out, fovy, aspect, zn, zf)` (0x001EAC8E-0x001EACA0).
- `sub_0024EA13` has exactly one call site in the image: 0x001EACA0 inside
  `sub_001EAB40` (manifest `called_by` = `sub_001EAB40`). No second camera
  projection exists.
- The game's own Widescreen option (frontend Game options; strings
  `kT_19Widescreen`, `kT_19WidescreenAnimorphic`, `kT_19Widescreen169` at
  ~0x28B676 / 0x28BABE) selects the same 0..2 mode. The port reports the
  EEPROM video flags through `xbox_ExQueryNonVolatileSetting` (ordinal 24;
  `RECOMP_VIDEO_WIDESCREEN` adds `XC_VIDEO_FLAGS_WIDESCREEN`,
  `third_party/xboxrecomp/src/kernel/kernel_xbox.c` `video_flags()`),
  which is how the default is picked. **The game call site that reads the
  flags (XGetVideoMode / ExQueryNonVolatileSetting) was not traced.**
- `sub_000AB570` reads `[&mode+8]` (`+0x16C8`); `sub_000E2780` reads the
  mode and sets it to 0 through vtable+0xA4 (0x000E284A-0x000E2848): the
  frontend/menu path forces 4:3.

So the aspect is decided in one place (`sub_001EAB40`), from the viewport
and `+0x16CC`. A native widescreen could set the game's mode (vtable +0xA4)
instead of multiplying the D3DX aspect in `sub_0024EA13`; the 2D squeeze
(`squeeze2d`) stays the port's own handling either way.

## 8. Recommended predicate for `ssx3_WidescreenNow()`

Today (`src/ssx3_overrides.c`, base `7fd1412`): `ssx3_InGame()` (l.169) =
`[0x3A930C]` -> `app+4` vtable == `0x299D7C`; `ssx3_FullScreenPanelUp()`
(l.1317) = remembered screen (`sub_00202460` wrapper, l.1338
`ingame_menu_note`) vtable in {`0x298650`, `0x298788`} and
`(word[scr+0x1C]>>8)&0x3F` in 4..6; `ssx3_WidescreenNow()` (l.189) =
`InGame && !FullScreenPanelUp()` with the 0.6 s `WS_HOLD_S` hold.

Proposed:

1. **Keep `ssx3_InGame()`** as "the app is in the ingame state" — it is
   correct and does not flicker (section 5). Do not use `state+0xA8`.
2. **Replace `ssx3_FullScreenPanelUp()`'s remembered-screen/vtable test**
   with the game's modal list:
   ```
   state = MEM32(0x003A930C) -> MEM32(app+4)        (== MEM32(0x3694BC))
   mgr   = MEM32(state + 0x48)
   scr   = sub_00204300(mgr + 0x18)                 (active modal screen, 0 = none)
   up    = scr && (MEM8(scr+0x1C) & 0x20) &&
           (MEM32(scr+0x4C) == 0x1F || MEM32(scr+0x4C) == 0x21)
   ```
   Without calling guest code: first node `n = MEM32(mgr+0x24)`; while
   `n != 0 && n != MEM32(n+8)`: active if `MEM8(n+0x1C) & 0x20`; `n =
   MEM32(n+8)` (the list is a sentinel-terminated circular list). The type
   at `scr+0x4C` replaces the vtable whitelist; the list replaces
   `s_ingame_menu` and the `sub_00202460` wrapper.
   If "pillarbox every modal screen" were wanted instead, `up` is simply
   `scr != 0` (the HUD is in the manager's other list).
3. **Hold**: with the list test `WS_HOLD_S` should be unnecessary; keep it
   only if blips remain. Note the screen lifecycle passes through state 3
   between 4 and 5, which the old 4..6 test did not include — a possible
   source of one-frame misses.
4. For "is the live 3D view up" (if needed by `hud_edges_on` / `clip2d`):
   `state+0x204 == 10` is the entry phase; confirm which phase is the live
   race view (10 vs 14) by instrumentation before relying on it.

Replaces: `ssx3_FullScreenPanelUp()` (l.1317), the `s_ingame_menu`
remembered pointer in `ssx3_InGameMenuUp()` (l.1311) for this decision, and
`ingame_menu_note()` (l.1338).

## 9. Open questions / what to instrument next

- **Phase map** (resolves 1-5, 7-9, 12-16): log `MEM32(state+0x204)`,
  `MEM32(state+0x1F0)` and `MEM32(MEM32(state+0x1F0))` (its vtable),
  `MEM32(state+0x200)` in `game_state.c`'s sampler and on change. `state =
  MEM32(MEM32(0x003A930C)+4)`.
- **Active screen**: log `sub_00204300(mgr+0x18)`'s result plus `MEM32(scr)`,
  `MEM32(scr+0x4C)`, `MEM16(scr+0x1C)` on change; compares the port's
  remembered-screen heuristic with the game's list. Addresses: `mgr =
  MEM32(state+0x48)`, container `mgr+0x18`, anchor `mgr+0x24`, links `+8`,
  word `+0x1C`, type `+0x4C`.
- **Which field carries the station id**: `sub_000D58C0` and `sub_000D58F0`
  write `[phase14obj+0x18] = 0x17` unconditionally (a constant, not a
  station). Find what varies with the gate (the prompt text?) to fix the
  port's `station_name()` table.
- **Video flags**: trace the caller of `xbox_ExQueryNonVolatileSetting`
  (ordinal 24, thunk slot `0xFE000000 + 24*4`) at boot, or the
  `XC_VIDEO_FLAGS` (0x10000) test in the option defaults, to see whether
  the game's own Widescreen option could replace `RECOMP_ASPECT`.
- Re-check `hud_edges_on` (`vkr_backend.c:1386`), `clip2d` (2733) and
  `dynres_measurable` (2299) after the panel test changes.

## 10. Ruled out

- `state+0xA8` as a phase / sub-state: it is a tick counter (section 3).
- A mid-race app-state drop for pause / results / replay: `app+4` is written
  only at 0x001AD932 and 0x001AD989; pause is screen type 5, results and
  replay are inside the ingame state.
- The 4:3 float at `0x284E80` as the camera aspect (prior work; not
  referenced by `sub_001EAB40`).
- `sub_0024EA13` called anywhere but `sub_001EAB40` (manifest `called_by`;
  one `call 0x24ea13` in `.text`).
- 640/480 hardcoded for the camera: the aspect is viewport / `+0x16CC` in
  `sub_001EAB40` (0x001EAC3E-0x001EAC4E).
