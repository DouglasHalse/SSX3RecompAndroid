# File-open path literals: case and drive-prefix audit (issues #74 / #76)

Static analysis only, no builds or runs. Addresses are guest VAs of the PAL XBE (`default.xbe`,
title `4541003C`, entry `0x00181AD2`); disassembly line references are the main checkout's
`decomp/asm/` (`sub_XXXXXXXX.s`). Repo state: `origin/main` = `ba6359a`; toolkit submodule
`third_party/xboxrecomp` = `241c20f` (v0.18.0 fork). Rip compared against:
`C:/Users/dougl/GitHub/SSX3-recomp/game` (133 files, including `data/`).

Evidence tags: **established** = read off the XBE bytes, its disassembly, the pinned toolkit
source, or a case-exact directory walk of the rip; **inference** = a conclusion drawn from those
facts that runtime state could still contradict.

## 1. Verdict

**Case-sensitivity hypothesis: ruled out for the literals found.**

* **98** game-data path literals name files or `archive|member` pairs (table A). **97** match the
  PAL rip case-exactly; the one case difference is `data\movies\intro_dj.mad` (`0x002895B0`) against
  on-disk `data/movies/Intro_DJ.mad` (established).
* All literals on the boot path (`sub_000E2220`: the four `data/audio/*.big` probes, the
  `data/scripts/scdat.big` header read, the char/font/input-map reads) match the rip case-exactly
  (established).
* The premise that the POSIX toolkit opens host paths exact-case does **not** hold for the pinned
  toolkit. `kernel_path.c` calls `fold_case()` on every component of a rule-translated path
  (POSIX `xbox_translate_path`, `kernel_path.c:805-858`, called at `:1071`); `fold_case` resolves
  each component against the directory's `readdir` entries (case-insensitively, exact spelling
  preferred). The reporters' builds contain the same fold: #74's build `65fdff7` pins toolkit
  `d005932` and #76's build `6020516` pins `cb1741c`, both descendants of `f75bc52` ("fold case
  on every host"); the fold is also in `241c20f` (established).
* The open path's prefixing is correct: `sub_0017A3B0` builds **one** string before its retry loop
  — `D:` + `\` + literal with every `/` turned into `\` — and passes that identical string to
  `NtCreateFile` on all 8 attempts (established).
* `nt_create_file` therefore receives the converted guest path
  `D:\data\scripts\scdat.big`, not the raw `data/scripts/scdat.big` literal; its
  `  [FILE] host open '...' failed` line prints the translated host path, and the bridge's
  `[FILE] ... FAILED` / `[FILE] missing` lines print the guest `D:\...` path (established).
* If a reporter's phone still halts at boot with the #78 build, the literal table does not point
  at a case mismatch; the `[FILE]` lines now name the failing operation and path (see §6). The
  literals only cover names spelled in the image — names built at run time are outside this audit
  (§7).

## 2. The open path, munging and retries

### 2.1 Call chain (established)

```
sub_00175720 (sync read helper)          sub_001A9CF0 (exists probe)
  -> sub_0017A080 (queue request)          -> sub_001798B0 (open + size + close)
       copies name verbatim (strcpy)            -> sub_00178BD0
       to request+0x1C, queues type 9
  -> sub_00178CD0 (eagl file-job worker)
       type 9 (header read) at 0x178EC9:  sub_00178BD0(name, 1, 1) then reads via sub_0017A5A0
       type 0 (open)        at 0x178DA0:  sub_00178BD0(name, job+0x24, job+0x24 & 1)

sub_00178BD0  (name in ESI, flags and report flag on the stack)
  strchr(name, '|')
  no '|'  -> sub_0017A3B0(name, flags, &handle)             (host file open)
  has '|' -> archive part copied to a local buffer, member pointer after '|';
             sub_0017C390(&0x39e724, 0x00178A30, &local)     (archive layer, not a host path)

sub_0017A3B0  -> sub_0018081A (NtCreateFile wrapper, retry loop)
                 -> ordinal 190 NtCreateFile (thunk slot 0x281CB4 = 0x800000BE)
```

* `sub_0017A080` copies the name with a plain byte loop to `request+0x1C` (no case or separator
  change); `sub_00178BD0` and `sub_0017A3B0` pass the pointer on unchanged until `sub_0017A3B0`
  builds its local copy (established).
* Archive-member literals (`a.big|member`): only the part before `|` reaches the file layer as a
  host path. The `|` branch goes through `sub_0017C390` → `sub_00178A30` (archive layer; the
  byte-compare at `0x178A50` is inside that layer); the member string after `|` is never handed to
  `NtCreateFile` as a host path (established by the call graph; member lookup internals were not
  traced further).
* `sub_0017A3B0`'s locals (disassembly notation): the 0x100-byte path buffer at `[esp+0x1c]`
  (filled at `0x17A439`), the retry counter at `[esp+0x14]` (initialised from `[0x334E68]` at
  `0x17A3CC`), the desired-access word at `[esp+0x10]`, and the read-only/share word at
  `[esp+0x18]` (established).

### 2.2 Path build in `sub_0017A3B0` (established)

```
17A432  copy arg1 (literal) to the local buffer (strcpy loop)
17A44B  cmp byte [arg1+1], ':'          ; already has a drive letter?
        je  .L_17A493                   ; yes: keep the copy as-is
17A451  mov al, [0x39E760]              ; optional extra prefix buffer
        if 0: sprintf(buf, "%s\\%s",    [0x334E70], arg1)    ; format 0x002EDDC0
        else: sprintf(buf, "%s\\%s\\%s", [0x334E70], 0x39E760, arg1)  ; format 0x002EDDB4
