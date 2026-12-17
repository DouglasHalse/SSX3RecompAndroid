# The `sub_000EA930` boot-halt path (issues #74 / #76)

Static notes on the guest-code deadlock seen at boot on two phones. Addresses are
PAL XBE (title 4541003C, entry `0x00181AD2`). `decomp/asm/...` line/VA references are
the main checkout's disassembly; manifest facts are from `decomp/manifest.json`.

## 1. Summary

* **`0x003716D0`** is the game's *disc-problem message* renderer: a plain global struct
  (no vtable) holding a 640x480 orthographic screen matrix (`+0x40`), a glyph font
  loaded from the XBE section **`ABRTFONT`** (`+0x00..+0x3C`), two D3D vertex-buffer
  wrappers (`+0xC4` and `+0xD8`) over the allocations at `+0x4E8` ("UVColourArray",
  0x3000 B) and `+0x4EC` ("ColourArray", 0xC00 B), a D3D quad-batch block at `+0x4D8`
  (batch counter `+0x4E4`), and the renderer pointer (`+0xC0`).
  Initialised at boot by `sub_000EA980` from the app constructor `sub_000E1DB0`.
* **`sub_000EA930`** is the halt task: if byte **`0x003716C0`** is set it loads
  `ABRTFONT`, takes the renderer critical section (`sub_001E8050` -> `renderer+0x76F8`),
  draws the disc-problem screen (`sub_000EA4F0`) and then loops on the spot
  (`0x000EA953: jmp $`) **without releasing the lock**. Every other thread that wants
  the renderer (the main thread's `sub_001F3020` flush/present) blocks forever; the
  frame that was being drawn never reaches the screen (black screen, 2 frames
  submitted/presented before the halt).
* **`[0x003716C0]`** is only ever set by **`sub_000E9680`** (`mov al,1; mov [0x3716c0],al; ret`,
  returns 1). `sub_000EA980` installs that function, at boot, as the **eagl file
  layer's "retry budget exhausted, failure handled?" callback** (file-system settings
  block `0x00334E48`, field `+0x0C` = `0x00334E54`) and sets the retry count
  (`+0x20` = `0x00334E68`) to 7.
* So the chain is: an **eagl file open or read fails all its NtCreateFile / NtReadFile
  retries** -> callback `sub_000E9680` flags the abort -> the next per-frame task pump
  `sub_0017B3B0` (run on the main thread and inside the loader's wait loop) calls the
  registered task `sub_000EA960` -> `sub_000EA930` -> draws and spins holding the
  renderer lock.
* The screen it draws is the Xbox "disc" message in a blue bordered box: **"There's a
  problem with the disc you're using." / "It may be dirty or damaged."** (four
  languages, two lines, white ABRTFONT glyphs on a blue panel).
* The two reports' own thread stacks pin the failing boot operation to the script
  engine's start-up `.big` probes (`sub_000E2220`), the in-flight one in #76 being the
  100-byte header read of **`data/scripts/scdat.big`**.
* Confidence: object, screen, flag writer and call chain **high** (every instruction
  read); the phone-specific reason the file operation failed is **not** in the image —
  the trail ends in the toolkit's NtCreateFile / NtReadFile results (section 6).

## 2. Function table

