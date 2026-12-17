# The input map: `.map` format, InputMap object, evaluator and injection seams (static notes)

Static analysis of the retail PAL XBE (`default.xbe`, entry 0x00181AD2) for #47 (control
schemes / touch layouts). No builds or runs. Every address is a guest VA unless stated.
Disassembly: `decomp/asm/text/sub_XXXXXXX.s` (main checkout). Companion to
`docs/input-actions-notes.md` (action ids, names, Default/Pro bindings, presets, pad report).

**Evidence tags**: `[E]` = read off the instructions (or reproduced against the real files with
a re-implementation of the same algorithm); `[I]` = inference or unverified reading.

**Reproduced, not just read**: a throwaway Python parser/compiler/evaluator written from these
findings parses `data/config/input.map` (259 definitions) and `input2.map` (260), finds all 205
action names defined in both, compiles every action to bytecode, and agrees with a direct AST
evaluation on 6 random pad states × 205 actions with 0 mismatches per file. All numbers below
come from that run unless marked `[I]`.

## 1. Summary

- **The maps are text.** `data/config/input.map` and `input2.map` are an EA expression language
  (`name = expr;`), compiled **at boot** by `sub_000E0C00` into one flat bytecode buffer per map
  and a 205-entry id→offset table. There is no per-button table at runtime: an action is a
  small program evaluated by `sub_001B3C80` (33 opcodes, `R0..R63` float registers, 10-bit
  operand references into a per-pad channel table).
- **Inputs are 24 channels per pad** (`Button0..Button23`), built by `sub_001B5520` from the
  Xbox `XINPUT_STATE` (8 digital bits, 8 analog button bytes, 4 stick axes) and refreshed into a
  0x184-byte state table by `sub_001B11D0` each game update. Each channel exposes six fields:
  `value`, `held`, `pressed`, `released`, `repeat`, and a "selector" alias that resolves to
  `value` in the normal query path.
- **Expressions are powerful enough for combined and analog bindings**: `|| && ! == != < <= > >=
  + - * / ?:`, unary `-`, and 14 math functions (`max min pow atan2 atan sin cos exp log floor
  ceil abs sqrt minradian`). `MAX(A.pressed, X.pressed)` style combinations are ordinary. But
  the channel set is **fixed at 24**: an expression can re-wire/threshold/combine pad channels,
  it cannot create a new input source.
- **InputMap object**: 0x18 bytes — `{int count; uint32_t *idOff; void *parser; int cap, used;
  uint32_t *code;}`. The query path (`sub_001B1410`/`sub_001B1460`, the two functions the port
  already wraps for `RECOMP_ACTION_TRACE`) reads only `[map+4]` and `[map+0x14]`, with **no
  bounds or identity check**. A synthetic map therefore needs just a 205-entry offset table and
  a bytecode buffer; everything else is build-time bookkeeping.
- **Injection seams** (§6), cheapest first:
  1. **Feed a different `.map` to the game's own loader** (wrap the recompiled `sub_000E0C00`
     path argument, or intercept the file read of `data/config/input.map`) — the game parses and
     compiles our text with real allocation and lifetime. Highest value/effort.
  2. **Minimal synthetic InputMap in guest memory** (hand-assembled bytecode, or compiled from
     our text offline) and swap `[0x369534]+0xB8` (Default) / `+0xBC` (Pro). Two pointer fields
     matter at query time; must survive the manager destructor's `free` of the map struct at
     exit.
  3. **Patch a loaded map in place** after `sub_000E0C00` (rewrite an action's words, pad with
     the `0x20` terminator) — no allocator or lifetime work, but must hand-encode bytecode and
     match the existing word span (or repoint `[map+4][id]` to a new buffer).
  4. No "add binding" API is used by the game; `sub_001B1370` needs the parser context that
     `sub_001B1700` frees, and the extended API (`sub_001B1500`, `sub_001B0F20/0F80`,
     `sub_001B14D0/14E0`) has zero callers.
  5. For *producing* the input itself the map is not needed: the toolkit's pad override
     (`xbox_pad_override`, used by `touch_pad.c`; `xbox_PadInject` for scripts) already
     synthesizes all 24 channels before the guest sees them. The map layer only decides which
     channels, modifiers and thresholds drive which action.

## 2. The `.map` text format

### 2.1 Loading and preprocessing `[E]`

`sub_000E0C00(path)` → `sub_001B4AC0(path)`:
- `sub_001B4AC0` splits the path at the last `/` (dir + file), allocates a char buffer
  (`PreProcBuf`, 0x2f546c, initial cap 0x800), and calls `sub_001B4770(dir, file)`.
- `sub_001B4770` opens the file (`sub_001765E0`), then `sub_001B44C0` copies it char by char into
  the buffer: `//` to EOL and `/* ... */` are skipped; `#...` goes to `sub_001B4820` which
  handles `#include "file"` (recursive `sub_001B4770`) and otherwise reports
  `malformed pre-processor line`; `sub_001B2E60` emits `# %d "%s"\n` line markers (diagnostics
  only). The buffer is copied to an exact-size allocation and returned with its length.

### 2.2 Grammar `[E]`

The file is a sequence of definitions; the parser (`sub_001B53A0` → `sub_001B5270` per
statement) accepts:

```
file      := statement* EOF
statement := IDENT '=' expr ';'                       // 0x1B5270; errors otherwise
expr      := or_expr ( '?' expr ':' expr )?            // sub_001B4FA0 (right-assoc), node 5
or_expr   := and_expr ( '||' and_expr )*               // sub_001B4EC0, node 6
and_expr  := cmp_expr ( '&&' cmp_expr )*               // sub_001B4DE0, node 7
cmp_expr  := add_expr ( ('>'|'>='|'<'|'<='|'=='|'!=') add_expr )*   // sub_001B4BD0, nodes 8..0xD
add_expr  := mul_expr ( ('+'|'-') mul_expr )*          // sub_001B49C0, nodes 0xE/0xF
mul_expr  := unary ( ('*'|'/') unary )*                // sub_001B45F0, nodes 0x10/0x11
unary     := '+' unary | '-' unary | '!' unary | primary   // sub_001B2FB0, nodes 0x12/0x13
primary   := NUMBER
           | '(' expr ')'
           | ident [ '.' ident ]                       // '.' modifier
           | func1 '(' expr ')'
           | func2 '(' expr ',' expr ')'
ident     := [A-Za-z_][A-Za-z0-9_]*                    // case-insensitive (stricmp 0x214246)
NUMBER    := digit+ ['.' digit*] [( 'e'|'E' ) ['+'|'-'] digit+] ['f'|'F']   // strtod(f) 0x212B49
```

