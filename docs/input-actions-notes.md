# Input action map and controller settings (static notes)

Static analysis of the retail PAL XBE (`default.xbe`, entry 0x00181AD2) for #47 (control schemes)
and #64 (menu button). No builds or runs; every address below is a guest VA in `.text` unless
stated. Disassembly: `decomp/asm/text/sub_XXXXXXX.s` (main checkout).

## 1. Summary

- **Where the map is built**: `sub_000E2220` (boot/input init) loads two text files with
  `sub_000E0C00`: `data/config/input.map` → InputMap **A** at `[0x369534]+0xB8` and
  `data/config/input2.map` → InputMap **B** at `[0x369534]+0xBC`. The input manager itself is
  `[0x369534]` (ctor `sub_000E1DB0`, dtor `sub_000E2060`). Its 4 controller slots at
  `+0xA8..+0xB4` are 8-byte records `{state, map}` (alloc `sub_000E2220` @0xE2392): `state` is
  the per-pad variable table built from the latest pad sample, `map` defaults to InputMap A.
- **How many actions**: **205**, ids `0x00..0xCC`. `sub_000E0C00` calls `sub_001B12B0(map, 0xCD)`
  (count), then `sub_001B1370(map, id, name)` once per id, then `sub_001B1700` (finalise).
  The names are the game's own (`CruiseTurn`, `JumpPressed`, `MenuKey`, `FEAdvance`, …; full
  table in §2) and the **bindings are expressions** in EA's map language, parsed from the two
  `.map` files — not a fixed button per action. Query API: `sub_001B0F60(slot, id)` → bool
  (value != 0), `sub_001B0F00(slot, id)` → float; both thunk to `sub_001B1460` / `sub_001B1410`
  (this = InputMap, args `state`, `id`), which index the map's id→offset table (`[map+4]`) and
  call the evaluator `sub_001B3C80`.
- **Raw inputs**: the `.map` files bind everything to `Button0..Button23` and analog helpers
  (`Turn`, `Tilt`). `Button0..15` is the standard Xbox pad order (D-pad U/D/L/R, Start, Back,
  LStick click, RStick click, A, B, X, Y, Black, White, ShoulderL1, ShoulderR1) and
  `Button16..23` are the left/right stick deflections R/L/U/D. Triggers and sticks are also
  read analog (0..1).
- **Pause / back**: the in-game pause is **MenuButton `0x3C`** (`Start.pressed`) — read in
  `sub_000CBE00` (+0xCBE8E single-pad path, +0xCBF19 4-pad loop), consumed by the in-game
  logic `sub_000CC6C0` @0xCC825, opening screen type 5 = the pause menu (vtable `0x002981D8`,
  built at `0x000C4D97` inside the in-game screen factory `sub_000C4C20`, chosen by
  `sub_000C6080` @0xC6133). There is no separate "pause" action id.
- **Menu ids**: frontend confirm **UINext `0x7A`** (`A.pressed || Start.pressed`), back/cancel
  **UIPrevious `0x7B`** (`B.pressed`), **UISelect `0x71`** (`Back.pressed`), option **UIOption
  `0x7C`** (Y), misc **UIMisc `0x7D`** (X), directions **UIUp/Down/Left/Right `0x72..0x75`**
  (D-pad or L-stick `.repeat`). A second, numeric menu channel is **MenuKey `0x3D`** (float:
  -1 none, 0..8 = Up, Down, Left, Right, LShift, RShift, Select, Cancel, Back), pumped to
  in-game screens by `sub_001280A0` and used by the debug menu (`sub_0006FED0`).
- **Controller settings**: the shipped console build has **no per-button remapping**. The
  Options → Controller screen (`22control` / `kT_TITLEConfigureControllerXBOX`, built by
  `sub_00091C30`) writes only two things, per player: an ON/OFF toggle ("1lb"/"2lb" →
  `sub_00051E80`, record flags bit 1) and the **control preset** Default vs Pro ("3lb"/"4lb" →
  `sub_00051F30`, scheme byte at `0x367fe6 + record*0x20`) which selects `input.map` vs
  `input2.map` at race load (`sub_000139C0` reads `sub_00051F10` and writes `[slot+4]`).
- **Storage**: per-player 0x20-byte records at `0x367FD0` (6 slots) with a mirror copy at
  `0x345948` (`sub_00050A10` copies live → mirror for save, `sub_00050A60` / `sub_00051560`
  copy back); boot init `sub_0004A5D0` zeroes both and writes the default pad-slot map at
  `0x346400`.

## 2. Action table (205 ids)

Names: `sub_000E0C00` (`sub_001B1370` call per id). Default source: `data/config/input.map`;
Pro source: `data/config/input2.map` (identical except where shown). `read at`: every static
call site of the bool/float query with that literal id; the one-line files (`sub_001BE00`,
`sub_001BF00`, `sub_00075A40` …) are the game's own per-action getter stubs.
`—` in the source column means the id is registered but never queried with a literal id in
code (see §3 "not statically read").