| VA | Size | Role | Evidence |
|---|---|---|---|
| `0x000EA980` | 354 | Boot init of `0x003716D0`: ortho matrix, render state copy, buffers, task registration, file-failure callback + retry count, `[obj+0xC0] = renderer` | `sub_000EA980.s`; called by `sub_000E1DB0` (manifest) |
| `0x000EA930` | 43 | Halt task body: flag? load font, lock renderer, draw, `jmp $` | `sub_000EA930.s:2-27` |
| `0x000EA960` | 21 | Task entry (thunk to `sub_000EA930(0x3716D0, arg1, arg2)`); no direct callers | `sub_000EA960.s`; `0xEA96F` call |
| `0x000EA910` | 27 | Load `ABRTFONT` section and parse it into the object | `sub_000EA910.s` (`push 0x2e1024` -> `0x17E6CD`) |
| `0x000EA7F0` | 279 | Parse the FNTF font: glyph array (12 B/glyph), extents, atlas plan | `sub_000EA7F0.s` |
| `0x000EA4F0` | 768 | Draw the screen: 5 quads + 2 text lines + submit | `sub_000EA4F0.s` |
| `0x000E98B0` | 323 | Append a coloured 2D quad (4 x,y pairs, 4 colour floats A,R,G,B, z) to a batch | `sub_000E98B0.s` (`0xE9901`..`0xE99F0 ret 0xc`) |
| `0x000EA2C0` | 424 | Draw one centred line of FNTF text (x, y, string, unused, scale) | `sub_000EA2C0.s`; args at `[esp+0x240..0x250]` |
| `0x000E9B70` | 667 | Set D3D state, submit the batches, reset counters | `sub_000E9B70.s` |
| `0x000E9680` | 8 | **The only writer of `[0x3716C0]`**; returns `al=1` | `sub_000E9680.s` |
| `0x000EA470` | 62 | Static-c'tor half: zero object fields (`+0xC0,+0x4E4..+0x4F4,+0xD0,+0x4D4`) | `sub_000EA470.s`; called by `sub_00224860` |
| `0x000EA4B0` | 49 | Exit handler: free `+0x4EC`/`+0x4E8` via `sub_001A9C90`, `jmp sub_000E9E10` (font teardown) | `sub_000EA4B0.s`; `sub_0022A660` -> `jmp 0xea4b0` |
| `0x00224860` | 22 | Static initialiser: `sub_000EA470(0x3716D0)`; `sub_0021289A(0x22A660)` | `sub_00224860.s`; address stored once at `0x2FBB2C` (.data init table) |
| `0x0021289A` / `0x00212818` | 18 / 130 | CRT exit-handler append (table `0x3B1EEC..0x3B1EF0`); run LIFO by `0x00214A93` at exit | `sub_00212818.s`, `sub_00214A93.s` |
| `0x001E8050` / `0x001E8060` | 14 / 14 | Renderer critical section (`+0x76F8`) enter / leave | `sub_001E8050.s`; called by `0xEA930`, `0x1F3020`, `0x2010D0` |
| `0x001F3020` | 336 | Renderer vtable `+0x50`: flush / present (takes the same lock) | called from `sub_000D7330`/`sub_000D7460` (`call [vtable+0x50]`) |
| `0x0017B250` | 242 | Register a handler: 16-byte slot `{fn, interval, due, busy}` in `0x39E8A0..0x39E9A0`, slot index in `0x39E9A0`, clock `0x39E9D4` | `sub_0017B250.s` |
| `0x0017B3B0` | 108 | Pump: run every slot with `now >= due`; `due += interval` | `sub_0017B3B0.s` |
| `0x00176DB0` / `0x00176DF0` | 53 / 58 | Get / set the 0x28-byte eagl file-system settings block at `0x00334E48` | `sub_00176DB0.s`, `sub_00176DF0.s` |
| `0x001799B0` | 20 | Sets the block's first two callbacks (`0x334E4C`, `0x334E50`); called by `sub_001AE280` with `0x153870`, `0x153F30` | `sub_001799B0.s` |
| `0x0017E6CD` | 27 | XBE section by name: `RtlInitAnsiString` (ord 289) + `RtlEqualString` (ord 279) over the XBE section table, then `XeLoadSection` (ord 327); returns the section VA | `sub_0017E627.s`, `sub_0017E68E.s`; thunk slots `0x281C6C/68/70` hold `0x80000121/0x80000117/0x80000147` |
| `0x0017A3B0` | 431 | eagl **open**: path build ("D:\" prefix `0x334E70`, `/`->`\`), retry loop on `sub_0018081A` | `sub_0017A3B0.s` |
| `0x0018081A` | 395 | `NtCreateFile` wrapper (ord 190 via slot `0x281CB4`) | `sub_0018081A.s` |
| `0x0017A5A0` | 554 | eagl **read/seek**: retry loops on `sub_0017F691` (ord 226/211) and `sub_0017F44A` (NtReadFile 219 + NtWaitForSingleObject 233) | `sub_0017A5A0.s` |
| `0x00178BD0` | 158 | eagl open by name; `strchr('|')` splits "archive\|member"; else `sub_0017A3B0` | `sub_00178BD0.s` |
| `0x00178CD0` | 819 | eagl file **job worker** state machine on job type `[job+8]` (type 0 open -> `0x178DA0`/`178BD0`, type 2 read -> `17A5A0`, type 9 header read -> `0x178EC9`) | `sub_00178CD0.s`, table at `0x179004` |
| `0x00175720` | 91 | Synchronous "read N bytes": `sub_0017A080` (queue request) -> `sub_001795A0` (wait) -> cleanup | `sub_00175720.s` |
| `0x0017A080` | 191 | Build a 0x11C-byte request (name copy at `+0x1C`), queue a **type 9** job | `sub_0017A080.s` |
| `0x001795A0` | 286 | Wait loop for a request; calls the pump `sub_0017B3B0` each pass at `0x17966A` | `sub_001795A0.s:96-103` |
| `0x000E2220` | 981 | Boot "script engine" init: probes `data/audio/*.big` and reads the first 0x64 bytes of `data/scripts/scdat.big` | `sub_000E2220.s` |
| `0x001A9CF0` | 29 | "file exists" = `sub_001798B0(name,1,&sz)`: open + size + close (goes through the same retrying open) | `sub_001A9CF0.s`, `sub_001798B0.s` |
| `0x001820B9` / `0x00181F1B` | 14 / 82 | `SleepEx(arg, FALSE)` via `KeDelayExecutionThread` (ord 99); `-1` = park forever | `sub_00181F1B.s`; thunk slot `0x281D84` = `0x80000063` |

## 3. The flag-setter chain

### 3.1 What the 0x28-byte block at 0x00334E48 is

It is the eagl file layer's settings block (0x28 bytes, `0x00334E48..0x00334E70`):

| Offset | Global | Meaning |
|---|---|---|
| `+0x00` | `0x334E48` | block size = 0x28 |
| `+0x04` | `0x334E4C` | file-layer callback A (0x153870, set by `0x1799B0` from `0x1AE280`; also used as allocator in `0x17A080`) |
| `+0x08` | `0x334E50` | file-layer callback B (0x153F30) |
| `+0x0C` | `0x334E54` | **failure callback**, null until `sub_000EA980` sets it to `0x000E9680` |
| `+0x10` | `0x334E58` | scratch: where `0x176DB0` parks the old `0x334E70` |
| `+0x20` | `0x334E68` | **retry count**, `sub_000EA980` sets 7 |
| `+0x28` | `0x334E70` | pointer to the drive prefix string `"D:\"` (`0x002EDDB0`); restored from `+0x10` by `0x176DF0` |

`0x176DB0(rec)` copies 0x28 bytes from `0x334E48` into `rec` and saves `[0x334E70]
-> [0x334E58]`. `0x176DF0(rec)` copies `rec` back into `0x334E48` (growing it to
0x28 first if `rec[0] < 0x28`) and restores `[0x334E70] = [0x334E58]`. So the pair is
a read-modify-write of the file layer's settings, not a registry.

`sub_000EA980` uses it at `0xEAAA4..0xEAAC9`: rec[0]=0x28, read the block, set
**rec+0x0C = 0xE9680** and **rec+0x20 = 7**, write it back. (The card's "+0x18" and
"+0x2C" are the pre-push stack offsets; the record-relative offsets are +0x0C and
+0x20.)

### 3.2 Where the callback is called

Three indirect calls through it, all in the eagl file layer after a retry budget of
`[0x334E68]` (=7 -> 8 attempts in the loop) is exhausted:

* `0x0017A4FA` in `sub_0017A3B0` — after 8 failed `sub_0018081A` (NtCreateFile) calls:

  ```
  call [0x334E54]            ; sub_000E9680 -> al = 1, [0x3716C0] = 1
  test al, al
  jne  0x17A507              ; 1 -> fall through to "return 0 (failure)"
  push -1
  call sub_001820B9          ; 0 / null callback -> SleepEx(INFINITE, FALSE): park this thread
  ```
* `0x0017A68D` and `0x0017A77E` in `sub_0017A5A0` — same shape after the read/seek
  loops (`sub_0017F44A` = NtReadFile + wait; `sub_0017F691` = NtSetInformationFile /
  NtQueryInformationFile) fail 8 times.

So the contract is: the callback answers *"has the failure already been handled?"*
Returning 1 lets the file call fail cleanly; returning 0 (or no callback) parks the
thread forever in `SleepEx(-1)`. `sub_000E9680` returns 1 and raises the halt flag;
the screen is supposed to be drawn by the task instead.

### 3.3 How the flag is consumed

`sub_000EA980` registers `0x000EA960` with `sub_0017B250(0xEA960, -1, 0)`. `-1` maps
to interval 0 and `due = clock + 0`, so slot 0 of the table (`0x39E8A0`, `due` field
at `0x39E8A8`) fires at **every** pump `sub_0017B3B0`.

```
sub_0017B3B0(ebx=0)                    ; called every frame by the app runner
  0x001ADB12  (sub_001ADAC0, app outer loop)
  0x001AD89E  (sub_001AD880, per-frame state update/render loop)
  0x0017966A  (sub_001795A0, loader wait loop while a file read is in flight)
  ... plus 0xEE330, 0x170590, 0x173B20 (movie), 0x176240, 0x1789B0, 0x17B420/B4E0/B530,
  0x1E0EB0
  -> slot 0: call sub_000EA960(ebx=0, elapsed)
       -> sub_000EA930(ecx=0x3716D0, arg1, arg2)
            0xEA930 mov al,[0x3716C0]; je return 0
            0xEA93C sub_000EA910   ; XBE section "ABRTFONT" -> parse into the object
            0xEA941 ecx = [obj+0xC0]; call sub_001E8050   ; Enter renderer CS
            0xEA94C call sub_000EA4F0   ; draw the disc-problem screen
            0xEA953 jmp $               ; *never* leaves, never calls sub_001E8060
```

The thread that happens to hit a pump first is the one that parks. In #76 that was
thread 27630 (the loader thread waiting on a read, inside `sub_001795A0`); in #74 it
was the main thread itself, inside `sub_001ADAC0`'s pump call. The main thread's
`sub_001F3020` present then blocks on the same critical section (it calls
`sub_001E8050` too), so no further frame is ever presented.

### 3.4 The teardown pair is a real `atexit`, not the flag path

`sub_00224860` runs `sub_000EA470(0x3716D0)` (zero the object fields) and appends
`0x0022A660` (`jmp sub_000EA4B0`, free `+0x4EC`/`+0x4E8`, font teardown) through
`sub_0021289A`/`sub_00212818`. That is MSVC CRT `_onexit`/`atexit`: table
`0x3B1EEC..0x3B1EF0` (`0x2128AC` mallocs 0x80 bytes, `0x212818` appends, `0x2162CA`
grows), executed LIFO by `0x00214A93` at exit. `sub_00224860`'s address appears once
in .data (`0x2FBB2C`), i.e. a static initialiser entry. It only frees the buffers at
process exit; it does not set `[0x3716C0]`.

## 4. The screen / asset

* `0x002E1024` is the ASCII string **`"ABRTFONT"`**, the name of XBE section 10
  (VA `0x003BB880`, 0x2F50 bytes, flags 0xB: preload, writable, inserted file). The
  bytes after it (`"ColourArray"` at `0x2E1030`, `"UVColourArray"` at `0x2E103C`,
  `"Excpt Glyph"` at `0x2E1018`) are **allocator tags** passed to `sub_001A9C50(size,
  tag, 0, 0)`, not colour runs. `sub_000EA910` loads the section by name
  (`sub_0017E6CD` = section lookup + `XeLoadSection`).
* The section is a font: magic `FNTF`, 44 glyphs (word at `+0xA`), 12-byte glyph
  records at `+0x80` (`+0x14`), a second table at `+0x290` (`+0x18`), and an atlas
  descriptor at `+0x370` (`+0x1C`: words 256 x 86, power-of-two rounded to 256x128 by
  `sub_000E9E20`). Glyph quads are built into the object's `ColourArray` /
  `UVColourArray` vertex buffers.
* `sub_000EA980` builds the projection at `obj+0x40` with `sub_0024ED6D` =
  `D3DXMatrixOrthoOffCenterLH(&m, 0, 640, 480, 0, 0, 1)` (then transposed), i.e. plain
  640x480 top-left-origin screen pixels. It also copies the 64-byte render-state block
  `0x3A91E0` to `obj+0x80..0xC0`.
* `sub_000EA4F0` draws (coordinates in 640x480 pixels; `sub_000E98B0` packs the four
  colour floats as `c[0]<<24 | c[1]<<16 | c[2]<<8 | c[3]`, i.e. D3DCOLOR order
  **A, R, G, B**):

  | Quad | Corners (x,y) | Colour (A, R, G, B) | Appears as |
  |---|---|---|---|
  | top band | (50,140) (590,140) (60,150) (580,150) | 1, 0.4, 0.4, 1 | light periwinkle |
  | left strip | (50,140) (60,150) (50,340) (60,330) | 1, 0.3, 0.3, 1 | light blue |
  | right strip | (590,140) (580,150) (590,340) (580,330) | 1, 0, 0, 0.4 | dark navy |
  | bottom band | (50,340) (60,330) (590,340) (580,330) | 1, 0, 0, 0.5 | dark navy |
  | panel fill | (60,150) (580,150) (60,330) (580,330) | 1, 0, 0, 1 | pure blue |

  then two lines of text via `sub_000EA2C0(this, x=320, y=220 + i*20, string,
  colour, scale=1.25)` with white (1,1,1,1) glyph quads, then `sub_000E9B70`
  (D3D state + draws).

  Text table selected by bits 22..24 of the global dword `0x367FBC` (`(v >> 22) & 7`:
  1 = French, 2 = German, 3 = Spanish, else English). Strings (`0x002E0C58` etc.):

  | Language | Line 1 | Line 2 | (line 3, never drawn) |
  |---|---|---|---|
  | English | 0x2E0C58 "There's a problem with the disc you're using." | 0x2E0CB8 "It may be dirty or damaged." | 0x2E0CF4 "Press A to continue." |
  | French | 0x2E0D20 "Le disque utilis\u00e9 pr\u00e9sente une anomalie." | 0x2E0D74 "Il est peut-\u00eatre sale ou endommag\u00e9." | 0x2E0DC0 "Appuyez sur A pour continuer." |
  | German | 0x2E0E00 "Bei der benutzten CD ist ein Problem aufgetreten." | 0x2E0E68 "M\u00f6glicherweise ist sie verschmutzt oder besch\u00e4digt." | 0x2E0ED4 "Weiter mit A-Taste." |
  | Spanish | 0x2E0F00 "Hay un problema con el disco que est\u00e1 usando." | 0x2E0F60 "Puede estar sucio o da\u00f1ado." | 0x2E0F9C "Presionar A para continuar." |

  The loop at `0xEA780..0xEA7DC` runs **two** iterations (`ebp` 0 and 0x14, exit at
  `ebp == 0x28`), so only lines 1 and 2 are drawn; the third string pointer is stored
  but unused (consistent with the permanent spin - nothing can "press A").

  Plain description: **a full-width blue panel (x 60..580, y 150..330) framed by a
  10-pixel bevelled blue border (x 50..590, y 140..340; light top/left, dark
  bottom/right), with two centred lines of white bitmap text at y=220 and y=240
  reading the Xbox disc-problem message.**

## 5. What fired at boot (from the two reports)

The issue attachments (guest stacks in the `[THREADS]` dump) show:

* **#76, thread 27630** (the lock holder, `state=R`, `esi=0x3716D0`):
  `0xEA974 <- 0x17B3F3 <- 0x17966F <- 0x175749 <- 0x0E22DF <- 0x1AE116/0x1AE0FD <- 0x1AE3B9`.
  Decoded: `sub_001AE0E0` worker loop -> **`sub_000E2220`** -> `sub_00175720` (return
  `0xE22DF` = after the call at `0xE22DA`; the adjacent slot `[esp+84] = 0x002DEC78`
  is its name argument) -> `sub_001795A0` -> pump `0x17B3B0` -> `sub_000EA960` ->
  `sub_000EA930`. `0x002DEC78` = **`"data/scripts/scdat.big"`**.
* **#76, main thread 27595**: `0x1E805C <- 0x1F30BA <- 0x0D737E <- 0x1ADA29 <-
  0x1ADB5F <- 0x1AE430` = app main -> `sub_001ADAC0` -> `sub_001AD880` ->
  boot-state render `sub_000D7330` -> renderer `+0x50` (`sub_001F3020`) ->
  `sub_0017B210` (`RtlEnterCriticalSection` on the renderer CS) - blocked.
* **#76, thread 27631**: `0x18209C <- 0x17BB3F <- 0x178D7B <- 0x17AD14` = the eagl
  file job worker `sub_00178CD0` idle in its slot wait, job already retired.
* **#74, main thread 7740**: `0xEA974 <- 0x17B3F3 <- 0x1ADB17 <- 0x1AE430` = app main
  -> `sub_001ADAC0` -> pump at `0x1ADB12` -> halt.

So the boot operation in flight is the script engine's file probe in `sub_000E2220`
(on a worker thread under `sub_001AE0E0`):

1. `sub_001A9CF0` ("exists") + `sub_00175720(name, 0, 0x64, &out)` for
   `0x2DECD8` `"data/audio/music.big"`, `0x2DECC0` `"data/audio/music2.big"`,
   `0x2DECA8` `"data/audio/audio.big"`, `0x2DEC90` `"data/audio/speech.big"`
   (each guarded by the existence probe);
2. then, unguarded, `sub_00175720("data/scripts/scdat.big" 0x2DEC78, 0, 0x64,
   &out)` - the call whose return address `0xE22DF` sits in thread 27630's stack;
3. then header reads of the name at `[0x313C60]`, of 11 names from the pointer table
   `0x3135DC..0x313608`, and of `[0x313C5C]` (runtime string pointers).

`sub_00175720` queues a **type-9** request (`sub_0017A080` -> `sub_00179AE0(9,...)`),
the eagl worker executes type 9 at `0x178EC9`: `sub_00178BD0(name, 1, 1)` (open ->
`sub_0017A3B0`), `sub_0017A5A0` read 0x10 bytes, `sub_00176F90` header decode, then
`sub_0017A5A0` for the rest. Any of those open/read calls failing 8 times fires
`sub_000E9680`; the waiting thread's next pump turns that into the halt.

## 6. Open questions / what to instrument next

* **Which file/call returned what.** Static analysis stops at the toolkit's
  `NtCreateFile` / `NtReadFile`. Note the POSIX `nt_create_file`
  (`xboxrecomp/src/kernel/kernel_file.c`) opens the host path **exact-case** (only
  directory *enumeration* uses `FNM_CASEFOLD`); Android's `/sdcard` FUSE is
  case-sensitive, Windows is not. A rip whose `data/...` letter case differs from the
  names above (or a missing file) would fail exactly here. This is a hypothesis, not
  proved by the logs: the reports contain no `[FILE] host open ... failed` line, so
  the failing call may instead be a read/seek (`NtReadFile`/`NtSetInformationFile`)
  or an XISO lookup.
* Runtime hooks:
  * `live.ps1 dump -Mem "watch 0x003716C0"` (the thread_dump watchpoint) - catches
    the flag write with the setting thread's stack.
  * an override of `sub_000E9680` in `src/ssx3_overrides.c` (log the guest stack,
    then call `sub_000E9680_gen`; indirect calls go through the recompiled dispatch,
    so the override is hit) - needs `scripts/regen.sh lift`.
  * an override of `sub_0017A3B0` / `sub_0017A5A0` / `sub_0018081A` to log the path
    (arg1, ASCII) and the result. For `sub_0017A3B0` also log `[0x334E68]`.
  * in `third_party/xboxrecomp/src/kernel/kernel_file.c`, `XBOX_LOG_DEBUG` lines
    already exist (`NtCreateFile FAILED: %s (errno=%d)`, `NtCreateFile: %s -> handle=%p`,
    `read %s off=... -> n`); running with `RECOMP_LOG_LEVEL=debug` (or `trace`) on a
    failing phone should print the path and errno that leads to the 8 retries.
  * thread dump additions: print the `[FILE]`-relevant state next to the halt frame
    (`[0x334E54]`, `[0x334E68]`, `0x3716C0`), and decode the loader's `sub_001795A0`
    job id (its argument) so the in-flight file request can be named.
* If the goal is to *not* deadlock on a missing file: an override of `sub_000E9680`
  that returns 1 **without** setting `[0x3716C0]` skips the halt entirely (the failed
  read then returns 0 to its caller and the game continues with whatever it does
  without that file; untested). Patching the `jmp $` at `0xEA953` to leave the
  critical section (`sub_001E8060`) and return would show the message without the
  deadlock - also untested, and a port-side change, not part of this card.

## 7. Ruled out / corrections to the starting brief

* `0x2E1024` is not colour data; it is the XBE section name `"ABRTFONT"` (the "ARGB
  runs" in the brief were the ASCII of the adjacent name strings). `0x2E1030` / `0x2E103C` are
  allocator tags `"ColourArray"` / `"UVColourArray"`, `0x2E1018` `"Excpt Glyph"`.
* `sub_0017E627` / `sub_0017E68E` call **kernel thunk slots** whose values are ordinals
  with bit 31 set, not code pointers: `0x281C6C` = 289 `RtlInitAnsiString`,
  `0x281C68` = 279 `RtlEqualString`, `0x281C70` = 327 `XeLoadSection`. So
  `sub_0017E6CD(name)` = "load the XBE section called *name* and return its VA".
  (`sub_0017E68E` returns `hdr->VirtualAddress`.)
* `sub_0017B250`'s 16-byte table entry is `{fn, interval, due, busy}` (not
  `{fn, interval, due}` only): the pump skips `busy`, sets it while calling, then
  `due += interval`. Our task stores interval 0 (from the `-1` argument), so it is due
  at every pump.
* The `7` in `sub_000EA980` is the record field `+0x20` (global `0x334E68`), the
  callback is at record `+0x0C` (global `0x334E54`); the `+0x18` / `+0x2C` in the
  disassembly are stack offsets after the `push eax`.
* `sub_00176DB0` / `sub_00176DF0` are not a registry/atexit: they copy the 0x28-byte
  eagl file-system settings block at `0x334E48` out and back (see 3.1). The atexit is
  `sub_0021289A` called from `sub_00224860` (exit handler `0x0022A660` -> `sub_000EA4B0`).
* `sub_001820B9(-1)` is `SleepEx(INFINITE, FALSE)`: the callback returning 0 parks the
  caller, so "returning true" is what the game's handler does.
* Not the cause: `sub_000EA980`'s failure to find the renderer (it is given
  `[0x369528]` by the constructor); the flag has exactly one writer and one reader
  (`grep -rn "0x3716c0" decomp/asm` = `sub_000E9680`, `sub_000EA930`); the drawn text
  loop does not depend on input; the halt does not return, so the task can never run
  a second time.