Lexer token numbers (`sub_001B1E70`; parser dispatch table 0x1B33FC/0x1B33A8) `[E]`:

| tok | meaning | tok | meaning | tok | meaning |
|---|---|---|---|---|---|
| 2 | identifier | 14 | `>` | 22 | `*` |
| 3 | `=` | 15 | `>=` | 23 | `/` |
| 4 | `.` | 16 | `<` | 24 | `!` |
| 5 | `;` | 17 | `<=` | 25..38 | function keywords |
| 6 | `?` | 18 | `==` | | (below) |
| 7 | `:` | 19 | `!=` | | |
| 8 | `,` | 20 | `+` | | |
| 9 | `(` | 21 | `-` | | |
| 10 | `)` | | | | |
| 11 | number | | | | |

Function keywords → ids `[E]` (25..38 map to ids 0x14..0x21):

| keyword | id | args | | keyword | id | args |
|---|---|---|---|---|---|---|
| `max` | 0x14 | 2 | | `atan` | 0x18 | 1 |
| `min` | 0x15 | 2 | | `sin` | 0x19 | 1 |
| `pow` | 0x16 | 2 | | `cos` | 0x1A | 1 |
| `atan2` | 0x17 | 2 | | `exp` | 0x1B | 1 |
| | | | | `log` | 0x1C | 1 (ln) |
| | | | | `floor` | 0x1D | 1 |
| | | | | `ceil` | 0x1E | 1 |
| | | | | `abs` | 0x1F | 1 |
| | | | | `sqrt` | 0x20 | 1 |
| | | | | `minradian` | 0x21 | 1 |

`minradian` (0x2f5508, spelled exactly that) is angle wrap into [-π, π):
`x − 2π·floor(x/(2π) + 0.5)` (`sub_00013F70`; constants 1/(2π) 0x2821bc, 0.5 0x2821b8,
2π 0x2821b4).

### 2.3 Identifiers `[E]`

In `primary` (`sub_001B2FB0` at 0x1B2FE9) an identifier is classified in this order:

1. **built-in channel name** `button<N>` (case-insensitive, `sub_001B1D10`): N 0..0x39B (924)
   accepted; creates node type 2. At runtime only channels `< state->count` exist (= 24, §3);
   operands are 10 bits, so N > ~154 aliases after masking — do not use beyond 23.
2. **extra built-ins** (`sub_001B1D80`): `padtype` → index 0, `arg<N>` N<8 → index 1+N,
   `config<N>` N<23 → index 9+N. Node type 3; variable index `0x40 + index`. See §3.4.
3. **named definition** (`sub_001B18B0`, case-insensitive linear search of entries at
   `ctx+0x80E4`, stride 0x44): node type 1. If the definition's AST is a numeric constant the
   parser inlines the constant (node type 4, 0x1B3130). Forward references are *not* resolved
   (lookup is of already-parsed statements only); self-reference is the error
   `Recursive identifier definition.`

An optional `.modifier` follows any identifier (`sub_001B1820`, case-insensitive):

| modifier | id | source |
|---|---|---|
| `value` | 0 | 0x2f5464 |
| `held` | 1 | 0x2f545c |
| `pressed` | 2 | 0x2f5454 |
| `released` | 3 | 0x2f5448 |
| `repeat` | 4 | 0x2f5440 |
| (none) | 5 | default |

**Named definitions are macros** `[E]`: a node type 1 is compiled by expanding the definition's
AST inline (there is no runtime variable). The modifier is a *property selector* that
propagates down the expansion: in the compiler a named reference sets `selector = its modifier
(or the incoming selector when none)` and compiles the referenced AST with it; a channel leaf
with no explicit modifier takes that selector (node type 2 handler 0x1B34D3:
`field = [node+8]; if field == 5: field = selector`). So `JumpPressed = A.pressed` becomes
`Button8.pressed`; `CameraTurn = -Turn` expands `Turn`'s `MAX(DPadR, LStickR) - MAX(DPadL, ...)`
with the selector; and `Turn.pressed` would push `.pressed` into every bare leaf. The shipped
maps only use modifiers on buttons.

Built-in `config/arg/padtype` leaves ignore the modifier (`[E]`; node type 3 handler never looks
at the selector).

### 2.4 What the shipped files contain `[E]`

| | input.map (A, Default) | input2.map (B, Pro) |
|---|---|---|
| definitions | 259 | 260 (`LookBack` extra) |
| action names from the loader table (205 ids, 0x00..0xCC) | all present | all present |
| helper definitions not action ids | 54 | 55 |
| duplicate names | 0 | 0 |
| compiled words over the 205 actions | 789 (3,156 B) | 829 (3,316 B) |
| average / max words per action | 3.85 / 48 (`0xC7` MissionDebugAnyPressed) | 4.04 / 48 |
| definitions differing A vs B | 39 | |
| AST node types used (counts, A) | named ref 505, const 61, `&&` 80, `||` 94, `>` 12, `-` 51, `+` 1, `*` 3, unary `-` 1, `!` 50, ternary 39, `max` 12, channel 24 | adds `<`, `abs` |

All helper names (the 54): `DPadU..Button23` (24 channels), `Turn`, `Tilt`, `FrameAdvance`,
`FrameAdvanceToggle`, `PauseMode`, `MenuKey*` (9 constants), `UIProgressiveHeld`,
`ScriptMenuKey*` (10), `MemCard*` (5), `LookBack` (B only).

Note `MAX(DPadU, LStickU)` style arguments in the map are the *function* `max`; `||` and `&&`
are short-circuit and return 1.0/0.0.

## 3. Inputs: pad state → 24 channels → variables

### 3.1 The pad sample `[E]`

`sub_001B5BA0` (pad object vtable method) calls `XInputGetState`-style HLE (`sub_00280B2B`)
into a 0x18-byte `XBOX_INPUT_STATE` buffer, copies it into a 6-dword stack block, and calls
`sub_001B5520` with (block, out-floats, …). Layout (matches the toolkit's
`src/input/xinput_xbox.h` `XBOX_INPUT_STATE`, 24 bytes):