| id | name | Default (`input.map`) | Pro (`input2.map`) | read at (bool/float query sites) |
|---|---|---|---|---|
| 00 | CruiseTurn | `Turn` | same | sub_0001BE00:12, sub_0001C430:109, sub_0001C430:233, sub_0001C430:478, sub_0001C430:536 (+1) |
| 01 | CruiseCrouch | `MAX(DPadU, LStickU)` | same | sub_0001BE10:12, sub_0001C430:116, sub_0001C430:543 |
| 02 | CruiseBrake | `MAX(DPadD, LStickD)` | same | sub_0001BE20:12, sub_0001C430:123 |
| 03 | BoardPress | `RStickU - RStickD` | same | sub_0001BE30:12, sub_0001C430:130, sub_0001C430:240, sub_0001C430:335, sub_0001C430:622 |
| 04 | BoardPivot | `RStickR - RStickL` | same | sub_0001BE40:12, sub_0001C430:247 |
| 05 | AttackLeft | `ShoulderL1` | `X` | sub_0001BF00:12, sub_0001C430:89, sub_0001C430:513 |
| 06 | AttackRight | `ShoulderR1` | `Y` | sub_0001BF10:12, sub_0001C430:99, sub_0001C430:523 |
| 07 | PrewindTurn | `LStickR - LStickL` | `0` | sub_0001BE50:12, sub_0001C430:433 |
| 08 | PrewindSpin | `DPadR - DPadL` | `Turn` | sub_0001BE60:12, sub_0001C430:419 |
| 09 | PrewindFlip | `DPadU - DPadD` | `Tilt` | sub_0001BE70:12, sub_0001C430:426 |
| 0A | AirAdjRotFB | `LStickU - LStickD` | `Tilt` | sub_0001BE80:12, sub_0001C430:615 |
| 0B | AirAdjRotLR | `LStickR - LStickL` | `Turn` | sub_0001BE90:12, sub_0001C430:608 |
| 0C | LateSpin | `0` | `ShoulderR1` | sub_0001BF20:12, sub_0001C430:581 |
| 0D | RailSpin | `DPadR - DPadL` | `ABS(Tilt) < 0.5f \|\| ABS(Turn) > 0.2f ? 0 : Tilt` | sub_0001BEA0:12, sub_0001C430:328 |
| 0E | Spin | `DPadR - DPadL` | `0` | sub_0001BEB0:12, sub_0001C430:594 |
| 0F | Flip | `DPadU - DPadD` | `0` | sub_0001BEC0:12, sub_0001C430:601 |
| 10 | WipeoutRecover | `X.pressed` | `ShoulderL1.pressed` | sub_0001BF30:12, sub_0001C430:640 |
| 11 | JumpPressed | `A.pressed` | `ShoulderR1.pressed` | sub_0001BF40:12, sub_0001C430:49, sub_0001C430:196, sub_0001C430:273 |
| 12 | JumpHeld | `A` | `ShoulderR1` | sub_0001BF50:12, sub_0001C430:59, sub_0001C430:206, sub_0001C430:283, sub_0001C430:399 |
| 13 | BoostPressed | `X.pressed` | `ShoulderL1.pressed` | sub_0001BF60:12, sub_0001C430:69, sub_0001C430:176, sub_0001C430:293, sub_0001C430:353 (+1) |
| 14 | BoostHeld | `X` | `ShoulderL1` | sub_0001BF70:12, sub_0001C430:79, sub_0001C430:186, sub_0001C430:303, sub_0001C430:363 (+2) |
| 15 | Tweak | `ShoulderL1` | same | sub_0001BF80:12, sub_0001C430:571 |
| 16 | OllieHeld | `Rstick` | same | sub_0001BF90:12, sub_0001C430:216 |
| 17 | RailBalance | `LStickR - LStickL` | `!ShoulderR1 ? Turn : 0` | sub_0001BED0:12, sub_0001C430:226, sub_0001C430:321, sub_0001C430:381, sub_0001C430:440 (+1) |
| 18 | HandplantBalance | `LStickR - LStickL` | `Turn` | sub_0001BEE0:12, sub_0001C430:158 |
| 19 | Handplant | `Black \|\| White` | same | sub_0001BFA0:12, sub_0001C430:39, sub_0001C430:148, sub_0001C430:503, sub_0001C430:561 |
| 1A | GateAnticipate | `Tilt` | same | sub_0001BEF0:12, sub_0001C430:255 |
| 1B | UberGrind1 | `B && !Y && !ShoulderR1 && !ShoulderL1` | `B && !Y && !A && !X` | sub_0001BD30:16 |
| 1C | UberGrind2 | `!B && Y && !ShoulderR1 && !ShoulderL1` | `!B && Y && !A && !X` | sub_0001BD30:26 |
| 1D | UberGrind3 | `!B && !Y && ShoulderR1 && !ShoulderL1` | `!B && !Y && A && !X` | sub_0001BD30:36 |
| 1E | UberGrind4 | `!B && !Y && !ShoulderR1 && ShoulderL1` | `!B && !Y && !A && X` | sub_0001BD30:46 |
| 1F | Trick1 | `X && !Y && !ShoulderR1 && !B` | `X && !Y && !A && !B` | sub_0001BBC0:16 |
| 20 | Trick2 | `!X && Y && !ShoulderR1 && !B` | `!X && Y && !A && !B` | sub_0001BBC0:26 |
| 21 | Trick3 | `!X && !Y && ShoulderR1 && !B` | `!X && !Y && A && !B` | sub_0001BBC0:36 |
| 22 | Trick4 | `!X && !Y && !ShoulderR1 && B` | `!X && !Y && !A && B` | sub_0001BBC0:46 |
| 23 | Trick5 | `X && !Y && ShoulderR1 && !B` | `X && Y && !A && !B` | sub_0001BBC0:56 |
| 24 | Trick6 | `X && Y && !ShoulderR1 && !B` | `X && !Y && A && !B` | sub_0001BBC0:66 |
| 25 | Trick7 | `X && !Y && !ShoulderR1 && B` | `X && !Y && !A && B` | sub_0001BBC0:76 |
| 26 | Trick8 | `!X && Y && ShoulderR1 && !B` | `!X && Y && A && !B` | sub_0001BBC0:86 |
| 27 | Trick9 | `!X && Y && !ShoulderR1 && B` | `!X && Y && !A && B` | sub_0001BBC0:96 |
| 28 | Trick10 | `!X && !Y && ShoulderR1 && B` | `!X && !Y && A && B` | sub_0001BBC0:106 |
| 29 | Trick11 | `X && Y && ShoulderR1 && !B` | `X && Y && A && !B` | sub_0001BBC0:116 |
| 2A | Trick12 | `X && Y && !ShoulderR1 && B` | `X && Y && !A && B` | sub_0001BBC0:126 |
| 2B | Trick13 | `X && !Y && ShoulderR1 && B` | `X && !Y && A && B` | sub_0001BBC0:136 |
| 2C | Trick14 | `!X && Y && ShoulderR1 && B` | `!X && Y && A && B` | sub_0001BBC0:146 |
| 2D | Trick15 | `X && Y && ShoulderR1 && B` | `X && Y && A && B` | sub_0001BBC0:156 |
| 2E | ResetPath | `Back.pressed` | same | sub_0001BFB0:12, sub_0001C430:29, sub_0001C430:138, sub_0001C430:166, sub_0001C430:263 (+6) |
| 2F | CameraActivate | `LStick && White.pressed` | `White.pressed` | — |
| 30 | CameraTurn | `-Turn` | same | sub_0005CCC0:12, sub_0005D020:40, sub_000EE800:44 |
| 31 | CameraPitch | `MAX(DPadD, LStickD) - MAX(DPadU, LStickU)` | same | sub_0005CCD0:12, sub_0005D020:36, sub_000EE800:36 |
| 32 | CameraMove | `RStickU - RStickD` | same | sub_0005CCE0:12, sub_0005D020:44, sub_000EE800:52 |
| 33 | CameraStrafe | `RStickL - RStickR` | same | sub_0005CCF0:12, sub_0005D020:48, sub_000EE800:60 |
| 34 | CameraBoost | `(1.0 + 9.0 * ShoulderR1) * (1.0 - 0.90 * ShoulderL1)` | same | sub_0005CD00:12, sub_0005D020:32 |
| 35 | CameraInGameTurn | `RStickR - RStickL` | same | — |
| 36 | CameraInGamePitch | `RStickU - RStickD` | same | — |
| 37 | CameraInGameZoom | `DPadU - DPadD` | same | — |
| 38 | CameraInGameNext | `RStick.repeat` | same | — |
| 39 | CameraNextStatCam | `A.pressed && B.pressed` | same | — |
| 3A | CameraPrevStatCam | `A.pressed && X.pressed` | same | — |
| 3B | CameraGoToStatCam | `A.pressed && Y.pressed` | same | — |
| 3C | MenuButton | `Start.pressed` | same | sub_000C9D30:12, sub_000CBE00:64, sub_000CBE00:114 |
| 3D | MenuKey | `Back.pressed ? MenuKeyCancel : Start.pressed \|\| A.pressed ? MenuKeySelect : Y.pressed ? MenuKeyBack : DPadU.repeat \|\| LStickU.repeat ? MenuKeyUp : DPadD.repeat \|\| LStickD.repeat ? MenuKeyDown : DPadL.repeat \|\| LStickL.repeat ? MenuKeyLeft : DPadR.repeat \|\| LStickR.repeat ? MenuKeyRight : ShoulderL1.repeat ? MenuKeyLeftShift : ShoulderR1.repeat ? MenuKeyRightShift : -1` | same | sub_0006E5E0:12, sub_0006FED0:62, sub_001280A0:23 |
| 3E | MenuLeft | `MAX(DPadL, LStickL)` | same | sub_00125490:12, sub_00126610:13 |
| 3F | MenuRight | `MAX(DPadR, LStickR)` | same | sub_001254A0:12, sub_00126620:13 |
| 40 | MenuUp | `MAX(DPadU, LStickU)` | same | sub_001254B0:12, sub_00126630:13 |
| 41 | MenuDown | `MAX(DPadD, LStickD)` | same | sub_001254C0:12, sub_00126640:13 |
| 42 | MenuLeftShift | `ShoulderL1.held` | same | sub_001254D0:12, sub_00126650:13 |
| 43 | MenuRightShift | `ShoulderR1.held` | same | sub_001254E0:12, sub_00126680:13 |
| 44 | EditorHelp | `Back.pressed` | same | — |
| 45 | EditorCursorSnap | `ShoulderR1.held \|\| RStick.held` | same | — |
| 46 | EditorRotateLeft | `RStickL.held` | same | — |
| 47 | EditorRotateRight | `RStickR.held` | same | — |
| 48 | EditorRotateUp | `RStickU.held` | same | — |
| 49 | EditorRotateDown | `RStickD.held` | same | — |
| 4A | EditorRotateHold | `B.held \|\| White \|\| Black` | same | — |
| 4B | EditorZoomIn | `LStick.held \|\| White` | same | — |
| 4C | EditorZoomOut | `ShoulderL1.held \|\| Black` | same | — |
| 4D | EditorModeOrient | `ShoulderL1.held \|\| LStick.held` | same | — |
| 4E | EditorModeSlow | `X.held` | same | — |
| 4F | EditorModeFast | `ShoulderR1.held` | same | — |
| 50 | EditorModeFaster | `RStick.held` | same | — |
| 51 | EditorModeLeft | `DPadL.held \|\| LStickL.held` | same | — |
| 52 | EditorModeRight | `DPadR.held \|\| LStickR.held` | same | — |
| 53 | EditorModeUp | `DPadU.held \|\| LStickU.held` | same | — |
| 54 | EditorModeDown | `DPadD.held \|\| LstickD.held` | same | — |
| 55 | EditorTeleportAI | `ShoulderL1.held \|\| LStick.held` | same | — |
| 56 | PEAddEvent | `A.pressed` | same | — |
| 57 | PEStartPath | `A.pressed` | same | — |
| 58 | PEMoveNode | `A.held` | same | — |
| 59 | PEDeleteNode | `Y.pressed` | same | — |
| 5A | PEWaitForNoInput | `A.held \|\| B.held \|\| X.held \|\| Y.held` | same | — |
| 5B | CVToggleDisplayMode | `Y.pressed` | same | — |
| 5C | CVMoveCursor | `!A.held` | same | — |
| 5D | CVTriggerHeld | `A.held` | same | — |
| 5E | CVTriggerReleased | `A.released` | same | — |
| 5F | CVMoveModelChangeAxis | `Y.pressed` | same | — |
| 60 | CVMoveModelToggle | `!ShoulderR1.held && A.pressed` | same | — |
| 61 | CVMoveModelCancel | `ShoulderR1.held && A.pressed` | same | — |
| 62 | CVEditModelSelect | `A.pressed && !ShoulderL1.pressed` | same | — |
| 63 | CVEditModelHideMenu | `Start.pressed && !ShoulderL1.held && !ShoulderR1.held` | same | — |
| 64 | CVEditModelZeroValue | `A.pressed && ShoulderL1.pressed` | same | — |
| 65 | FEAdvance | `Start.pressed` | same | sub_0006E5F0:12, sub_0006FED0:19 |
| 66 | ReplayExit | `Start.pressed` | same | sub_000EE3B0:12, sub_000EF350:134 |
| 67 | ReplayPlay | `A.pressed` | same | sub_000EE3C0:12, sub_000EF350:111 |
| 68 | ReplayFForward | `ShoulderR1.pressed` | same | sub_000EE3D0:12, sub_000EF350:167 |
| 69 | ReplayFBackward | `ShoulderL1.pressed` | same | sub_000EE3E0:12, sub_000EF350:194 |
| 6A | ReplayStepForward | `B.pressed` | same | sub_000EE3F0:12, sub_000EF350:47 |
| 6B | ReplayStepSlow | `B.held` | same | sub_000EE400:12, sub_000EF350:70, sub_000EFB00:180 |
| 6C | ReplayCycleCamera | `Y.pressed` | same | sub_000EE410:12, sub_000EE800:22, sub_000EF350:235 |
| 6D | ReplayDebugLoad | `ShoulderL1.held && ShoulderR1.held && B.pressed` | same | — |
| 6E | ReplayDebugSave | `ShoulderL1.held && ShoulderR1.held && X.pressed` | same | — |
| 6F | NISSkip | `A.pressed \|\| Start.pressed` | same | sub_000F75C0:12, sub_000FC170:85 |
| 70 | UIStart | `Start.pressed` | same | sub_00075980:59, sub_00075A40:13, sub_00080730:141 |
| 71 | UISelect | `Back.pressed` | same | sub_00075A50:13, sub_00075C80:90 |
| 72 | UIUp | `DPadU.repeat \|\| LStickU.repeat` | same | sub_00075B20:13, sub_00075C80:15 |
| 73 | UIDown | `DPadD.repeat \|\| LStickD.repeat` | same | sub_00075B30:13, sub_00075C80:20 |
| 74 | UILeft | `DPadL.repeat \|\| LStickL.repeat` | same | sub_00075B40:13, sub_00075C80:25 |
| 75 | UIRight | `DPadR.repeat \|\| LStickR.repeat` | same | sub_00075B50:13, sub_00075C80:30 |
| 76 | UIUp2 | `RStickU.repeat` | same | sub_00075C80:35 |
| 77 | UIDown2 | `RStickD.repeat` | same | sub_00075C80:40 |
| 78 | UILeft2 | `RStickL.repeat` | same | sub_00075C80:45 |
| 79 | UIRight2 | `RStickR.repeat` | same | sub_00075C80:50 |
| 7A | UINext | `A.pressed \|\| Start.pressed` | same | sub_00075A60:13, sub_00075C80:55, sub_00080730:146 |
| 7B | UIPrevious | `B.pressed` | same | sub_00075A70:13, sub_00075C80:60 |
| 7C | UIOption | `Y.pressed` | same | sub_00075A80:13, sub_00075C80:70 |
| 7D | UIMisc | `X.pressed` | same | sub_00075A90:13, sub_00075C80:65 |
| 7E | UIRShift1 | `ShoulderR1.pressed` | same | sub_00075BA0:13 |
| 7F | UIRShift2 | `RStick.pressed` | same | sub_00075BB0:13 |
| 80 | UILShift1 | `ShoulderL1.pressed` | same | sub_00075BC0:13 |
| 81 | UILShift2 | `LStick.pressed` | same | sub_00075BD0:13 |
| 82 | UIRShift1Held | `ShoulderR1.held` | same | sub_00075BE0:13 |
| 83 | UIRShift2Held | `RStick.held` | same | sub_00075BF0:13 |
| 84 | UILShift1Held | `ShoulderL1.held` | same | sub_00075C00:13 |
| 85 | UILShift2Held | `LStick.held` | same | sub_00075C10:13 |
| 86 | UICheatMode | `ShoulderR1.held && ShoulderL1.held` | same | — |
| 87 | UICheatUp | `DPadU.pressed` | same | — |
| 88 | UICheatDown | `DPadD.pressed` | same | — |
| 89 | UICheatLeft | `DPadL.pressed` | same | — |
| 8A | UICheatRight | `DPadR.pressed` | same | — |
| 8B | UICheatButton1 | `A.pressed` | same | — |
| 8C | UICheatButton2 | `X.pressed` | same | — |
| 8D | UICheatButton3 | `Y.pressed` | same | — |
| 8E | UICheatButton4 | `B.pressed` | same | — |
| 8F | UICheatAnyKey | `DPadU.pressed \|\| DPadD.pressed \|\| DPadL.pressed \|\| DPadR.pressed \|\| A.pressed \|\| X.pressed \|\| Y.pressed \|\| B.pressed` | same | — |
| 90 | UICamZoom | `ShoulderL1 - ShoulderR1` | same | sub_00075C20:13, sub_00075C50:13, sub_00075C80:75 |
| 91 | UICamRotate | `RStickR - RStickL` | same | sub_00075C40:13, sub_00075C70:13, sub_00075C80:85 |
| 92 | UICamPan | `RStickU - RStickD` | same | sub_00075C30:13, sub_00075C60:13, sub_00075C80:80 |
| 93 | UIUpHeld | `DPadU.held \|\| LStickU.held` | same | sub_00075B60:13 |
| 94 | UIDownHeld | `DPadD.held \|\| LStickD.held` | same | sub_00075B70:13 |
| 95 | UILeftHeld | `DPadL.held \|\| LStickL.held` | same | sub_00075B80:13 |
| 96 | UIRightHeld | `DPadR.held \|\| LStickR.held` | same | sub_00075B90:13 |
| 97 | UINextHeld | `A.held \|\| Start.held` | same | sub_00075AA0:13 |
| 98 | UIPreviousHeld | `B.held` | same | sub_00075AB0:13 |
| 99 | UIOptionHeld | `Y.held` | same | sub_00075AC0:13 |
| 9A | UIMiscHeld | `X.held` | same | sub_00075AD0:13 |
| 9B | UINextReleased | `A.released \|\| Start.released` | same | sub_00075AE0:13 |
| 9C | UIPreviousReleased | `B.released` | same | sub_00075AF0:13 |
| 9D | UIOptionReleased | `Y.released` | same | sub_00075B00:13 |
| 9E | UIMiscReleased | `X.released` | same | sub_00075B10:13 |
| 9F | ScriptMenuKey | `DPadL.repeat \|\| LStickL.repeat ? ScriptMenuKeyLeft : DPadR.repeat \|\| LStickR.repeat ? ScriptMenuKeyRight : DPadU.repeat \|\| LStickU.repeat ? ScriptMenuKeyUp : DPadD.repeat \|\| LStickD.repeat ? ScriptMenuKeyDown : A.pressed ? ScriptMenuKeyPlay : B.pressed ? ScriptMenuKeyStop : Y.repeat ? ScriptMenuKeyPause : X.pressed ? ScriptMenuKeyResume : Back.pressed ? ScriptMenuKeyActiveToggle : Start.pressed ? ScriptMenuKeyExit : -1` | same | — |
| A0 | ScriptEditHelp | `B.pressed` | same | — |
| A1 | ScriptEditHeadingDelta | `(A.held \|\| B.held \|\| Y.held \|\| X.held \|\| ShoulderL1.held \|\| ShoulderR1.held) ? 0 : RStickR - RStickL` | same | — |
| A2 | ScriptEditPitchDelta | `(A.held \|\| B.held \|\| Y.held \|\| X.held \|\| ShoulderL1.held \|\| ShoulderR1.held) ? 0 : RStickU - RStickD` | same | — |
| A3 | ScriptEditFOVDelta | `A.held ? (DPadU - DPadD) : 0` | same | — |
| A4 | ScriptEditRollDelta | `ShoulderR1.held ? (DPadU - DPadD) : 0` | same | — |
| A5 | ScriptEditJitterDelta | `X.held ? (DPadU - DPadD) : 0` | same | — |
| A6 | ScriptEditJitterRollDelta | `Y.held ? (DPadU - DPadD) : 0` | same | — |
| A7 | ScriptEditManualForwardMove | `LStickU - LStickD` | same | — |
| A8 | ScriptEditManualSideMove | `LStickR - LStickL` | same | — |
| A9 | ScriptEditManualUpMove | `(A.held \|\| B.held \|\| Y.held \|\| X.held \|\| ShoulderL1.held \|\| ShoulderR1.held) ? 0 : DPadU - DPadD` | same | — |
| AA | ScriptEditTargetForwardMove | `LStickU - LStickD` | same | — |
| AB | ScriptEditTargetSideMove | `LStickR - LStickL` | same | — |
| AC | ScriptEditTargetUpMove | `(A.held \|\| B.held \|\| Y.held \|\| X.held \|\| ShoulderL1.held \|\| ShoulderR1.held) ? 0 : DPadU - DPadD` | same | — |
| AD | ScriptEditTargetCamDistDelta | `ShoulderL1.held ? (DPadU - DPadD) : 0` | same | — |
| AE | ScriptEditSubjectLeadDistDelta | `(A.held \|\| B.held \|\| Y.held \|\| X.held \|\| ShoulderL1.held \|\| ShoulderR1.held) ? 0 : DPadR - DPadL` | same | — |
| AF | ScriptEditSubjectLeadHeightDelta | `(A.held \|\| B.held \|\| Y.held \|\| X.held \|\| ShoulderL1.held \|\| ShoulderR1.held) ? 0 : DPadU - DPadD` | same | — |
| B0 | ScriptEditSubjectMoveCamForward | `ShoulderL1.held ? (DPadU - DPadD) : 0` | same | — |
| B1 | ScriptEditAlgoLeadDistDelta | `(A.held \|\| B.held \|\| Y.held \|\| X.held \|\| ShoulderL1.held \|\| ShoulderR1.held) ? 0 : DPadR - DPadL` | same | — |
| B2 | ScriptEditAlgoLeadHeightDelta | `(A.held \|\| B.held \|\| Y.held \|\| X.held \|\| ShoulderL1.held \|\| ShoulderR1.held) ? 0 : DPadU - DPadD` | same | — |
| B3 | ScriptEditAlgoCamDistDelta | `ShoulderL1.held ? (DPadU - DPadD) : 0` | same | — |
| B4 | ScreenCapture | `RStick.pressed && !ShoulderR1.held && !ShoulderL1.held` | same | — |
| B5 | VideoCapture | `LStick.pressed && !ShoulderR1.held && !ShoulderL1.held` | same | — |
| B6 | NetRiderAnalyzerToggle | `Black` | same | — |
| B7 | MemCardKey | `A.pressed ? MemCardSave : B.pressed ? MemCardLoad : Y.pressed ? MemCardCharSave : X.pressed ? MemCardCharLoad : A.held ? MemCardStats : -1` | same | — |
| B8 | TestCameraFB | `RStickU - RStickD` | same | — |
| B9 | TestCameraLR | `RStickR - RStickL` | same | — |
| BA | TestCameraOnOff | `ShoulderR1.pressed` | same | — |
| BB | ChaseCamZoom | `RStickU - RStickD` | same | — |
| BC | ChaseCamLR | `RStickR - RStickL` | same | — |
| BD | ChaseCam | `RStick.held` | same | — |
| BE | ChaseManualCamHeading | `LStickR - LStickL` | same | sub_0005CD10:12, sub_0005E580:56 |
| BF | ChaseManualCamPitch | `LStickU - LStickD` | same | sub_0005CD20:12, sub_0005E580:60 |
| C0 | ChaseManualCamStrafe | `RStickR - RStickL` | same | sub_0005CD30:12, sub_0005E580:64 |
| C1 | ChaseManualCamForward | `RStickU - RStickD` | same | — |
| C2 | ChaseManualCamFast | `RStick.held` | same | — |
| C3 | TestTerrainType | `ShoulderL1.pressed` | same | — |
| C4 | MissionDebugPlay | `A.pressed && !ShoulderL1.held` | same | — |
| C5 | MissionDebugPreview | `B.pressed` | same | — |
| C6 | MissionDebugRecord | `A.pressed && ShoulderL1.held` | same | — |
| C7 | MissionDebugAnyPressed | `DPadU > 0 \|\| DPadD > 0 \|\| DPadL > 0 \|\| DPadR > 0 \|\| A > 0 \|\| X > 0 \|\| Y > 0 \|\| B > 0 \|\| ShoulderL1 > 0 \|\| ShoulderR1 > 0 \|\| white > 0 \|\| black > 0` | same | — |
| C8 | VoipOnOff | `0` | same | — |
| C9 | ConsoleReset | `0` | same | — |
| CA | ReplayMenuUp | `DPadU.pressed` | same | sub_000C3E50:12, sub_000C6E60:34 |
| CB | ReplayMenuDown | `DPadD.pressed` | same | sub_000C3E60:12, sub_000C6E60:67 |
| CC | ReplayTimeLine | `X.pressed` | same | sub_000C3E70:12, sub_000C6E60:265 |