.L_17A493  for each byte of buf: if '/' (0x2F) -> '\' (0x5C)
```

* `[0x334E70]` initially holds `0x002EDDB0` = **`"D:"`** (two characters plus NUL; the table in the
  XBE file at `0x334E70` is `B0 DD 2E 00`). There is **no** backslash in the prefix string; the
  backslash comes from the format `"%s\\%s"` (`0x002EDDC0`). `sub_0017A930` uses the same prefix +
  format for its NtOpenFile-based delete path (`sub_001822D0`, ordinal 202 + `FileDispositionInformation`
  class 0x0D), but it does not convert `/` to `\` (established).
* `[0x39E760]` is a 256-byte buffer in the uninitialised tail of the section that holds
  `0x334E48` (virtual `0x2FB500+0xB69F8`, raw data ends at `0x335468`), so it starts zero. Its
  only writer is `sub_00179910` (`strncpy` into it); that function has no call site and its
  address appears nowhere in the image (no immediate, no 32-bit pointer), so the two-part form
  `D:<extra>\<name>` is not reached from the XBE's own code (established by scanning the image).
* Examples: `data/scripts/scdat.big` → `D:\data\scripts\scdat.big`;
  `data\movies\intro.mad` → `D:\data\movies\intro.mad` (no drive letter — `byte[1]` is `a`, not
  `:` — so it is prefixed too); `D:\data\icon\Replay\SaveImage.xbx` (`byte[1]` is `:`) is left
  as it is apart from the slash conversion, which is a no-op for it.
* What is passed to `NtCreateFile`: `sub_0018081A` takes the buffer pointer as `arg1`,
  `RtlInitAnsiString` (ordinal 289, slot `0x281C6C`) points an `ANSI_STRING` at it, and builds
  `OBJECT_ATTRIBUTES { RootDirectory = 0xFFFFFFFD (-3), ObjectName = &ansi, Attributes = 0x40 }`
  (`0x40` = `OBJ_CASE_INSENSITIVE`). Fields at `[ebp-0x20]` = `0xFFFFFFFD`, `[ebp-0x1C]` = `&ansi`,
  `[ebp-0x18]` = `0x40`. No byte of the path is changed by `sub_0018081A` (established).

### 2.3 The 7 arguments of `sub_0018081A` (established)

`sub_0018081A` is `stdcall` with 7 stack arguments (`ret 0x1c`): `arg1` path, `arg2` desired access,
`arg3` share access, `arg5` eagl open mode (mapped to an NT disposition), `arg6` attribute/options
flags word; `arg4` and `arg7` are not read. In the call from `sub_0017A3B0` (`0x17A4B6-0x17A4CF`):

| argument | value (eagl flags bit 0 = read-only) | meaning at NtCreateFile |
|---|---|---|
| arg1 | local buffer | path |
| arg2 | `0x80000000` (bit0 set) / `0xC0000000` | DesiredAccess; wrapper ORs `0x100080` → `0x80100080` / `0xC0100080` |
| arg3 | `1` (bit0 set) / `0` | ShareAccess (`FILE_SHARE_READ`) |
| arg4 | `0` | unused |
| arg5 | mode 3 (bits1/2 clear) → `1` | CreateDisposition `FILE_OPEN` (modes: 1→2 `CREATE`, 2→5 `OVERWRITE_IF`, 3→1 `OPEN`, 4→3 `OPEN_IF`, 5→4 `OVERWRITE`, the latter refused without write access) |
| arg6 | `0x80` | `0x80 & 0x7FA7` = `0x80` FileAttributes (`FILE_ATTRIBUTE_NORMAL`); bits converted to CreateOptions → `0x60` (`FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT`) |
| arg7 | `0` | unused |

`sub_0017A3B0` computes the flags from its `arg2`: bit0 selects read-only (`GENERIC_READ`
`0x80000000`, `ShareAccess` 1) vs read/write (`0xC0000000`, `ShareAccess` 0); bit1 and bit2 select
the disposition mode; bit6 is stored inverted in the file-table slot `+0x10` at success
(`0x17A52B-0x17A53E`). For the boot header reads the flags value is `1`
(`sub_00178CD0` type 9 pushes `1, 1`; `sub_001798B0`/`sub_001A9CF0` pass `1`) and the file opens
with `DesiredAccess 0x80100080`, `ShareAccess 1`, `FileAttributes 0x80`,
`CreateDisposition FILE_OPEN`, `CreateOptions 0x60` (established).

### 2.4 The retry loop: 8 identical attempts (established)

```
17A3CC  eax = [0x334E68]               ; retry count (7 after sub_000EA980)
17A3D2  [esp+0x10] = eax
... path built once (2.2) ...
.L_17A4B6
        edx = [esp+0x18]               ; 1 (read-only) or 0
        eax = [esp+0x10]               ; 0x80000000 or 0xC0000000
        push 0; push 0x80; push ebp(=mode); push 0
        push edx; push eax; lea ecx,[esp+0x34] (the same buffer); push ecx
        call sub_0018081A
        cmp eax, -1
        jne success
        eax = retry; edx = eax; dec eax; store; test edx,edx; jg .L_17A4B6