| off | field |
|---|---|
| +0x00 | DWORD dwPacketNumber (unused by the converter) |
| +0x04 | WORD wButtons (bits 0..7 read: DPadU, DPadD, DPadL, DPadR, Start, Back, LThumb, RThumb) |
| +0x06..+0x0D | BYTE bAnalogButtons[8]: A, B, X, Y, Black, White, LTrigger, RTrigger (0..255) |
| +0x0E | SHORT sThumbLX |
| +0x10 | SHORT sThumbLY (+ = up) |
| +0x12 | SHORT sThumbRX |
| +0x14 | SHORT sThumbRY (+ = up) |

### 3.2 Conversion `sub_001B5520` → 24 floats `[E]`

Output array `out[0..23]` (0x60 bytes), then a calibration pass:

| channel | map name | computed from | value |
|---|---|---|---|
| 0..7 | `Button0..Button7` | bits 0..7 of `wButtons` | 0.0 / 1.0 |
| 8..15 | `Button8..Button15` | `bAnalogButtons[0..7]` (A,B,X,Y,Black,White,ShoulderL1,ShoulderR1) | byte × 1/255 (const 0x2EE888) |
| 16, 17 | `Button16` LStickR, `Button17` LStickL | `sThumbLX` positive / negative | x × ±1/32768 (consts 0x2F5914 / 0x2F5910) |
| 18, 19 | `Button18` LStickU, `Button19` LStickD | `sThumbLY` positive / negative | same |
| 20, 21 | `Button20` RStickR, `Button21` RStickL | `sThumbRX` positive / negative | same |
| 22, 23 | `Button22` RStickU, `Button23` RStickD | `sThumbRY` positive / negative | same |

Calibration pass at 0x1B5823: 3 records of 8 (zero, min) float pairs at 0x2F5850, stepping the
output pointer in blocks of 8 floats:

| channels | table | transform |
|---|---|---|
| 0..7 | 0x2F5850 | all zero → unchanged |
| 8..15 | 0x2F5890 | `(v − 0.3) / 0.7`, clamped up to 0.001; `v == 0` skipped (stays 0) |
| 16..23 | 0x2F58D0 | `(v − 0.4) / 0.6`, clamped up to 0.0; `v == 0` skipped |

So sticks have a **0.4 deadzone with rescale to 1.0** and the analog buttons/triggers a 0.3 one;
digital bits 0..7 are plain 0/1. `Button16..23` are always non-negative half-axes; the map
subtracts the pairs (`LStickR - LStickL`).

### 3.3 Per-pad state table and fields `[E]`

`sub_001B11D0(state, values)` refreshes one state table from its 24 floats. Table layout
(`0x184` bytes = 4 + 24×0x10; allocated per pad in the manager ctor at `[0x369534]+0x98+i*4`):

```
+0x0000  int count                                   // 24
+0x0004  entry[count], 0x10 bytes each:
           +0x00 float value
           +0x04 u8 pressed    +0x05 u8 released
           +0x06 u8 held       +0x07 u8 repeat
           +0x08 u32 repeatTimer   +0x0C u32 frames
```

Refresh (per entry, `i` = channel):
- If `frames < 3`: `frames++`, `pressed = released = 0` (edge detection suppressed for 3
  refreshes after the table is created or an edge fires). Otherwise `now = (value != 0)`:
  if `now == held` → `pressed = released = 0`; else `held = now`, set `pressed = 1` (rising) or
  `released = 1` (falling), `frames = 0`.
- Repeat (while `held`): if `repeatTimer == 0` → `repeat = 1`, `repeatTimer = 0x18` (24); else
  `repeatTimer--`; when it reaches 0 → `repeat = 1`, `repeatTimer = 0x0C` (12); else `repeat = 0`.
  `held == 0` → `repeat = 0`, timer = 0. (Because the press tick enters with timer 0,
  `repeat` and `pressed` are both 1 on the rising tick; `[I]` on the practical effect, the code
  is `[E]`.)
- The values come from the 30-entry sample ring of the pad manager (`[0x36952C]`, `+0x2EE0` read
  index, `+0x2EE4` write index, `+0x2EE8` pad count, `+0x2EEC` pad objects; entry 0x190 bytes =
  4 × 0x64 record = dword count (0x18) + 24 floats). `sub_000E1A80` (the per-update input
  refresh) runs the four slots through `sub_001B1140/1120` → `sub_001B11D0`.

### 3.4 Variable index space (10-bit operand) `[E]`

```
0x000..0x03F  R0..R63            eval scratch registers (ctx+0x08 + 4*i)
0x040..0x05F  aux variables      ctx+0x108 + 4*(i-0x40)
0x060 + 6*ch + field             channel ch, field 0..5  (ch = (v-0x60)/6, field = (v-0x60)%6)
```

- fields: 0 value, 1 held, 2 pressed, 3 released, 4 repeat, 5 selector.
- field 5 re-dispatches on `evalCtx[0]` (selector): 0..4 → that field; >5 → 0.0; the normal
  bool/float queries set selector = 0, so field 5 behaves as `value`. That is why every bare
  `ButtonN` (`field = 5` by default) reads the analog value.
- `ch >= state->count` reads 0.0 for every field.
- aux index 0 (index 0x40, `padtype`) is hard-wired to 0.0 (`sub_001B1960` returns constant 0
  for index 0). Indices 0x41..0x48 (`arg0..7`) are the 8 float arguments of the uncalled
  10-argument query wrappers (`sub_001B1560/1620`, see §4.4). Indices 0x49..0x5F (`config0..22`)
  are in the same stack frame at ctx+0x12C.. and are **never written** by any of the four query
  entry points: `[E]` that the frame is not initialised there (only `ctx[0]` is cleared by
  `sub_001B1940`), `[I]` that `config*` is dead/unfinished data. Nothing in either shipped map
  uses any `arg/config/padtype` name.

## 4. The InputMap object

### 4.1 Layout (0x18 bytes, tag `"InputMap"` 0x2deac8) `[E]`

| off | type | meaning |
|---|---|---|
| +0x00 | int | `count` = 0xCD (205) — set by `sub_001B12B0(map, count)`, used only to size the table there |
| +0x04 | uint32_t* | `idOff[count]`: dword offset into `code` for action id; -1 (0xFFFFFFFF) until `sub_001B1370` fills it. Table tag `"InputMapTable"` (0x2f5404) |
| +0x08 | void* | parser context (0x109E8 B, tag `"InputParser"` 0x2f5414) while the map is being built; freed and NULLed by `sub_001B1700` |
| +0x0C | int | `cap` dwords of `code` (grows by 0x400 dwords in `sub_001B1370`; allocation tag `"TempOpCodes"` 0x2f5420) |
| +0x10 | int | `used` dwords of `code` |
| +0x14 | uint32_t* | `code`: the bytecode buffer (after finalise, tag `"InputOpCodes"` 0x2f542c; exact size = used×4) |