## 3. Race and gameplay actions

### 3.1 The rider input record and `sub_0001C430` (Player::GetInput)

`sub_0001C430` (`this` = Player rider, one arg = pointer to the **8-byte control record**
zeroed with `sub_0017AAE0`; `[rider+0xE70]` is that rider's controller slot) switches on
`sub_000217D0` = `[[rider+0x74C]+0xE64]` (0..12, 13-entry jump table at `0x1CCA8`) and reads
the actions with constant ids. The record is two dwords of bit fields:

- word 0 bits 12..19 = digital flags (per state, see below), bits 20..25 = 6-bit signed analog
  (`0x3F00000`), bits 26..31 = 6-bit unsigned analog (`CruiseCrouch`).
- word 1 bits 0..5 = `CruiseBrake`, bits 6..11 = `BoardPress`/`BoardPivot`/…, etc.
- analog values are quantised by `fmul [0x282268]` (= 31.0f) and `call 0x212388` (float→int),
  setters `sub_00015740` (word0 bits20-25), `sub_00016FE0` (word0 bits26-31), `sub_00015770`
  (word1 bits0-5), `sub_000157A0` (word1 bits6-11), then per-state ones at `sub_00017010` …

Per state (state → id:name → record field), extracted from the .s:

| state | actions read → destination |
|---|---|
| 0 (cruise) | 2E ResetPath→b12, 19 Handplant→b13, 11 JumpPressed→b14, 12 JumpHeld→b15, 13 BoostPressed→b16, 14 BoostHeld→b17, 05 AttackLeft→b18, 06 AttackRight→b19; floats 00 CruiseTurn, 01 CruiseCrouch, 02 CruiseBrake, 03 BoardPress |
| 1 (ollie/pivot) | 2E→b12, 13→b13, 14→b14, 11→b16, 12→b15, 16 OllieHeld→b17; floats 17 RailBalance, 00 CruiseTurn, 03 BoardPress, 04 BoardPivot |
| 2 (prewind) | 2E→b12, 12→b13, 14→b14; floats 08 PrewindSpin, 09 PrewindFlip, 07 PrewindTurn, 17 RailBalance |
| 3 (rail approach?) | 2E→b12, 13→b13, 14→b14; floats 00 CruiseTurn, 17 RailBalance |
| 4 (handplant) | 2E→b12, 19 Handplant→b13, 05 AttackLeft→b14, 06 AttackRight→b15; floats 00 CruiseTurn, 01 CruiseCrouch |
| 5 (air) | 2E→b12, 19→b13, 15 Tweak→b14, 0C LateSpin→b15; floats 0E Spin, 0F Flip, 0B AirAdjRotLR, 0A AirAdjRotFB, 03 BoardPress |
| 6 (start gate) | float 1A GateAnticipate only |
| 7 (grind) | 2E→b12, 11→b13, 12→b14, 13→b15, 14→b16; floats 17 RailBalance, 0D RailSpin, 03 BoardPress |
| 8 (wipeout) | 2E→b12, 10 WipeoutRecover→b13 |
| 9 | nothing (early out) |
| 10 | float 00 CruiseTurn |
| 11 (handplant balance) | 2E→b12, 19→b13, float 18 HandplantBalance |
| 12 (rail) | 2E→b12, 13→b13, 14→b14, float 17 RailBalance |

State meanings are inferred from the actions each block reads; the index itself is the rider
animation/move state (`[[rider+0x74C]+0xE64]`).

The trick actions are read through their own getters, also called by `sub_0001C430`:
`sub_0001BBC0` reads `0x1F..0x2D` (Trick1..Trick15), `sub_0001BD30` reads `0x1B..0x1E`
(UberGrind1..4).

### 3.2 The per-action getter bank

`sub_001BE00`..`sub_001BEF0` (float) and `sub_001BF00`..`sub_001BFB0` (bool) are 18+12 tiny
`push id; jmp sub_001B0F00/0F60` stubs, one per rider action among ids `0x00..0x2E`
(and `sub_001BBC0`/`sub_001BD30` for the 19 trick ids). Manifest `called_by` is empty for them:
they are referenced through tables/computed jumps (inference), not direct calls — do not
read "called_by: []" as "unused".

### 3.3 Camera

- Manual camera (`0x30..0x34` CameraTurn/Pitch/Move/Strafe/Boost, float): `sub_0005D020`
  (+ getters `sub_0005CCC0..sub_0005CD00`). Also read by the replay camera `sub_000EE800`
  (ids `0x30..0x33`) and `sub_000EE800` reads `0x6C` ReplayCycleCamera.
- Chase-manual camera (`0xBE..0xC0` ChaseManualCamHeading/Pitch/Strafe, float): `sub_0005E580`
  (+ getters `sub_0005CD10..CD30`).
- **Not statically read**: `0x2F` CameraActivate, `0x35..0x38` CameraInGame* and `0x39..0x3B`
  CameraNext/Prev/GoToStatCam, `0xBB..0xBD` ChaseCam* — registered in the map, but no code
  queries them with a literal id in this build (see §6).

### 3.4 Replay, NIS, intro movies

- Replay booleans `0x66..0x6C` (ReplayExit, Play, FForward, FBackward, StepForward, StepSlow,
  CycleCamera): `sub_000EF350` (the replay update), `sub_000EFB00` (`0x6B`), getters
  `sub_000EE3B0..EE410`; `0x6C` also in `sub_000EE800`.
- Replay timeline UI `0xCA..0xCC` (ReplayMenuUp/Down/TimeLine): `sub_000C6E60` (+ getters
  `sub_000C3E50..C3E70`).
- NIS skip `0x6F` (NISSkip = `A.pressed || Start.pressed`): `sub_000FC170`, `sub_000F75C0`.
- Intro/NIS movie player `sub_00080730`: `0x70` UIStart and `0x7A` UINext to skip.
- `0x6D` ReplayDebugLoad, `0x6E` ReplayDebugSave: not queried anywhere (debug-only ids).

## 4. Menu, back and pause actions

### 4.1 Frontend UI ids (`0x70..0x9E`)

The frontend reads the UI* family; the reader bank is `sub_00075980` (maps a direction index
0..7 to `0x72..0x79`), `sub_00075A40..sub_00075C40` (per-id bool/float stubs) and `sub_00075C80`
("is any UI button active": `0x72..0x7D`, `0x90..0x92`, `0x71`). Default-scheme meanings
(from `input.map`; Pro scheme differs only for the ids noted in the table):

| UI concept | id | Default binding | Pro binding |
|---|---|---|---|
| confirm (Next) | `0x7A` UINext | `A.pressed \|\| Start.pressed` | same |
| back/cancel | `0x7B` UIPrevious | `B.pressed` | same |
| select (Back button) | `0x71` UISelect | `Back.pressed` | same |
| up / down | `0x72` / `0x73` | `DPadU/D.repeat \|\| LStickU/D.repeat` | same |
| left / right | `0x74` / `0x75` | `DPadL/R.repeat \|\| LStickL/R.repeat` | same |
| up2..right2 | `0x76..0x79` | `RStickU/D/L/R.repeat` | same |
| option / misc | `0x7C` / `0x7D` | `Y.pressed` / `X.pressed` | same |
| shoulder click / hold | `0x7E..0x85` | R1/RStick/L1/LStick `.pressed` and `.held` | same |
| camera in UI | `0x90..0x92` | `L1-R1`, `RStickR-RStickL`, `RStickU-RStickD` | same |
| held / released variants | `0x93..0x9E` | `*.held`, `*.released` | same |
| start | `0x70` UIStart | `Start.pressed` | same |
| cheats | `0x86..0x8F` | L1+R1 mode, D-pad + face buttons | same |

`.pressed`/`.held`/`.repeat`/`.released` are the map language's edge properties (strings at
`0x2F543E`/`0x2F5448`/`0x2F5454`), so `UIUp` auto-repeats after a delay (`repeat`) while
`UIUpHeld` (`0x93`) is the plain held state.