```

* Attempts: 1 + 7 = **8** (`sub_0018081A` itself makes exactly one `NtCreateFile` call per
  invocation; it returns `-1` on failure, `0x180972`).
* **Nothing changes between attempts.** The buffer is filled once before the loop and the loop
  calls `sub_0018081A` with the same pointer, same access, same share, same disposition, same
  options; only the local retry counter is decremented. There is no case switch, slash-direction
  toggle or drive-letter change anywhere in the loop; the slash conversion ran once before it
  (established).

| attempt | string passed to `NtCreateFile` (`args`) | counter after failure |
|---|---|---|
| 1..8 (8 rows, identical) | `"D:\data\scripts\scdat.big"`, access `0x80100080`, share `1`, disposition `FILE_OPEN` (`1`), attributes `0x80`, options `0x60` | 7→6→5→4→3→2→1→0→-1 (the loop tests the old value > 0; it ends after the 8th failure) |

* After the 8th failure: `0x17A4F1 mov eax,[0x334E54]` — `0x00334E54` is block field `+0x0C`
  (not an index); if non-null it is called, and `al != 0` makes `sub_0017A3B0` return failure.
  `sub_000EA980` installed `0x000E9680` there and set the retry count field `+0x20`
  (`0x00334E68`) to `7` via `sub_00176DB0`/`sub_00176DF0` (`0x0EAAA4-0x0EAAC9`) (established).
* `sub_0017A5A0` (read/seek) reads the same retry count at `0x17A5A9` and has the same 8-attempt
  shape for `sub_0017F691` and `sub_0017F44A`, with the same callback at `0x17A684`/`0x17A775`.
  It works on the handle produced by `sub_0017A3B0`; no path string is involved (established).
* After a successful `sub_0018081A` the slot's handle is stored at `0x39E884 + slot*0x14`,
  size is read via `sub_0017FE73`, and `~slot` is returned to the caller through `arg3`
  (`0x17A521-0x17A553`) (established).

### 2.5 `sub_00176DB0` / `sub_00176DF0` are not path munging (established)

The pair copies the 0x28-byte eagl file-system settings block at `0x00334E48` into/out of a caller
record:

* `sub_00176DB0(rec)`: saves `[0x334E70]` into `[0x334E58]` (block `+0x10`) and copies 0x28 bytes
  from `0x334E48` into `rec`; it does not touch the drive prefix string's contents.
* `sub_00176DF0(rec)`: copies `rec[0]` bytes back to `0x334E48` and restores
  `[0x334E70] = [0x334E58]`.
* Callers: `sub_000EA980` (install failure callback `0x0E9680` at `+0x0C` and retry count `7` at
  `+0x20`), `sub_00173550`, `sub_00173D50` (read a settings copy; they call a callback from the
  copy). No path string passes through either function (established from their code and callers).

## 3. Table A — game-data path literals (98)

Columns: **VA** of the string in the XBE; **literal** (as stored, C string); **rip** = result of a
component-by-component, case-exact walk under `C:/Users/dougl/GitHub/SSX3-recomp/game`
(`Y` = exists exactly, `N` = exists only under a different case, `n/a` = no such file); **notes**
= member for `|` literals, boot use, or the address of the first reference in the image (code
immediate or data pointer). All rows are **established**.

| VA | literal | rip | notes |
|---|---|---|---|
| `0x00281EE0` | `data/char/anm.big\|data/char/basic.afl` | Y | member `data/char/basic.afl`; ref `0x2FC6E0` |
| `0x00282140` | `data/char/anm.big` | Y | ref `0x1330A` |
| `0x0028521C` | `data/be/charDB.dbl` | Y | ref `0x4A688` |
| `0x002856F0` | `data/char/viggotxx.big\|deiter_icons.xsh` | Y | member `deiter_icons.xsh`; ref `0x4CE49` |
| `0x00285718` | `data/char/psymotxx.big\|psymon_icons.xsh` | Y | member `psymon_icons.xsh`; ref `0x4CE41` |
| `0x00285740` | `data/char/natetxx.big\|rocco_icons.xsh` | Y | member `rocco_icons.xsh`; ref `0x4CE39` |
| `0x00285768` | `data/char/elisetxx.big\|elise_icons.xsh` | Y | member `elise_icons.xsh`; ref `0x4CE31` |
| `0x00285790` | `data/char/grifftxx.big\|grommet_icons.xsh` | Y | member `grommet_icons.xsh`; ref `0x4CE29` |
| `0x002857BC` | `data/char/zoetxx.big\|zoe_icons.xsh` | Y | member `zoe_icons.xsh`; ref `0x4CE21` |
| `0x002857E0` | `data/char/mactxx.big\|mac_icons.xsh` | Y | member `mac_icons.xsh`; ref `0x4CE19` |
| `0x00285804` | `data/char/allegtxx.big\|arielle_icons.xsh` | Y | member `arielle_icons.xsh`; ref `0x4CE11` |
| `0x00285830` | `data/char/kaoritxx.big\|kaori_icons.xsh` | Y | member `kaori_icons.xsh`; ref `0x4CE09` |
| `0x00285858` | `data/char/mobytxx.big\|moby_icons.xsh` | Y | member `moby_icons.xsh`; ref `0x4CE01` |
| `0x00286038` | `data/char/boltxbx.dat` | Y | ref `0x302AD4` |
| `0x002861DC` | `data/be/rwrdxbx.dat` | Y | ref `0x302AF4` |
| `0x002880C8` | `data/textures/backs.xsh` | Y | ref `0x6EF3B` |
| `0x0028828C` | `data/fonts/menu.xsh` | Y | ref `0x71081` |
| `0x002882A8` | `data/textures/dot.xsh` | Y | ref `0x71035` |
| `0x002882C0` | `data/fonts/debugfnt.ffn` | Y | ref `0x71000` |
| `0x00288388` | `data/ui/mapgfx.big` | Y | ref `0x71382` |
| `0x00288758` | `data/locale/ovspan.loc` | Y | ref `0x3078EC` |
| `0x00288770` | `data/locale/ovgrmn.loc` | Y | ref `0x3078E8` |
| `0x00288788` | `data/locale/ovfren.loc` | Y | ref `0x3078E4` |
| `0x002887A0` | `data/locale/ovamer.loc` | Y | ref `0x3078E0` |
| `0x002887B8` | `data/locale/crspan.loc` | Y | ref `0x3078DC` |
| `0x002887D0` | `data/locale/crgrmn.loc` | Y | ref `0x3078D8` |
| `0x002887E8` | `data/locale/crfren.loc` | Y | ref `0x3078D4` |
| `0x00288800` | `data/locale/cramer.loc` | Y | ref `0x3078D0` |
| `0x00288818` | `data/locale/fespan.loc` | Y | ref `0x3078CC` |
| `0x00288830` | `data/locale/fegrmn.loc` | Y | ref `0x3078C8` |
| `0x00288848` | `data/locale/fefren.loc` | Y | ref `0x3078C4` |
| `0x00288860` | `data/locale/feamer.loc` | Y | ref `0x3078C0` |
| `0x00288878` | `data/locale/cmnspan.loc` | Y | ref `0x3078BC` |
| `0x00288890` | `data/locale/cmngrmn.loc` | Y | ref `0x3078B8` |
| `0x002888A8` | `data/locale/cmnfren.loc` | Y | ref `0x3078B4` |
| `0x002888C0` | `data/locale/cmnamer.loc` | Y | ref `0x3078B0` |
| `0x00289598` | `data\movies\intro.mad` | Y | ref `0x3083C8` |
| `0x002895B0` | `data\movies\intro_dj.mad` | N | ref `0x3083C4`; on disk: Intro_DJ.mad |
| `0x002895CC` | `data\movies\thx.mad` | Y | ref `0x3083C0` |
| `0x002895E0` | `data\movies\eabig.mad` | Y | ref `0x3083BC` |
| `0x0028CD48` | `data/char/rwrdxbx.big\|poster_icon.xsh` | Y | member `poster_icon.xsh`; archive spells it upper-case; ref `0x95791` |
| `0x0028CD70` | `data/char/rwrdxbx.big\|tradingcard_icon.xsh` | Y | member `tradingcard_icon.xsh`; archive spells it upper-case; ref `0x95881` |
| `0x0028CD9C` | `data/char/rwrdxbx.big\|gallery_icon.xsh` | Y | member `gallery_icon.xsh`; archive spells it upper-case; ref `0x95971` |
| `0x0028CDC4` | `data/char/rwrdxbx.big\|video_icon.xsh` | Y | member `video_icon.xsh`; archive spells it upper-case; ref `0x95A61` |
| `0x0028CDEC` | `data/char/rwrdxbx.big\|toy_icon.xsh` | Y | member `toy_icon.xsh`; archive spells it upper-case; ref `0x95B51` |
| `0x0028EEDC` | `data\movies\st3xsell.mad` | Y | ref `0x309AC0` |
| `0x0028EEF8` | `data\movies\nflxsell.mad` | Y | ref `0x309ABC` |
| `0x0028EF14` | `data\movies\nfsxsell.mad` | Y | ref `0x309AB8` |
| `0x0029AEFC` | `data/ui/courspic.big` | Y | ref `0xD7CCC` |
| `0x0029AF2C` | `data/ui/charpic.big` | Y | ref `0xD7C29` |
| `0x0029B524` | `D:\data\icon\Replay\SaveImage.xbx` | Y | passed to XAPI vtable `+0x98` (`sub_000DD200`), not the eagl open |
| `0x0029B548` | `D:\data\icon\Options\SaveImage.xbx` | Y | passed to XAPI vtable `+0x98` (`sub_000DD200`), not the eagl open |
| `0x0029B56C` | `D:\data\icon\Game\SaveImage.xbx` | Y | passed to XAPI vtable `+0x98` (`sub_000DD200`), not the eagl open |
| `0x002DDD58` | `data/char/othertxx.big` | Y | boot: header read via pointer table `0x3135DC..0x313608` (`sub_000E2220`) |
| `0x002DDD70` | `data/char/viggotxx.big` | Y | boot: header read via pointer table `0x3135DC..0x313608` (`sub_000E2220`) |
| `0x002DDD88` | `data/char/psymotxx.big` | Y | boot: header read via pointer table `0x3135DC..0x313608` (`sub_000E2220`) |
| `0x002DDDA0` | `data/char/natetxx.big` | Y | boot: header read via pointer table `0x3135DC..0x313608` (`sub_000E2220`) |
| `0x002DDDB8` | `data/char/elisetxx.big` | Y | boot: header read via pointer table `0x3135DC..0x313608` (`sub_000E2220`) |
| `0x002DDDD0` | `data/char/grifftxx.big` | Y | boot: header read via pointer table `0x3135DC..0x313608` (`sub_000E2220`) |
| `0x002DDDE8` | `data/char/zoetxx.big` | Y | boot: header read via pointer table `0x3135DC..0x313608` (`sub_000E2220`) |
| `0x002DDE00` | `data/char/mactxx.big` | Y | boot: header read via pointer table `0x3135DC..0x313608` (`sub_000E2220`) |
| `0x002DDE18` | `data/char/allegtxx.big` | Y | boot: header read via pointer table `0x3135DC..0x313608` (`sub_000E2220`) |
| `0x002DDE30` | `data/char/kaoritxx.big` | Y | boot: header read via pointer table `0x3135DC..0x313608` (`sub_000E2220`) |
| `0x002DDE48` | `data/char/mobytxx.big` | Y | boot: header read via pointer table `0x3135DC..0x313608` (`sub_000E2220`) |
| `0x002DEBA0` | `data/char/rwrdxbx.big` | Y | boot: header read via `[0x313C5C]` (`sub_000E2220`) |
| `0x002DEBB8` | `data/char/mdlxbx.big` | Y | boot: header read via `[0x313C60]` (`sub_000E2220`) |
| `0x002DEBEC` | `data/fonts/hudfont.ffn` | Y | boot: `sub_000E2220` font header read |
| `0x002DEC04` | `data/fonts/fefont.ffn` | Y | boot: `sub_000E2220` font header read |
| `0x002DEC38` | `data/config/input2.map` | Y | boot: `sub_000E2220` loads input map B (`sub_000E0C00`) |
| `0x002DEC50` | `data/config/input.map` | Y | boot: `sub_000E2220` loads input map A (`sub_000E0C00`) |
| `0x002DEC78` | `data/scripts/scdat.big` | Y | boot: unguarded 0x64-byte header read (`sub_000E2220` -> `sub_00175720`; the call in #76) |
| `0x002DEC90` | `data/audio/speech.big` | Y | boot: exists probe + header read (`sub_000E2220`) |
| `0x002DECA8` | `data/audio/audio.big` | Y | boot: exists probe + header read (`sub_000E2220`) |
| `0x002DECC0` | `data/audio/music2.big` | Y | boot: exists probe + header read (`sub_000E2220`) |
| `0x002DECD8` | `data/audio/music.big` | Y | boot: exists probe + 0x64-byte header read (`sub_000E2220` -> `sub_001A9CF0`, `sub_00175720`) |
| `0x002E2F7C` | `data/movies/EBC3.mad` | Y | ref `0x2E2F60` |
| `0x002E2F94` | `data/movies/DBC2.mad` | Y | ref `0x2E2F44` |
| `0x002E2FAC` | `data/movies/ABC1.mad` | Y | ref `0x2E2F28` |
| `0x002E2FC4` | `data/scripts/scdat.big\|data/scripts/scdat_main.big` | Y | member `data/scripts/scdat_main.big`; ref `0x31AF94` |
| `0x002E2FF8` | `data/scripts/scdat.big\|data/scripts/scmasterdbg.dat` | Y | member `data/scripts/scmasterdbg.dat`; ref `0x31AF90` |
| `0x002E302C` | `data/scripts/scdat.big\|data/scripts/scmaster.dat` | Y | member `data/scripts/scmaster.dat`; ref `0x31AF8C` |
| `0x002E3120` | `data/scripts/scdat.big\|data/scripts/scfilter` | Y | member `data/scripts/scfilter`; ref `0xF91A7` |
| `0x002E3FF4` | `data/config/music.inf` | Y | ref `0x31D7B0` |
| `0x002E47F4` | `data/config/speech.inf` | Y | ref `0x31EA28` |
| `0x002E4C44` | `data/config/mix.inf` | Y | ref `0x31F21C` |
| `0x002E4C58` | `data/config/playlist.inf` | Y | ref `0x31F218` |
| `0x002E4C74` | `data/config/crowd.inf` | Y | ref `0x31F214` |
| `0x002E4C8C` | `data/config/banks.inf` | Y | ref `0x31F210` |
| `0x002E50E4` | `data/audio/audio.big\|data\audio\LoadingScreen.bnk` | Y | member `data/audio/LoadingScreen.bnk`; ref `0x31F870` |
| `0x002E57B8` | `data/audio/english.big` | Y | ref `0x118A0E` |
| `0x002E57D0` | `data/audio/spanish.big` | Y | ref `0x1189F1` |
| `0x002E57E8` | `data/audio/german.big` | Y | ref `0x1189CF` |
| `0x002E5800` | `data/audio/french.big` | Y | ref `0x1189AD` |
| `0x002E66BC` | `data/config/watrig.adl` | Y | ref `0x32254C` |
| `0x002E9D98` | `data/textures/crwd.xsh` | Y | ref `0x140138` |
| `0x002EAF1C` | `data/textures/particle.xsh` | Y | ref `0x146665` |
| `0x002EAF38` | `data/textures/effects.xsh` | Y | ref `0x146650` |
| `0x002F7A54` | `data/worlds/irr.dat` | Y | ref `0x1E26DD` |

Notes to table A:

* `|` is the eagl archive-member separator (`sub_00178BD0` splits on it with `strchr`). For those
  rows the archive part before `|` is the host file checked in the `rip` column, and the member
  string is looked up inside the archive. The archive `data/char/rwrdxbx.big` stores its icon
  members in upper case (`POSTER_ICON.xsh`, `TRADINGCARD_ICON.xsh`, `GALLERY_ICON.xsh`,
  `VIDEO_ICON.xsh`, `TOY_ICON.xsh`) while the literals are lower case (established by scanning the
  archive bytes). This is an in-archive name question, not a host-path case question.
* The 21 `archive|member` rows: 1 `anm.big`, 10 rider texture bigs, 5 `rwrdxbx.big` icons,
  4 `scdat.big` members, 1 `audio.big` member.
* The three `D:\data\icon\...\SaveImage.xbx` literals are passed to an XAPI vtable method `+0x98`
  from `sub_000DD200` (`0xDD4A7`, `0xDD4BC`, `0xDD4DD`), not through the eagl open path; their
  files exist case-exactly in the rip.
* Boot rows: `sub_000E2220` calls `sub_001A9CF0` (exists probe) then `sub_00175720` (0x64-byte
  header read) for `data/audio/music.big`, `music2.big`, `audio.big`, `speech.big` in that order
  (`0xE2225-0xE22C6`), then the unguarded `sub_00175720("data/scripts/scdat.big", 0, 0x64, …)` at
  `0xE22D5` (the call in the #76 report), then header reads of `[0x313C60]` = `data/char/mdlxbx.big`
  and the 11 pointers `0x3135DC..0x313608` (rider `*txx.big`), then `[0x313C5C]` =
  `data/char/rwrdxbx.big`. Those pointer tables are initialised in the image to the strings listed
  (established). The input maps (`0x2DEC50`, `0x2DEC38`) and fonts (`0x2DEBEC`, `0x2DEC04`) are
  loaded in the same function (`0xE2363-0xE2447`, established).

## 4. Table B — path fragments, prefixes and format patterns (49)

These do not name a complete file on their own; they are composed into names at run time. All rows
are **established** (string in the image with at least one reference, except where noted).

| VA | literal | notes |
|---|---|---|
| `0x002EDDB0` | `D:` | drive prefix string pointed to by `[0x334E70]`: two characters, no backslash |
| `0x002EDDB4` | `%s\%s\%s` | `sprintf` format used when `[0x39E760]` is non-empty: `D:<extra>\<name>` (unreached) |
| `0x002EDDC0` | `%s\%s` | `sprintf` format on the open path: `D:<name>` with a `\` between (`sub_0017A3B0`, `sub_0017A930`) |
| `0x002880A0` | `.big` | extension appended by world file builders |
| `0x002880A8` | `data/worlds/` | world path prefix: `%s%s` with a world asset name (`sub_000E0490`, `sub_000CC0A0`, ...) |
| `0x002883B8` | `.xsh` | extension appended to UI page names |
| `0x002895F8` | `\|data/char/fe.afl` | member suffix passed to the FE object (`sub_000809C0`); member of a runtime-composed archive name |
| `0x00289C80` | `data/ui/fe` | UI prefix: `data/ui/fe` + `.lui` / `_1.xsh` (both exist) |
| `0x00299E68` | `data/ui/ov` | UI prefix: `data/ui/ov` + `.lui` / `_1.xsh` (both exist) |
| `0x0029AD8C` | `data/ui/su` | UI prefix: `data/ui/su` + `.lui` / `_1.xsh` (both exist) |
| `0x0029AEF4` | `\|%s.xsh` | member format `\|%s.xsh` for `data/ui/courspic.big` |
| `0x0029AF20` | `\|%s%s.xsh` | member format `\|%s%s.xsh` for `data/ui/charpic.big` |
| `0x0029B35C` | `data/ui/gl` | UI prefix: `data/ui/gl` + `.lui` / `_1.xsh` (both exist) |
| `0x0029B4E8` | `data/ui/fl` | UI prefix: `data/ui/fl` + `.lui` / `_1.xsh` (both exist) |
| `0x0029B7EC` | `data/worlds/_` | world path prefix (alternate): `%s%s` (`sub_000E0490`) |
| `0x002E158C` | `\|%s\playback.big` | member format `\|%s\playback.big`, composed with `data\missions` (`sub_000EE090`) |
| `0x002E15A0` | `%s%s\%s_%08x.pb` | format `%s%s\%s_%08x.pb`, composed with `data\missions` (`sub_000EE230`) |
| `0x002E15B0` | `data\missions` | directory prefix `data\missions` (dir exists) for playback files |
| `0x002E30F4` | `data/scripts/scdat.big\|data/scripts/scdat_` | archive+member prefix, completed by `%s%08d.big` |
| `0x002E3150` | `.dat` | extension appended to `scfilter` |
| `0x002E3158` | `%s%08d.big` | format for numbered script data files |
| `0x002E3164` | `data/scripts/scdat.big\|data/scripts/` | archive+member prefix `data/scripts/scdat.big\|data/scripts/` |
| `0x002E41C0` | `data/` | `data/` prefix (audio path builders, `sub_00104FB0` etc.) |
| `0x002E41C8` | `audio/music2.big` | suffix `audio/music2.big` (composed with `data/` -> exists) |
| `0x002E41DC` | `audio/music.big` | suffix `audio/music.big` (composed with `data/` -> exists) |
| `0x002E4898` | `%slanghead.big` | format `%slanghead.big` |
| `0x002E48A8` | `%sheaders.big` | format `%sheaders.big` |
| `0x002E48C0` | `%s%s%s.dat` | format `%s%s%s.dat` |
| `0x002E48CC` | `audio/spanish.big` | suffix `audio/spanish.big` (with `data/` -> exists) |
| `0x002E48E0` | `audio/german.big` | suffix `audio/german.big` (with `data/` -> exists) |
| `0x002E48F4` | `audio/french.big` | suffix `audio/french.big` (with `data/` -> exists) |
| `0x002E4908` | `audio/english.big` | suffix `audio/english.big` (with `data/` -> exists) |
| `0x002E491C` | `audio/speech.big` | suffix `audio/speech.big` (with `data/` -> exists) |
| `0x002E5424` | `.bnk` | `.bnk` extension |
| `0x002E579C` | `data/audio/` | `data/audio/` prefix for the `GRNT_*.bnk` names (`sub_00117190`) |
| `0x002E56F0` | `GRNT_AI.bnk` | bank name fragment -> `data/audio/GRNT_AI.bnk` (exists) |
| `0x002E56FC` | `GRNT_none.bnk` | bank name fragment -> `data/audio/GRNT_none.bnk` (NO FILE in the rip) |
| `0x002E570C` | `GRNT_ari.bnk` | bank name fragment -> `data/audio/GRNT_ari.bnk` (exists) |
| `0x002E571C` | `GRNT_grf.bnk` | bank name fragment -> `data/audio/GRNT_grf.bnk` (exists) |
| `0x002E572C` | `GRNT_nat.bnk` | bank name fragment -> `data/audio/GRNT_nat.bnk` (exists) |
| `0x002E573C` | `GRNT_vig.bnk` | bank name fragment -> `data/audio/GRNT_vig.bnk` (exists) |
| `0x002E574C` | `GRNT_zoe.bnk` | bank name fragment -> `data/audio/GRNT_zoe.bnk` (exists) |
| `0x002E575C` | `GRNT_kao.bnk` | bank name fragment -> `data/audio/GRNT_kao.bnk` (exists) |
| `0x002E576C` | `GRNT_psy.bnk` | bank name fragment -> `data/audio/GRNT_psy.bnk` (exists) |
| `0x002E577C` | `GRNT_mob.bnk` | bank name fragment -> `data/audio/GRNT_mob.bnk` (exists) |
| `0x002E578C` | `GRNT_mac.bnk` | bank name fragment -> `data/audio/GRNT_mac.bnk` (exists) |
| `0x002E57A8` | `GRNT_eli.bnk` | bank name fragment -> `data/audio/GRNT_eli.bnk` (exists) |
| `0x002F873C` | `%s_1.xsh` | format `%s_1.xsh` |
| `0x002F87C8` | `%s.lui` | format `%s.lui` |

* `GRNT_none.bnk` (`0x002E56FC`) is the only fragment that composes to a file name with no file in
  the PAL rip (`data/audio/GRNT_none.bnk`). It is the default arm of the rider-bank switch in
  `sub_00117190` (the jump table covers indices 0..9; out-of-range falls to `0x117277`), composed
  as `sprintf(buf, "%s%s", "data/audio/", "GRNT_none.bnk")` and passed to `sub_000FDE60`.
  Whether that arm is reachable at run time is **inference**: the game boots with this same rip on
  the reference PC build, so a failed open there would have fired the halt callback; it is listed
  because the literal has no file.
* UI prefixes (`data/ui/fe|ov|su|gl|fl`, `0x289C80`, `0x299E68`, `0x29AD8C`, `0x29B35C`,
  `0x29B4E8`) have both composed files on disk case-exactly: `<prefix>.lui` and `<prefix>_1.xsh`
  for all five (established).

## 5. Table C — machine, save and dashboard path literals (35)

Not game-data opens (XAPI/save/dashboard/device paths); listed because the brief asks for any
`D:\…` forms and because they are the only other path literals in the image. Duplicate spellings
in the XBE's several string tables are listed once, at their first VA. All rows are **established**
(string + reference in the image).

| VA | literal | notes |
|---|---|---|
| `0x00281BD8` | `\Device\MU_0` | ref `0x2799C6` |
| `0x00281BE8` | `\Device\MU_%x` | ref `0x27AC3A` |
| `0x00281C00` | `\??\%c:` | ref `0x181466` |
| `0x002E6738` | `Data.ssx` | ref `0x322EE8` |
| `0x002E6744` | `SaveImage.xbx` | ref `0x322EE4` |
| `0x002E6754` | `SaveMeta.xbx` | ref `0x322EE0` |
| `0x002E6B14` | `\*.ssx` | ref `0x1219CF` |
| `0x002E6B1C` | `*.ssx` | ref `0x1218F2` |
| `0x002E6B24` | `%c:\%s\%s` | ref `0x121E92` |
| `0x002EDEC0` | `d:\%s` | ref `0x17C640` |
| `0x002EE0F8` | `\Device\Cdrom0` | ref `0x17E48B` |
| `0x002EE10C` | `\??\D:` | ref `0x2EE0F4` |
| `0x002EE114` | `\SaveMeta.xbx` | ref `0x1801A3` |
| `0x002EE23C` | `\??\` | ref `0x18056B` |
| `0x002EE32C` | `\Device\Harddisk0\Partition%d\` | ref `0x181260` |
| `0x002EE354` | `\Device\Harddisk0\partition0` | ref `0x2EE350` |
| `0x002EE374` | `\??\X:` | ref `0x3353BC` |
| `0x002EE37C` | `\??\W:` | ref `0x3353B4` |
| `0x002EE384` | `\??\Z:` | ref `0x2EE328` |
| `0x002EE3F4` | `\??\Y:` | ref `0x335438` |
| `0x002EE3FC` | `t:\$u\%s` | ref `0x182DC7` |
| `0x002EE418` | `contentmeta.xbx` | ref `0x18319C` |
| `0x002EE428` | `y:\XODash\xonlinedash.xbe` | ref `0x18335C` |
| `0x002EE444` | `y:\xboxdash.xbe` | ref `0x18333F` |
| `0x002EE454` | `d:\dashupdate.xbe` | ref `0x183322` |
| `0x002EE468` | `t:\$u\` | ref `0x1835E6` |
| `0x002EE4AC` | `\Device\Harddisk0\partition1\UDATA` | ref `0x335470` |
| `0x002EE4D0` | `\??\U:` | ref `0x335468` |
| `0x002EE4D8` | `\Device\Harddisk0\partition1\TDATA` | ref `0x335460` |
| `0x002EE4FC` | `\??\T:` | ref `0x335458` |
| `0x002EE504` | `\Device\Harddisk0\partition1\` | ref `0x335450` |
| `0x002EE524` | `\Device\CdRom0` | ref `0x335448` |
| `0x002EE76C` | `T:\$C\%08X%08X` | ref `0x185106` |
| `0x003353E4` | `\Device\Harddisk0\Partition2\` | ref `0x182E17` |
| `0x00335404` | `\Device\Harddisk0\Partition1\TDATA\%08x\$u\%s` | ref `0x183453` |

* `d:\ssx\code\xbox_eu\obj\releasedvd\ssx.pdb` (`0x002FB3EC`) is the linker-debug path, not a
  runtime path (no reference; inference from context).
* The `D:\...` literals that do name game data (`0x29B524`, `0x29B548`, `0x29B56C`) are in table A.

## 6. The port side: translation, case folding, and the `[FILE]` lines

### 6.1 `nt_create_file` on POSIX (pinned toolkit `241c20f`) (established)

* `nt_create_file` (`kernel_file.c` POSIX backend, lines 1383-1520 in `241c20f`) gets the guest
  string from the `OBJECT_ATTRIBUTES` `ANSI_STRING` (`xbox_path`), calls `posix_obj_path`:
  the path has a drive letter, so it goes to `xbox_translate_path(xbox_path, host_path, …)`.
* `xbox_translate_path` (`kernel_path.c`): the rule table matches `D:\` (case-insensitively) to the
  game directory, converts the remainder's `\` to `/`, strips a trailing `/`, then calls
  `fold_case(host_path_buf, strlen(base_dir))` unless the game directory is a mounted disc image
  (`base_dir == s_game_dir && xbox_XisoMounted()`; the XISO index lookup is itself case-insensitive
  with `strncasecmp`, `xiso.c:347`). On Android the game data is an extracted directory
  (`RECOMP_GAME_DIR`, default `./game` under the app folder or `/sdcard/Download/ssx3`,
  `src/android/sdl_main.c:204-236`), so the fold runs.
* `fold_case` walks the path after `base_dir` one component at a time, `opendir`/`readdir` the
  parent, prefers an exact `strcmp` match, else takes a same-length `strcasecmp` match and rewrites
  the component to the on-disk spelling. A component with no match (a file about to be created,
  or a genuinely missing file) is left as asked.
* `xbox_NtCreateFile` receives `D:\data\scripts\scdat.big`; `xbox_translate_path` turns it into
  `<game>/data/scripts/scdat.big` and `fold_case` rewrites the components to the on-disk names
  before `open()`. On the reporter builds (`d005932`, `cb1741c`) the same `fold_case` code is
  present (`xbox_translate_path` line 1071 in `d005932`'s `kernel_path.c`).

### 6.2 What is logged for a failed open (established, toolkit `241c20f` + repo `ba6359a`)

For a boot literal that fails (e.g. if `data/scripts/scdat.big` were missing) the POSIX path prints
these lines (`sub_0017A3B0` calls `NtCreateFile` 8 times, so item 1 repeats per attempt; items 2-3
are once per unique guest path unless the missing-file report is disabled):

1. `  [FILE] host open '<host_path>' failed: <strerror>` — POSIX `nt_create_file`
   (`kernel_file.c:1500`), where `<host_path>` is the **translated, folded host path** (e.g.
   `/sdcard/.../game/data/scripts/scdat.big`). Printed on every failed attempt (8 lines per eagl
   open; this line is not behind the 9-line `file_fail_note` cap, which covers read/EOF/write/query/
   set-info failures only, `kernel_file.c:1119`).
2. `  [FILE] <guest> (disp <n>) -> 0x<status> FAILED (win32 err=<n> ERROR_FILE_NOT_FOUND|ERROR_PATH_NOT_FOUND)`
   — the kernel bridge (`kernel_bridge.c:4732`, `bridge_create_file_impl`), where `<guest>` is the
   `OBJECT_ATTRIBUTES` string, i.e. the `D:\...` form produced by `sub_0017A3B0`, **not** the raw
   `data/...` literal. Status is `0xC0000034` (`NAME_NOT_FOUND`) or `0xC000003A`
   (`PATH_NOT_FOUND`); `win32 err` is `2` or `3`.
3. `  [FILE] missing <guest> -> <host>` — once per unique game-tree path, from
   `xbox_missing_note` (`kernel_missing.c:163`, `v0.18`'s missing-file report). Only a read-only
   `FILE_OPEN` of an absolute path in the game tree counts by default; repeats are counted instead
   of printed (`xbox_missing_is_reported`, so the FAILED line is also suppressed after the first
   attempt for that path). `RECOMP_MISSING_FILES=0` turns the report off and prints every FAILED
   line; `=all` lists probes too. A missing directory classifies the path as low confidence and
   prints nothing unless `=all`.
4. At `RECOMP_LOG_LEVEL=trace` the `XBOX_TRACE` line `NtCreateFile FAILED: <host> (errno=<e>)`
   (`kernel_file.c:1499`) is also emitted (the toolkit log level defaults to WARN;
   the toolkit's `xbox_log` writes `[HH:MM:SS.mmm] LEVEL [SUBSYS] msg` to stderr). If path
   translation itself fails (no rule), `xbox_log(XBOX_LOG_ERROR, "FILE", "NtCreateFile: path
   translation failed")` prints an `ERROR [FILE]` line and returns `STATUS_OBJECT_PATH_NOT_FOUND`
   (`kernel_file.c:1396`).

**Grade correction to the brief**: the untagged `  [FILE] ...` lines are graded **WARN** by the
port's log pump (`src/log.c:260`, `{"[FILE]", LOG_WARN}`), so at the default level they appear as
`HH:MM:SS.mmm +s WARN  [FILE] ...` (on Android via `ssx3_log_pump_line` and logcat tag `SSX3`), not
as `ERROR [FILE]`. The only `ERROR`-level `[FILE]` line on this path is the toolkit's
`NtCreateFile: path translation failed`. (The port's own `sub_000E9680` override logs an
`ERROR [DISC]` line when the retry budget is exhausted.)

## 7. Question 4 — what static analysis cannot cover

These names are built at run time and are **not** in tables A/B/C:

* **World files**: `sub_000E0490` builds each resource path with `sprintf("%s%s", prefix, name)`
  using prefix `data/worlds/` (`0x2880A8`) or `data/worlds/_` (`0x29B7EC`) and a name returned by
  `sub_0004FE50(resource index)` from resource records (`0x312AC4 + index*16`), i.e. from loaded
  world data. The only literal world file is `data/worlds/irr.dat` (`0x2F7A54`).
* **Archive members** not spelled as literals: `|` splits and `%s` member formats (`|%s.xsh`,
  `|%s%s.xsh`, `|%s\playback.big`), numbered script data (`%s%08d.big`, `scdat_` prefix), audio
  bank/header names (`%slanghead.big`, `%sheaders.big`, `%s%s%s.dat`), and everything the world
  streamer loads inside `bam.big` (xsb/xsh names, offset tables). Those names come from data files
  (`data/config/*.inf`, `data/be/*.dbl`, `data/worlds/bam.big`, `scdat.big`'s `BIGF` directory).
* **Save and cache names** built by XAPI (`t:\$u\%s`, `T:\$C\%08X%08X`, `%c:\%s\%s`, user save
  names).
* **Pointer slots**: the pointer tables at `0x3135DC..` and `0x313C5C/60` are writable globals
  initialised to the literals in table A; code could in principle overwrite them at run time (no
  writer found statically, but the audit checked their initial contents).
* **The failing operation on a reporter's phone**: the image contains no phone-specific data; the
  `#74`/`#76` report attachments predate the #78 logging (builds `65fdff7` and `6020516`), so no
  `[FILE]` line exists for that run, and the halt path ends inside the toolkit's
  `nt_create_file`/`xbox_NtReadFile`. A read/seek failure (`NtReadFile`/`NtSetInformationFile`,
  `sub_0017A5A0`) or a missing/corrupt data file, not a case difference in the literals, is what the
  static evidence points to for those runs — **inference** from the absence of a literal mismatch
  plus the presence of the POSIX fold; #78's lines now settle it once a reporter runs that build.

## 8. Question 5 — verdict on a case-insensitive host open

* No literal in table A needs a case-insensitive host open: the one case mismatch
  (`data\movies\intro_dj.mad`, `0x002895B0`, on disk `Intro_DJ.mad`) is the bit-2 entry of the
  movie table at `0x3083BC` (bit 0 `eabig.mad`, bit 1 `thx.mad`, bit 2 `intro_dj.mad`, bit 3
  `intro.mad`; mask at `0x3083B8` starts at `7`). The port holds the mask at `0` (default
  `RECOMP_SKIP_INTRO`, and `src/android/sdl_main.c:287` sets `RECOMP_SKIP_INTRO=1`), so the movie
  is not opened on Android at all; if it were, the pinned toolkit's `fold_case` would resolve it
  on POSIX, and Windows is case-insensitive natively.
* Adding an `FNM_CASEFOLD`-style lookup inside `nt_create_file` would duplicate the existing
  `fold_case` in `xbox_translate_path` and still miss the one POSIX open that bypasses
  `xbox_translate_path`: relative names joined to a `RootDirectory` handle in `posix_obj_path`
  (`kernel_file.c:1354-1381`), which returns before `fold_case` (save-directory files). If a
  case-insensitive host open is wanted as a belt-and-braces measure, the right place is that join
  (or `fold_case` on its result), not the literal paths.
* What `fold_case` does not do: it does not fold when a directory component is missing or
  unreadable (`opendir` fails → component left as asked), and it leaves the path as asked when no
  entry matches (so it cannot invent a file). A genuinely missing file, a permission/EMFILE
  failure, or a read error is therefore still reportable by the #78 lines.

## 9. Corrections to the task brief

* `0x002EDDB0` is **`"D:"`** (three bytes including NUL), not `"D:\"`; the backslash is supplied by
  the format `"%s\\%s"` at `0x002EDDC0`.
* `0x00334E54` is the block field `+0x0C`, a callback **pointer** (installed as `0x000E9680`), not
  an index; the retry count is `+0x20` = `0x00334E68` (set to 7).
* "POSIX `nt_create_file` opens host paths exact-case (only directory enumeration uses
  `FNM_CASEFOLD`)" is superseded: `xbox_translate_path` folds every translated component through
  `fold_case()` on POSIX (present since upstream `8f6c290` / `f75bc52`, in all per-release toolkit
  pins checked: `d005932`, `cb1741c`, `241c20f`).
* `[FILE]` lines from the toolkit/bridge are graded **WARN** by `src/log.c`, not ERROR (see §6.2);
  `file_fail_note`'s 9-line cap covers read/EOF/write/query/set-info failures, while the POSIX
  `host open` line is uncapped and repeats per retry attempt.

## 10. Evidence ledger

| Claim | Evidence |
|---|---|
| 98 game-data literals + 49 fragments + 35 machine/save literals, with VAs and reference addresses | **established** — NUL-terminated string scan of the 12 mapped XBE sections; every listed VA has a 32-bit reference in the image (code immediate or data pointer) |
| Rip match column: 97/98 table A literals match case-exactly; `intro_dj.mad` vs `Intro_DJ.mad` | **established** — component walk of the rip with `os.listdir` exact-string comparisons |
| 21 `archive\|member` literals; member bytes differ in case for the 5 `rwrdxbx.big` icon members | **established** — literal bytes vs archive bytes (`BIGF` directory strings) |
| `sub_0017A3B0` prefixes `D:` + `\` and converts `/`→`\` once; 8 attempts use the identical string and parameters | **established** — `sub_0017A3B0.s` instructions `0x17A432-0x17A4F0`; `sub_0018081A.s`; retry counter at `0x334E68` = 7 from `sub_000EA980.s` `0x0EAAC1` |
| `sub_0018081A` calls ordinal 190 (`NtCreateFile`) with `OBJ_CASE_INSENSITIVE` and the converted `D:\...` path | **established** — `sub_0018081A.s` (`0x18087F` `RtlInitAnsiString`, `0x1808FC` `0x40`, `0x18093C` call `[0x281CB4]`), thunk slot value `0x800000BE` |
| POSIX translator runs `fold_case` for game-dir paths unless an XISO image is mounted; XISO lookup is case-insensitive | **established** — `kernel_path.c:805-858,1070-1071`, `xiso.c:347` at `241c20f`; same code at `d005932` and `cb1741c` |
| Reporters' builds contain `fold_case` | **established** — `65fdff7` pins `d005932`, `6020516` pins `cb1741c`; git ancestry check for `f75bc52` |
| `nt_create_file` receives the `D:\...` guest string and logs the translated host path | **established** — `kernel_file.c:1383-1520`; `kernel_bridge.c:4703-4745` |
| The `[FILE]` lines are graded WARN by `src/log.c`; `ERROR [FILE]` only from the toolkit `xbox_log` error | **established** — `src/log.c:260` `k_tags`, `grade()`; `kernel_thunks.c:86-113` |
| `intro_dj.mad` is bit 2 and not opened on Android by default | **established** — table at `0x3083BC`, mask `0x3083B8`, `src/main.c:1509-1523`, `src/android/sdl_main.c:287` |
| `GRNT_none.bnk` is not reachable in normal play | **inference** — no file in the rip; the reference build boots the same rip (a failed eagl open would halt it) |
| The phone halts in #74/#76 from something other than a literal case mismatch | **inference** — literals match; POSIX fold exists in the reporter toolkit pins; reports predate #78 logging |