`sub_001B12B0`: `count = arg`; `idOff = alloc(count*4)`; `memset(idOff, 0xFF, count*4)`;
`parser = cap = used = code = 0`.

### 4.2 Build script `sub_000E0C00(path)` `[E]`

1. `sub_001B4AC0(path)` → preprocessed source buffer (len via out-param).
2. `alloc(0x18, "InputMap")` (`sub_001A9BD0`) → the map; `sub_001B12B0(map, 0xCD)`.
3. `sub_001B1320(map, buf, len)`: `alloc(0x109E8, "InputParser")` → `sub_001B53D0` initialises it
   and calls `sub_001B53A0` which lexes and parses every `name = expr;` into the symbol table:
   count at `ctx+0x80E0`, entries at `ctx+0x80E4`, stride 0x44 (`char name[0x40]`, `AST* root` at
   +0x40); capacity 512 entries (up to `ctx+0x108E4`, the "currently defining" recursion-guard
   pointer). Also initialises the free-register stack `ctx+0x108E8` (63 dwords) / count
   `ctx+0x109E4`, the AST-node free list at `ctx+0xDC`. Result stored at `[map+8]`.
4. free the source buffer.
5. 205 × `sub_001B1370(map, id, name)`: if `cap - used < 0x100` reallocate `cap += 0x400` dwords
   and copy; `idOff[id] = used`; `n = sub_001B46F0(parserCtx, name, code + used*4, cap - used,
   5)`; `used += n`. `sub_001B46F0` looks the name up (`sub_001B18B0`; `unknown identifier '%s'`
   and returns -1 if missing — which would *decrement* `used` in the caller `[E]`, so a map
   missing an action name silently corrupts the layout), compiles the definition with output
   slot 0 (→ `R0`), appends the `0x20` terminator word, returns the word count including it.
6. `sub_001B1700` (finalise): free `parserCtx`, `[map+8] = 0`; allocate `used×4` (`"InputOpCodes"`),
   copy `code`, free the temp buffer, `code = new`, `cap = used`. Returns.

### 4.3 Query path `[E]`

`sub_001B0F60(slot, id)` (bool) / `sub_001B0F00(slot, id)` (float) — thin `this=slot` wrappers:

```
edx = [slot+0]        ; state table (0x184 bytes)
ecx = [slot+4]        ; InputMap*
push id ; push edx ; call sub_001B1460 (bool) / sub_001B1410 (float)
```

`sub_001B1410/1460(map, state, id)`: allocate a 0x188-byte eval frame, `sub_001B1940` clears
`ctx[0]`; `off = [map+4][id]`; `expr = [map+0x14] + off*4`;
`sub_001B3C80(ecx = &ctx, state, expr)`; float returns `st(0)`; bool returns `value != 0.0`
(`[E]`; NaN counts as true).

**What the query path reads**: only `[map+4]` (id table), `[map+0x14]` (code), and `[map+4][id]`.
It never reads `[map+0]` (count), `[map+8]`, `[map+0xC]`, `[map+0x10]`, and does **no** bounds
or null check on id, offset or map. A synthetic map's minimum viable contents are therefore
`+0x04` (or anything readable as `idOff`) and `+0x14` (code), with every id the game queries
mapped to a valid word offset.

### 4.4 Extended (uncalled) API `[E]`

| function | signature | note |
|---|---|---|
| `sub_001B0F20` / `0F80` | (slot, id, selector, arg0..arg7 floats) → float/bool | 10-arg wrappers to `sub_001B1560/1620`; `selector` goes to `ctx[0]`, `arg0..7` to aux 0x41..0x48. **No callers in the build** |
| `sub_001B1500` | (map, path) | re-load definitions from a file into an existing map (allocates a new parser ctx at `[map+8]`) — no callers |
| `sub_001B14D0` / `14E0` | set `ctx[0]` / set aux variable `ctx[0x108+4*idx]` | no callers |
| `sub_001B1300` | (map) frees `[map+4]` and `[map+0x14]` | the InputMap destructor; **no callers** (see §4.5) |

### 4.5 Ownership and lifetime `[E]`

- Manager `[0x369534]` (ctor `sub_000E1DB0`, dtor `sub_000E2060`):
  - `+0x98..+0xA4`: 4 per-pad state tables (0x184 B each, allocated in the ctor).
  - `+0xA8..+0xB4`: 4 pointers to 8-byte slot records `{state*, map*}` (allocated in `sub_000E2220`:
    `[rec] = stateTbl, [rec+4] = map A`).
  - `+0xB8`: InputMap A; `+0xBC`: InputMap B. Loaded in `sub_000E2220` by
    `sub_000E0C00("data/config/input.map")` (literal 0x2dec50) and
    `sub_000E0C00("data/config/input2.map")` (literal 0x2dec38).
  - `sub_000E2060` frees `[+0xB8]` and `[+0xBC]` with `sub_001A9C60` (a plain heap free that
    does not call `sub_001B1300`), then deallocates the pad manager etc. The map arrays
    (`idOff`, `code`) are never freed — process-lifetime data by design (`[I]`: shutdown leak,
    harmless).
- **Scheme selection overwrites the slot's map pointer**: `sub_000139C0` (rider creation) at
  0x13AC0/0x13AC7 (and 0x13B4B/0x13B52): `scheme = sub_00051F10(player)`; `slot =
  [mgr + ctrlsSlot*4 + 0xA8]`; `map = [mgr + scheme*4 + 0xB8]`; `[slot+4] = map`; rider+0xE70 =
  slot. So every rider re-points its controller slot at A or B at race load.
- **The frontend reads through a slot record too**: UI input class (vtable 0x2897C8; methods
  0x75980..0x75C80) stores a slot-record pointer at `+0x18`, set by virtual method `0x75DA0`
  (`[this+0x18] = [mgr + pad*4 + 0xA8]`, `[this+8] = pad`). All UI actions (`UINext`, `UIUp`,
  …) evaluate that slot's map. Consequence: swapping A/B affects both UI and riders; a
  per-player map needs writing `[slot+4]` again after each `sub_000139C0`.