### 4.2 MenuKey (`0x3D`, float) and FEAdvance (`0x65`, bool)

`MenuKey` is a numeric menu command, float result, cast with `0x212388`:

`-1` none · `0` up · `1` down · `2` left · `3` right · `4` left shift · `5` right shift ·
`6` select (`Start.pressed || A.pressed`) · `7` cancel (`Back.pressed`) · `8` back (`Y.pressed`).

Consumers: `sub_001280A0` (in-game screen key pump: stores the int at screen-manager +0x48 and
calls the active screen's vtable method +4) and the debug menu `sub_0006FED0` (which also polls
`0x65` FEAdvance = `Start.pressed` at +0x6FEE5; CLAUDE.md's "0x65 = confirm, 0x3D = up/down").
`sub_0006E5E0` / `sub_0006E5F0` are the generic float-MenuKey / bool-FEAdvance stubs.

In-game screen direction helpers: `sub_00125490..1254E0` and `sub_00126610..126680` read
`0x3E..0x43` (MenuLeft, MenuRight, MenuUp, MenuDown, MenuLeftShift, MenuRightShift) as floats
(`MAX(DPad, LStick)` / `Shoulder.held`).

### 4.3 Pause path (who opens `0x002981D8`)

1. `sub_000CC6C0` (in-game state update, called from `sub_000CC8F0`) at `0xCC825`:
   `push 0; call sub_000CBE00` → tests `al`.
2. `sub_000CBE00` (poll local pads) reads **`0x3C` MenuButton** with `sub_001B0F60`:
   - single-pad path `0x000CBE8E` (when `[[ingame+0x28]+0x601] != 0`): slot = `[0x369534]+esi*4+0xA8`,
     `esi = [[ingame+0x28]+0x24]`; `cmp dword ptr [0x39B1D4], 0` must hold;
   - 4-pad loop `0x000CBF19` otherwise (`sub_00051D90` maps a leader to a controller slot).
   Returns 1 and stores the pad index in `[ingame+0x218]` when a pad pressed MenuButton.
3. Guards in `sub_000CC6C0`: `[ingame+0x28]`'s first dword is 0 or >= 0xA; `[ingame+0x34]+0x70`
   != 1; `sub_000C61B0` true — it rejects when the UI text `"cOVTemplate_PauseMenu"` is already
   active (`sub_000C6180` looks it up in the text table `[[0x369534]+0x74]+0x48`).
4. `sub_001B11A0` (flush the pad sample ring), then `sub_000C6080` picks the in-game screen
   type: 6 if `[0x367A98]` (network game), 2 if `sub_001660D0`, 1 if `[0x367F90]` hi byte == 0
   and lo != 4, 4 if `[[0x369534]+0x74]+0x204 == 0xB`, 3 if `[0x367F90]` lo == 4, **else 5**.
5. `sub_000C4C20(5)` (`0x000C4D97` `mov dword ptr [edi], 0x2981D8`) creates the pause menu
   (vtable `0x002981D8`), the default in-game pause screen.
6. The pause menu is an in-game screen; its keys arrive through `sub_001280A0` (MenuKey `0x3D`).

`sub_000C9D30` (`push 0x3C; call sub_001B0F60; ret`) is a duplicate MenuButton stub with no
direct caller.

**For #64**: the game's own "menu/pause" action is `0x3C` MenuButton = `Start.pressed`
(`Button4`); binding a pad Back button to it (or injecting a Start press via `xbox_PadInject`)
pauses through the normal path. MenuButton is *not* the frontend confirm (that is UINext `0x7A`
= A or Start), so a Start-only menu button is safe outside races; in menus Start also confirms.

## 5. Controller settings storage

No per-button remap exists in this build: the action table is read-only from the two `.map`
files, and the Options → Controller screen only chooses between the two presets and toggles
one bit. Evidence:

- Screen construction: `sub_00091C30` builds the Options → Controller popup from template
  `"22control"` (`0x28BFFC`), title `kT_TITLEConfigureControllerXBOX` (`0x28B90C`, strings
  `title configure controller`, `help_controller`), SP title `title configure controllerSP`
  (`0x28BF90`), rows `controller1p`/`controller2p` (`kT_22Controller1PXBOX` / `2PXBOX`,
  `0x28BF2C`/`0x28BF04`), with two ON/OFF rows (`kT_CMNOff`/`kT_CMNOn` × widgets `"1lb"`,
  `"2lb"`) and two preset rows (`kT_20PresetDefault` `0x28BFE8` / `kT_OVRCMNPro` `0x28BFD8` ×
  widgets `"3lb"`, `"4lb"`). String constants `"CtrlXBOX_default"` (`0x28B634`) and
  `"CtrlXBOX_pro"` (`0x28B622`, length-prefixed `0A`) name the presets; `sub_000D7A30` reads
  `sub_00051F10(0)` and shows `CtrlXBOX_default` when the scheme is 0.
- Widget handler `sub_00091FE0`: widgets `"3lb"`/`"4lb"` → `sub_00051F30(0|1, value)`
  (`0x0009215F`); widgets `"1lb"`/`"2lb"` → `sub_00051E80(0|1, value)` (`0x00092044`,
  `0x000920C4`); sets dirty flag `[0x3684B3] = 1`. Popup refresh `sub_000908B0` shows the
  current toggle via `sub_00051E50`; row handler `sub_00090840` reads the scheme via
  `sub_00051F10` to show Default/Pro.
- **Record**: 6 × 0x20-byte records at `0x367FD0..0x36808F` (indexed through
  `sub_000510F0` → `[0x346400 + slot*4]`):

  | off | field | accessors |
  |---|---|---|
  | +0x00 | char name[12] (profile/preset name; empty → default used, `sub_00051CB0`) | `sub_00051000` copies 12 bytes |
  | +0x0C | controller slot id (-1 = none) | set `sub_00051020` / `sub_00051D50`; get `sub_00051050` / `sub_00051D90` / `sub_00051B80` |
  | +0x10 | flags dword: bit0/1 (bit1 = the ON/OFF "1lb"/"2lb" toggle; `help_vibration` strings) | `sub_00051E50`/`sub_00051E80` (bit1), `sub_00051EB0`/`sub_00051EE0` (bit3), `sub_00051060`/`sub_00051DB0` (bit2) |
  | +0x14, +0x15 | bytes | `sub_00051090`/`0x510B0`, `sub_00051DF0`/`0x51E10` |
  | +0x16 | **scheme byte**: 0 = Default (`input.map`), 1 = Pro (`input2.map`) | `sub_00051F10` / `sub_00051F30` |
  | +0x18, +0x1C | dwords | `sub_00051F50`/`0x51F70`, `sub_00051F90`/`0x51FB0` |

- **Mirror / save staging**: `0x345948..0x345A07` holds a copy of the same 6×0x20 records
  plus flags at `0x345958`. `sub_00050A10` copies each record's 12 bytes and bit 1 into the
  mirror; `sub_00050A60` copies the 0xC0 bytes back into `0x367FD0`; `sub_00051560` does the
  same copy-back when `[[0x368090]+6] != 0` (the options object `sub_00051500`, built by
  `sub_00051520`). `sub_00050A80` sets bit 1 on all six mirror records and clears the flags
  bytes (called by `sub_00051500` at object creation and by `sub_00091F50`). Boot init
  `sub_0004A5D0` zeroes `0x346400` (0x13 dwords), `0x345948` (0x30 dwords) and sets the
  default player→pad table at `0x346400` (both halves `0x346400`/`0x346418`) to
  `{0,1,2,3,4,5}`.
- **Applied at race load**: the rider manager `sub_000139C0` calls `sub_00051F10(playerIndex)`
  and stores `[0x369534] + scheme*4 + 0xB8` (i.e. `input.map` or `input2.map`) into the
  controller slot's map pointer `[slot+4]` (`0x00013AC0`, `0x00013B19`, `0x00013B4B`), then
  hands `slot` to the rider (`[rider+0xE70] = slot`, `0x00013B6F`; `0x00013AF7` in the
  network path). All action queries on that
  rider then evaluate the chosen map. So the scheme is applied per rider at creation; nothing
  re-reads it during a race.

## 6. Open questions / what to instrument next

- **Runtime confirmation of ids**: run with `RECOMP_ACTION_TRACE=1` (port wrapper on
  `sub_001B1460`/`sub_001B1410`, `src/ssx3_overrides.c:1045`) and match `[ACTION] b<id>@<state>`
  lines against §2. In particular check whether `0x35..0x3B`, `0x2F`, `0xBB..0xBD` ever appear
  (no static literal query was found — they may be dead, editor-only, or reached by a computed
  id we did not find).
- **Rider state names** (states 0..12 of `[[rider+0x74C]+0xE64]`): inferred from the actions
  each block reads; name them from the animation/move state table if needed.
- **Record fields +0x14/+0x15/+0x18/+0x1C and flags bit 1/bit 3**: bit 1 is the "1lb"/"2lb"
  ON/OFF row (vibration is the likely meaning, `help_vibration` strings); confirm by watching
  `0x367FE0..0x367FF6` while toggling the Controller screen (`tools\menu_test.ps1` cannot reach
  it; use a live session + `live.ps1 dump -Mem`).
- **Persistence**: whether the `0x345948` mirror lands in the UDATA save (the copy helpers were
  found; the save-file wire-up was not chased). Boot defaults are written by `sub_0004A5D0`
  (all schemes 0 → Default).
- **Pad report**: the game does not read a raw report: `sub_001B5BA0` wraps XAPI
  (`XInitDevices`/`XGetDevices` ordinals `0x27A78C`, `XInputGetState` `0x280B2B`, state 0x18
  bytes) per pad object (`0x5C` bytes, vtable `0x2F5920`, ctor `sub_001B5B40`), writes the
  sample into the 30-entry ring of `[0x36952C]` (`+0x2EE0` read, `+0x2EE4` write, `+0x2EE8` = 4
  pads, `+0x2EEC` pad objects; entry 0x190 bytes = 4 × 0x64) and `sub_000E1A80` refreshes each
  slot's variable table (`sub_001B11D0`) from it. `sub_001B5520` converts the report: bits 0..7
  → 0/1 floats, trigger bytes × `0x2EE888` (1/255), stick words × `0x2F5914` (1/32768).

### Ruled out

- A per-button remap UI in the shipped console build: the Controller screen constructs only
  two-press preset rows (Default/Pro) and two ON/OFF rows; the `.map` files are static data.
- A dedicated "pause" action id: the pause is `0x3C` MenuButton (Start) → `sub_000CBE00` →
  `sub_000CC6C0` → `sub_000C6080` → `sub_000C4C20(5)` → vtable `0x002981D8`.
- Reading the map by name at runtime for the actions: every action query in code is the
  2-arg bool/float API with a literal id (234 call sites, all with a constant push).
- `sub_001B0F20`/`sub_001B0F80` (10-arg wrappers to `sub_001B1560`/`sub_001B1620`) as an
  action query path: they are generic expression-evaluator entry points, no literal action ids.