## 5. Evaluator and compiler

### 5.1 Evaluator `sub_001B3C80(ecx=&ctx, state, exprWords)` `[E]`

Eval frame (0x188 bytes, on the query's stack):

| off | meaning |
|---|---|
| +0x00 | dword selector (0 from `sub_001B1410/1460`; arg3 of `sub_001B1560/1620`) |
| +0x04 | `state` pointer (the slot's 24-channel table) |
| +0x08 | `R[0..63]` float registers (0x100 bytes) |
| +0x108 | aux variables 0x40..0x5F (0x80 bytes; 0x40 = const 0.0, 0x41..0x48 = arg0..7, rest unwritten) |

Loop: fetch `w = expr[pc++]`; `op = w & 0x3F`; `op > 0x20` → skip (NOP); dispatch via table
`0x1B4430` (33 entries, op 0..0x20). Operands are in the same dword:

```
bits  5.. 0  opcode
bits 11.. 6  A  (6-bit destination register; also the 6-bit register for op 0)
bits 21..12  B  (10-bit variable/register index; op 2 uses bits 15..6 as its 10-bit index)
bits 31..22  C  (10-bit variable/register index)
op 0 (LC):   next dword = raw 32-bit little-endian float bits
op 2 (JZ):   bits 31..16 = unsigned forward word offset
op 3 (JMP):  bits 31..16 = unsigned forward word offset
```

Full opcode set (33) `[E]`:

| op | mnemonic | operands | result | AST node type(s) → it |
|---|---|---|---|---|
| 0x00 | LC | R[A], next=imm32 | R[A] = bits as float | 4 (numeric constant) |
| 0x01 | MOV | R[A], V[B] | R[A] = V[B] | 2/3 leaf at root or with explicit out slot |
| 0x02 | JZ | V[B], off16 | if V[B]==0.0: pc += off16 | 5 (ternary `?:`) |
| 0x03 | JMP | off16 | pc += off16 | 5 |
| 0x04 | OR | R[A],B,C | (V[B]!=0 \|\| V[C]!=0) ? 1 : 0 | 6 (`\|\|`) |
| 0x05 | AND | R[A],B,C | (V[B]!=0 && V[C]!=0) ? 1 : 0 | 7 (`&&`) |
| 0x06 | GT | R[A],B,C | V[B] > V[C] ? 1 : 0 | 8 (`>`) |
| 0x07 | GE | | V[B] >= V[C] | 9 (`>=`) |
| 0x08 | LT | | V[B] < V[C] | 0xA (`<`) |
| 0x09 | LE | | V[B] <= V[C] | 0xB (`<=`) |
| 0x0A | EQ | | V[B] == V[C] | 0xC (`==`) |
| 0x0B | NE | | V[B] != V[C] | 0xD (`!=`) |
| 0x0C | ADD | | V[B] + V[C] | 0xE (`+`) |
| 0x0D | SUB | | V[B] − V[C] (`fsubr`) | 0xF (`-`) |
| 0x0E | MUL | | V[B] × V[C] | 0x10 (`*`) |
| 0x0F | DIV | | V[B] ÷ V[C] (`fdivr`) | 0x11 (`/`) |
| 0x10 | MAX | | max(B,C) (fcomp, keep larger) | 0x14 `max()` |
| 0x11 | MIN | | min(B,C) | 0x15 `min()` |
| 0x12 | POW | | exp(C·ln B) | 0x16 `pow()` |
| 0x13 | ATAN2 | | atan2(B,C) (`fpatan`) | 0x17 `atan2()` |
| 0x14 | ATAN | R[A],B | atan(B) | 0x18 `atan()` |
| 0x15 | SIN | | sin(B) | 0x19 `sin()` |
| 0x16 | COS | | cos(B) | 0x1A `cos()` |
| 0x17 | EXP | | exp(B) (`sub_00213850`) | 0x1B `exp()` |
| 0x18 | LOG | | ln(B) (`fyl2x`) | 0x1C `log()` |
| 0x19 | FLOOR | | floor(B) (`frndint` + adjust) | 0x1D `floor()` |
| 0x1A | CEIL | | ceil(B) | 0x1E `ceil()` |
| 0x1B | ABS | | abs(B) (clear sign bit) | 0x1F `abs()` |
| 0x1C | SQRT | | sqrt(B) | 0x20 `sqrt()` |
| 0x1D | RADIAN | | B − 2π·floor(B/2π + 0.5) | 0x21 `minradian()` |
| 0x1E | NEG | | −B (`fchs`) | 0x12 unary `-` |
| 0x1F | ISZERO | | (B == 0.0) ? 1 : 0 | 0x13 unary `!` |
| 0x20 | RET | — | return R[0] (program terminator) | appended by `sub_001B46F0` |

Comparisons compute with `fcomp`/`fucompp` and produce float 1.0/0.0; NaN compares false except
`!=` (NaN != x → 1) `[E]`; bool query (`sub_001B1460`) returns 1 for NaN `[E]`.
`OR`/`AND` test `!= 0` (NaN counts as true) `[E]`.

Opcodes actually used by the shipped maps: 14 in `input.map` (0x00,0x01,0x02,0x03,0x04,0x05,
0x06,0x0C,0x0D,0x0E,0x10,0x1E,0x1F,0x20), 16 in `input2.map` (adds 0x08 `<` and 0x1B `abs`).

### 5.2 AST node types and parser entry points `[E]`

| node | parser fn | | node | parser fn |
|---|---|---|---|---|
| 1 named ref (+4 sym, +8 prop) | `0x1B3130` | | 0xC `==`, 0xD `!=` | `0x1B4BD0` |
| 2 channel leaf (+4 index, +8 field) | `0x1B2FE9` | | 0xE `+`, 0xF `-` | `0x1B49C0` |
| 3 aux leaf (+4 index) | `0x1B1D80` | | 0x10 `*`, 0x11 `/` | `0x1B45F0` |
| 4 constant (+4 float) | number / folded | | 0x12 unary `-` | `0x1B31A4` |
| 5 ternary (+4 cond,+8 then,+0xC else) | `0x1B4FA0` | | 0x13 `!` | `0x1B31E3` |
| 6 `\|\|` (+4/+8) | `0x1B4EC0` | | 0x14..0x17 `max min pow atan2` | `0x1B29D0` |
| 7 `&&` | `0x1B4DE0` | | 0x18..0x21 1-arg functions | `0x1B5090` |
| 8 `>`, 9 `>=`, 0xA `<`, 0xB `<=` | `0x1B4BD0` | | | |

Constant folding at parse time `[E]`: unary `-`/`!` on a constant fold in place (`fchs`,
`!=0 ? 0 : 1`); the comparison chain (`0x1B4BD0`) and `&&`/`||` chain
(`0x1B4DE0`/`0x1B4EC0`) fold constant operands and short-circuit (e.g. `0 && x` frees `x`);
ternary with a constant non-zero condition keeps only the taken branch (`0x1B503C`); the
2-arg and 1-arg function parsers fold constant arguments. AST nodes are allocated from a free
list in `ctx+0xDC` (`sub_001B1760`, freed with `sub_001B1780`).

### 5.3 Compiler `sub_001B3430` `[E]`

Signature: `int compile(ctx, node, int *outSlot, uint32_t *dest, int maxWords, int selector)`
(`ecx` = parser ctx; args node, &outSlot, dest, max, flags=selector (5 at top level); returns
words written or −1). Output slot convention: the caller passes a slot containing the register
to write, or −1 to let the node choose; the top-level call from `sub_001B46F0` passes **0**, so
the root result always lands in `R0` and opcode 0x20 returns it.

- **numeric const (4)**: if slot<0 pop a register from the free stack (`ctx+0x108E8`, pop order
  1,2,3,…); emit `LC R[slot&0x3f], imm32` (2 words).
- **channel leaf (2)**: `field = [node+8]==5 ? selector : [node+8]`; `var = 0x60 + 6*index +
  field`. If slot<0: set `*outSlot = var` and emit **0 words** (the parent's operand is the
  variable index directly). Else emit `MOV R[slot&0x3f], V[var]` (1 word).
- **aux leaf (3)**: `var = 0x40 + index`; same pattern (slot<0 → 0 words; else `MOV`).
- **named ref (1)**: set `selector = [node+8]==5 ? incoming : [node+8]`, compile the symbol's
  AST with the same slot/dest/max (inlining, 0 words of its own).
- **unary (0x12,0x13,0x18..0x21)**: compile child; free child's register if it is 0..63; pick
  out register (slot or pop); emit `op R[out], V[childSlot]` (`sub_001B3B10`).
- **binary (6..0x11,0x14..0x17)**: compile left (`node+4` / `node.a`), then right
  (`node+8` / `node.b`) each with a fresh −1 slot; free both child regs (if 0..63); pick out
  reg; emit `op R[out], V[leftSlot], V[rightSlot]` (`sub_001B2B70`, B=left, C=right).
- **ternary (5)**: compile cond into a temp reg; emit `JZ V[condReg], off` where
  `off = len(then)+1`; free cond reg; compile then into the caller's out slot; append
  `JMP 0, off = len(else)`; compile else into the same out slot; patch offsets. Jumps are
  forward-only, 16-bit word offsets (`branch offset overflow` beyond 0xFFFF).
- After the root: `sub_001B46F0` appends `0x20` and returns `words + 1`. Errors ("opcode buffer
  overflow", "failed to allocate temporary register") fail the compile with −1.

### 5.4 Compiled examples `[E]` (from the re-implementation)

```
CruiseTurn   = Turn          ; Turn = MAX(DPadR, LStickR) - MAX(DPadL, LStickL)
  MAX R1, V[0x77], V[0xC5]        ; V[0x77]=Button3 (DPadR) value, V[0xC5]=Button16 (LStickR)
  MAX R2, V[0x71], V[0xCB]        ; Button2 (DPadL), Button17 (LStickL)
  SUB R0, R1, R2                  ; encoded as V[0x1], V[0x2] (operand = child result reg)
  RET

JumpPressed  = A.pressed       ; A = Button8
  MOV R0, V[0x92]                 ; 0x92 = 0x60 + 6*8 + 2 (pressed)
  RET

Trick1       = X && !Y && !ShoulderR1 && !B
  ISZERO R1, V[0xA7]              ; Y value (selector 0 => field 5 => value)
  AND    R1, V[0xA1], V[0x1]      ; X value && !Y
  ISZERO R2, V[0xBF]              ; ShoulderR1 value
  AND    R1, V[0x1], V[0x2]
  ISZERO R2, V[0x9B]              ; B value
  AND    R0, V[0x1], V[0x2]
  RET

CameraBoost  = (1.0 + 9.0 * ShoulderR1) * (1.0 - 0.90 * ShoulderL1)
  LC R1, 1.0 ; LC R2, 9.0 ; MUL R2, R2, V[0xBF] ; ADD R1, R1, R2
  LC R2, 1.0 ; LC R3, 0.9 ; MUL R3, R3, V[0xB9] ; SUB R2, R2, R3 ; MUL R0, R1, R2
  RET
```

`MenuKey` (48 words) is a chain of `OR`/`JZ`/`LC`/`JMP` ternaries returning constants -1..8.
Leaf channel operands in a single-leaf action are `MOV R0, V[var]`; in nested positions the
leaf's `MOV` is omitted and the variable index is used as the operand directly.

## 6. Injection seams for custom touch bindings

Ranked by cost. "Touch" here means the port's own on-screen controls (toolkit
`touch_pad.c` writes an XID report via `xbox_pad_override`; scripts use `xbox_PadInject`).

### 6.1 (b) Feed the game's loader a different `.map` — **recommended**

**What**: `sub_000E0C00` is called exactly twice from `sub_000E2220`, with path literals
`"data/config/input.map"` (0x2dec50) and `"data/config/input2.map"` (0x2dec38). Two ways to
supply our text:
- (b1) wrap the recompiled `sub_000E0C00` in `src/ssx3_overrides.c` (define
  `void sub_000E0C00(void)` calling `sub_000E0C00_gen`), and when the path argument is one of
  the two literals swap the pointer for a guest string of our path (or rewrite the bytes of
  the literal in place if writable); or
- (b2) intercept the file read of those paths in the toolkit's guest file layer (the loader
  reads through `sub_001765E0`, i.e. EA's file I/O → toolkit HLE), serving our bytes.

Our file must be a **complete map** (all 205 action names from the loader's table + every
helper its expressions reference). Copy the shipped `input.map` and edit the action lines; do
not `#include` the original (duplicate identifiers are an error). Both presets are separate
files/objects: override A (Default), B (Pro), or both (touch players may have either preset
selected).

**What must be true**: text valid for the §2 grammar; all 205 names defined; no forward
references; modifiers/identifiers spelled from the known tables. Nothing else: the game's
parser/compiler allocates the map, id table and code buffer with its own allocator and the
normal manager lifetime; the query path is untouched. Code size is small (A is 3,156 bytes,
B is 3,316).

**Lifetime**: normal (manager frees the map struct at exit; arrays leak as designed).

**Risks**: changes apply globally (all riders and the frontend UI, which reads through a slot
too); a typo in a name gives `unknown identifier` and a −1 word count that corrupts the id
table offsets silently for the remaining ids (see §4.2), so keep the 205 definitions intact.
`[I]` the 205-id table is fixed in code, so new *actions* cannot be added this way, only new
expressions for existing action names (plus arbitrary helper definitions).

**Why it ranks first**: zero struct surgery, no hand bytecode, the map grammar covers every
combination/threshold need (§7), and it is reversible per build (ship the original files or not
override). Only needs one guest-side hook around a boot-time function (the port already wraps
dozens of `_gen` functions this way).

### 6.2 (c) Minimal synthetic InputMap and pointer swap — second choice

**What**: build a 0x18-byte InputMap (or copy the struct of a loaded map) and make the game
use it:
- assemble `idOff[205]` (dword offsets; unused ids → offset of a 3-word `LC R0,0; RET` stub) and
  `code[]` (our bytecode, §5.1; every action ends in 0x20);
- `[map+0]=0xCD`, `[map+4]=idOff`, `[map+0x14]=code`, `[map+8]=0` (never read at query),
  `[map+0xC]=[map+0x10]=word count`;
- install by writing `[0x369534]+0xB8` (Default) and/or `+0xBC` (Pro) — this is what
  `sub_000139C0` reads at race load (`[mgr + scheme*4 + 0xB8]`, 0x13AC0/0x13B4B) and what
  `sub_000E2220` put into every slot initially. An already-running slot keeps its old map
  pointer until it is re-pointed (write `[slot+4]` where `slot = [mgr+0xA8+i*4]`).

**What must be true**: the query path only needs `[map+4]` and `[map+0x14]` (verified against
`sub_001B1410/1460/1560/1620`); map pointers must be 4-byte aligned readable guest memory; the
map struct must be something `sub_001A9C60` (= heap free) can be called on at teardown (allocate
it with `sub_001A9BD0`/`sub_001A9C50`, or restore `[mgr+0xB8/B C]` before exit). Bytecode must
be valid: an unregistered id (0xFFFFFFFF offset) or a wrong jump offset reads garbage/crashes.

**Lifetime**: nobody frees slot maps; the manager frees `+0xB8/+0xBC` with a plain free of the
0x18-byte struct only. `sub_000139C0` re-points slots at each race load (Default/Pro scheme) —
so replace `+0xB8/+0xBC`, not just `[slot+4]`, unless you also hook `sub_000139C0` or a
per-rider slot is wanted (e.g. `RECOMP_ACTION_TRACE`-style wrap of `sub_000139C0`).

**Risks**: hand-compiled bytecode (write a small compiler using §5.3, or compile our `.map`
text at build time and embed the words); UI/menus use the same maps; getting the free at exit
wrong crashes on quit.

### 6.3 (a) Patch a loaded map after `sub_000E0C00` — cheapest runtime, most fragile

**What**: with maps A/B loaded (boot return of `sub_000E2220` or lazily before first query),
for the actions we want to change: write new bytecode into the action's existing word span
(`[map+0x14] + [map+4][id]*4`, length = next id's offset − this offset, or find the terminating
0x20 for the last entry), padding spare words with 0x20; or allocate a new code buffer, keep
`[map+4]` as is and repoint `[map+0x14]` (offsets are relative to the buffer base, so offsets
stay valid only if the new buffer places each action at the same offset — otherwise rewrite
`idOff` too).

**What must be true**: new code ≤ span (or a new buffer + rewritten id table); the patch runs
before the first real query (boot `sub_000E2220` runs early; the port can do this in a hook on
the first query or right after the boot init); no bounds check saves you (`[E]` §4.3).

**Risks**: hand encoding is error-prone; in-place span limits expression size; must be redone
whenever the map changes; the 205-action word spans vary (average 3.85 words, so many actions
are 2–4 words).

### 6.4 (d) Game API to construct bindings — none usable

- `sub_001B1370(map, id, name)` adds/replaces an action's bytecode from a *named definition*,
  but needs `[map+8]` = live parser ctx (freed by `sub_001B1700`) and the name to exist in its
  symbol table. Nothing in the build calls it except `sub_000E0C00`'s 205-entry loop.
- `sub_001B1500(map, path)` reloads definitions into an existing map (would recreate a parser
  ctx at `[map+8]` from a file) — no callers, and you still need a file.
- `sub_001B0F20/0F80` (selector + arg0..7) and `sub_001B14D0/14E0` — no callers. They show
  an intended "expressions with parameters" facility that the shipped game never uses.

### 6.5 The pad-report / state-table seam compared (Q5)

A custom map does **not** bypass the report path; the layers are strictly:

```
touch / key / host pad
   → toolkit input_map.c (host remap, deadzones)  → XBOX_GAMEPAD (wButtons, bAnalogButtons[8], 4 sticks)
   → XBAD/USB report (xbox_pad_override for touch) → guest XAPI XInput state (24 B)
   → sub_001B5520: 24 floats (+calibration)        → 30-entry ring
   → sub_000E1A80 / sub_001B11D0: per-pad state table (value/held/pressed/released/repeat)
   → .map bytecode (sub_001B3C80) per action id     → game code
```

- **Simpler seam for injecting inputs**: keep using the XID report override
  (`xbox_pad_override` / `xbox_PadInject`). It reaches all 24 channels (digital bits, analog
  bytes 0..255, 4 signed axes) through the game's normal XInput path; the touch pad already
  does this. No guest-side change is needed for anything that is expressible as pad
  channels/axes.
- **Poking the state table directly** (the 0x184-byte objects at `[mgr+0x98+i*4]`) is possible
  but strictly worse: values are overwritten every update by `0xE1A80` → `0x1B11D0`, and the
  `pressed/released/repeat` flags are recomputed there from the values (so writing flags is
  overwritten too; you would have to write the `value` float after each refresh and let the
  next refresh derive edges). It also bypasses the report but not the per-pad refresh.
- **Where a custom map does add value** (over raw channel emulation) is only the
  action-semantics layer: aliasing an action onto extra channels (`JumpPressed = A.pressed ||
  ShoulderR1.pressed`), combining channels (`BoostHeld = X || ShoulderR1` or `MAX(...)`),
  thresholds/deadzones inside the expression (`ABS(Turn) > 0.2f || ...`), moving a menu action
  onto another channel, or changing a menu key chain. It cannot add new channels: `ButtonN` for
  N ≥ 24 reads 0.0, and the 24-float conversion is hard-coded in `sub_001B5520`.

### 6.6 Recommendation for #47

1. Keep the touch pad → `xbox_pad_override` path for raw input (works today; all 24 channels
   reach the game unchanged).
2. For custom touch *bindings* beyond channel emulation, use **6.1**: ship our `.map` text
   (a copy of `input.map`/`input2.map` with edited action expressions) and have a thin
   `sub_000E0C00` wrapper redirect the two paths (or serve the file from the toolkit's file
   layer). Constraints: complete 205-name definition set; both presets if touch should work
   under Pro; the map is global (UI included), so keep the UI/MenuKey definitions identical
   unless intentionally changed.
3. Only if shipping files or a loader hook is undesirable, fall back to **6.2** (build the map
   at build time from the same `.map` grammar, swap `[mgr+0xB8]`, keep/restore pointers for
   teardown). **6.3** is the emergency lever.
4. If a touch control needs behaviour that cannot be expressed as one of the 24 channels + a
   map expression, that is outside the map layer: the next seam would be the game's action
   query wrappers (`sub_001B0F60/0F00` — already wrapped for tracing) or the rider input
   record inside `sub_0001C430`.

## 7. What the expressions can express (Q4)

- **Several pads/buttons at once**: yes. `||`, `&&`, `max(a,b)` / `min(a,b)` combine any
  number of leaves (`MAX` nests: `max(max(a,b),c)`), so `MAX(ButtonA, ButtonX)` works
  (`MAX(A, X)` using the map's channel names; both are analog 0..1 floats). Thresholds via comparisons and
  arithmetic: `X > 0.5`, `(Turn > 0.3) && !ShoulderR1`, `2.0 * ShoulderL1 - 1.0`.
  Negation: unary `-` (arithmetic) and `!` (logical not: `value == 0 → 1`). Ternary
  `cond ? a : b` for menu values (`MenuKey` returns 0..8 or -1). 14 math functions.
- **Modifiers are per channel**: `.pressed` is a one-update pulse from the channel's state
  table, `.released` one pulse, `.held` the debounced level, `.repeat` repeat pulses, bare =
  `value` (analog). `A.pressed || ShoulderR1.pressed` = "either channel rose this tick".
- **Deadzones in the data**: the pad conversion already applies 0.4 to stick half-axes and 0.3
  to analog buttons, so `LStickR` is 0 below 40% and rescaled to 1 at full deflection; a
  custom map can add its own thresholds on top.
- **A "touch steering + A/Boost button" layout**: steering already drives `CruiseTurn`
  (`MAX(DPadR, LStickR) - MAX(DPadL, LStickL)`) and `Tilt` (U/D) through the L-stick channels
  the touch pad feeds. `JumpPressed = A.pressed`, `JumpHeld = A`, `BoostPressed = X.pressed`,
  `BoostHeld = X` in Default (the Pro file binds jump/boost to `ShoulderR1`/`ShoulderL1`).
  If a touch layout wants e.g. a dedicated boost without X's grab role, or boost on the R
  trigger as well, that is a one-line `.map` edit (`BoostHeld = X || ShoulderR1`, `BoostPressed
  = X.pressed || ShoulderR1.pressed`, etc.) delivered by seam 6.1 — no code change in the
  game's rider code.
- **Limits**: (a) 24 channels only (fixed by `sub_001B5520` and the state-table count); (b)
  edges are per channel (two actions bound to the same channel share its `.pressed`, no
  per-action edge state); (c) no loops, no state, no string/name comparisons; (d) outputs are
  floats (booleans are 0.0/1.0), which is exactly what the action queries consume; (e) the
  14 functions are float math only; (f) names resolve before the definition is parsed (macros,
  no recursion).

## 8. Verification notes and open points

- Re-implementation: parsed both files with the §2 grammar (259 / 260 definitions, no
  duplicates, all 205 action names present), compiled all 205 per file with the §5.3 rules and
  evaluated both AST and bytecode on 6 random pad states (randomised values/edges on 24
  channels): 0 mismatches in 1,230 checks per file. Total word counts 789 (A) / 829 (B).
  Script was a throwaway in scratch (`input_map_parse.py`), not committed (the task asks for
  the notes only); the grammar and tables above are its specification.
- Bytecode opcode meanings were read from the dispatch table at 0x1B4430 and the 33 handler
  blocks; my mnemonics (OR/AND/GT/…) are names I assigned; operand order B=left, C=right was
  confirmed by the compiler (`sub_001B2B70` packs left=child1 into bits 12..21 and
  right=child2 into 22..31) and by the AST-vs-bytecode agreement.
- `[I]` / not fully verified:
  - The calibration table's channel mapping (records at 0x2F5850/0x2F5890/0x2F58D0 → channels
    0..7/8..15/16..23) follows the pointer arithmetic (`edx = out+8`, step 0x20 per 0x40-byte
    record); I did not observe the transformed values in a run. The deadzone numbers are from
    the table floats (0.3/0.001 and 0.4/0.0).
  - `config0..22` aux slots are never initialised by the query wrappers; I did not find any
    other writer, so they are unusable from a shipped map. `padtype` is hard-wired 0.0.
  - The frontend UI input object's pad binding (`0x75DA0`) callers were not enumerated; the
    object holds a slot-record pointer and its queries go through the slot's map, so the map
    is shared with the frontend in any case.
  - Whether any other code ever re-loads the maps at runtime: `sub_000E0C00` has exactly one
    caller (`sub_000E2220`, boot), so no reload path was found.
  - `[I]` the map arrays (`idOff`, `code`, and the parser ctx is freed) leak at shutdown
    because the manager dtor calls `sub_001A9C60` (plain free) on the map struct and
    `sub_001B1300` has no callers.
