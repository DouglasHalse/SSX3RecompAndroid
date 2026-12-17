# D3D pushbuffer hand-off — static notes

Static reverse engineering of the statically linked XDK D3D (XDK 5558, section
`D3D` `0x0022A6E0–0x0024D8E0`) in SSX 3, against the toolkit's async GPU
executor. Static analysis only: `decomp/asm/D3D/*.s` (main checkout), XBE image
data, and the toolkit sources (`third_party/xboxrecomp/src/kernel/`,
`src/ssx3_overrides.c`). Register names from xemu's `nv2a_regs.h` (master) and
its `pgraph.c` where a name exists. Itemised "inferred" items are marked
*(inferred)*.

Device struct (D) = `0x0024B0E0` (static, in the section's zero-filled tail
`0x00249DF4–0x0024D8E0`); `[0x0024B0D8]` holds D (`sub_0023F720 @0x0023F759-
0x0023F763`).

## 1. Summary

1. **Kickoff** does two things and waits on one bit: `sfence`, then
   `NV_PFB_WBC |= NV_PFB_WBC_FLUSH` (`0xFD100410` bit 16), spin until the GPU
   clears it (self-clearing), then write `NV_USER_DMA_PUT` (`[[dev+0x1C10]+0x40]`
   = `0xFD800040`) = write cursor `& 0x0FFFFFFF`. D3D does **not** wait for the
   FIFO to consume the kick in SSX 3: the optional post-kick wait is gated on
   `[0x0024AC30]`, which is BSS zero in this image.
2. **Fences** are sequence numbers (D+0x2C, +2 per fence), not addresses. A fence
   block (`sub_00234B30`) is 8 dwords: `subch5 method 0x0310` (latch into
   `NV_PGRAPH 0x400B10`), `BACK_END_WRITE_SEMAPHORE_RELEASE(seq)` (0x1D70, the
   program-visible fence the GPU writes into `*[dev+0x30]`), then
   `SET_COLOR_CLEAR_VALUE(0)` ×2 — two modifiable slots.
3. **`BlockOnTime`** (`sub_00234BE0`) spins on the fence when the block is close;
   when the block is ≥0x2400 bytes ahead of the GPU's progress it rewrites the
   last two slots of the block to `WAIT_FOR_IDLE(0)` and **`NO_OPERATION(5)`**,
   re-triggers the WBC flush, waits for the `0x0310` latch to match the fence,
   re-measures (needs ≥0x2000 bytes), resets the wake event and sleeps on it.
4. **The wake is D3D's own GPU interrupt**: PGRAPH traps the non-zero
   `NO_OPERATION` (NSOURCE=NOTIFICATION, TRAPPED_ADDR/DATA, PGRAPH_INTR.ERROR),
   D3D's ISR/DPC (`0x23B290` → `0x23BC60` → `0x23BA20` → `0x23B7B0`) sets the
   event with `KeSetEvent(dev+0x1DBC, 1, 0)` for opcode 5; opcode 1 (flip) is
   queued for a vblank and completed by the **vblank DPC** (`0x23B490`).
5. **Toolkit verdict**: the PFB-flush ack and the vblank tick are the real
   hardware behaviour; the 30 ms idle wake, the 2 ms block rescue, the SWM 2 ms
   pulse and the `sub_0023BA20` wrapper all exist because the toolkit's
   registers are plain RAM: `PGRAPH_INTR`/`PMC_INTR_0`/`PCRTC_INTR_0` are
   write-1-to-clear on hardware and D3D relies on that (it acks by writing the
   read value back). Model W1C + the PMC aggregation level and keep the FIFO
   stalled at the NOP until the last bit is acked; then the wake arrives exactly
   once per executed NOP and all four patches can go (details §4).

## 2. Function / field table

### Device struct D = `0x0024B0E0` (`[0x0024B0D8]` = D)

| Field | Meaning | Evidence |
|---|---|---|
| +0x00 | ring write cursor (VA in the `0x80000000|phys` mapping) | `sub_00234A10 @0x00234A22`, `sub_00234B30 @0x00234B37`, `sub_00234D50 @0x00234DCB` |
| +0x04 | ring safe limit (`cursor + reserve - 0x204`) | `sub_00234680 @0x002346BB`, `sub_00234D50 @0x00234E43` |
| +0x08 | flags: 0x4 alternate segment (uses +0x76C, +0x760), 0x800/0x1000 kick hints, 0x2000 "kicked" (dormant, §3.1), 0x4000 camera-active in Present | `sub_00234A10 @0x00234A16`, `sub_00234D50 @0x00234D58/@0x00234E52`, `sub_0022D270 @0x0022D30E/@0x0022D31A`, `sub_0022D180 @0x0022D1B2` |
| +0x24 / +0x28 | ring base / end (bounds check for DMA_GET) | `sub_00234680 @0x00234695–0x002346AD`, `sub_00234850 @0x00234880–0x00234898` |
| +0x2C | fence sequence ("write seq"), +2 per fence block | `sub_00234B30 @0x00234B44/@0x00234BB8`, `sub_00234680 @0x002346C8` (init 5) |
| +0x30 | **pointer** to the fence word the GPU updates | `sub_00234680 @0x002346C2/@0x002346CF` (init 3), `sub_00234870 @0x00234876` |
| +0x34 / +0x38 / +0x44 | fence-ring index / mask / `{seq, block}` array | `sub_00234680 @0x002346F3–0x00234712`, `sub_00234B30 @0x00234B9C–0x00234BB3` |
| +0x40 | ring size (lap size when wrapping) | `sub_00234D50 @0x00234DC8`, `sub_00234BE0 @0x00234C2F` |
| +0x60 | 64-entry hash of `{seq, block}` | `sub_00234B30 @0x00234B88–0x00234B96`, `sub_00234750 @0x0023476D–0x002347AD` |
| +0x760 / +0x764 / +0x768 / +0x76C | alternate segment descriptor / saved cursor+limit | `sub_0023EC40 @0x0023EC5B–0x0023EC9E` |
| +0x930 | MMIO base (`0xFD000000`) | `sub_0023A840 @0x0023AB72`, `sub_0022FE30 @0x0022FE35` |
| +0x19EC / +0x19F0 | optional BlockOnTime callback ptr / last arg | `sub_00234450 @0x0023445A`, `sub_00234BE0 @0x00234C55–0x00234C66` |
| +0x1C10 | pointer to the USER DMA window block (PUT +0x40, GET +0x44 = `0xFD800040/44`) | `sub_0023A840 @0x0023AB7A`, `sub_00234A10 @0x00234A5C–0x00234A68`, `sub_00234610 @0x00234610` |
| +0x1C18 | interrupt/DPC sub-object B = `dev+0x1C18`; B+0 = MMIO base, B+0x84 = KDPC, B+0x14 = vectored ISR, B+0x164/0x194 vblank DPC/event, **B+0x1A4 = BlockOnTime event (`dev+0x1DBC`)**, B+0x1B4 = flags, B+0x190 = vblank callback, B+0x1B8/B+0x1BC/B+0x1C0/B+0x1C4/B+0x1C8/B+0x1CC/B+0x1D0/B+0x1D4/B+0x1D8 = flip bookkeeping | `sub_00236008 @0x00236008–0x0023615A`, `sub_00234A10 @0x00234A2E`, `sub_0023BC60 @0x0023BD2A`, `sub_0023B490 @0x0023B490` |
| +0x2468 | frame/present counter (+1 per `sub_0022D180`) | `sub_0022D1E0`, `sub_0022D220`, `sub_00234A10 @0x00234AB2` |
| +0x1DD4 | published copy of +0x2468 (B+0x1BC) | `sub_00234A10 @0x00234AB8`, `sub_0023A840 @0x0023ACAC–0x0023ACD8` |

### Functions

| VA | Role | Evidence |
|---|---|---|
| `0x00234680` | ring allocation: `[0x24D8D4]` (default 0x80000) bytes, +0x24/0x28/0x00/0x04, seq init | `sub_00234680` |
| `0x00234750` | find fence record for a time (hash + ring) | `sub_00234750` |
| `0x00234850` (`D, sync`) | GPU progress pointer: DMA_GET if inside ring, else fence-derived; `sync=1` spins until `(PGRAPH 0x400B10 ^ fence) & 0x1F == 0` | `sub_00234850 @0x00234850–0x002348C8` |
| `0x00234420` (`D, rec, progress`) | bytes from progress to the record's block, lapped, clamped ≥0 | `sub_00234420` |
| `0x002348D0` | PFB WBC flush: `0xFD100410 |= 0x10000`, spin until clear | `sub_002348D0` |
| `0x00234A10` (`D`) | KickOff (see §3.1); dormant "kicked" short path on D+8 bit 13 | `sub_00234A10` |
| `0x00234AC0` (`D`) | KickOff that always waits for consumption; called from the D3D8 band callback `0x230BE0` (request `0x87000001`) | `sub_00234AC0 @0x00230CFC` |
| `0x00234B30` (`D, flags`) | emit one fence block; bit0 also rings it, bit1 skips kickoff; returns seq | `sub_00234B30` |
| `0x00234D50` (`D, want, ...`) | ring roll/wrap: JUMP at cursor, BlockOnTime(…, 8), fence block flags=3 | `sub_00234D50` |
| `0x00234BE0` (`time, flags`) | BlockOnTime (see §3.3) | `sub_00234BE0` |
| `0x00234EF0 / 0x00234F10 / 0x00234F90` | callers: BlockOnTime(dev+0x2C, 2), or (obj→fence, 2 / 0x10) | `sub_00234F90` |
| `0x00234E90 / 0x00234EA0` | MakeSpace for a word / N dwords → 0x234D50 | `sub_00234E90`, `sub_00234EA0` |
| `0x0022FE30` | "GPU consumed": `PFIFO CACHE1_DMA_PUT (0x3240) == CACHE1_DMA_GET (0x3244)` and `PGRAPH 0x400700 == 0` → 0 | `sub_0022FE30` |
| `0x0023B290` | vector-3 ISR (args: int, ctx=B): if B+0xA0 ≠0 and `PMC_INTR_EN_0` ≠0 → vblank pre-work, clear `PMC_INTR_EN_0`, `KeInsertQueueDpc(B+0x84)`, returns 1 | `sub_0023B290`, `0x281e6c`=KeInsertQueueDpc |
| `0x0023BC60` | DPC routine (ctx=B): dispatch `PMC_INTR_0` bits 12 (PGRAPH→0x23BA20), 20, 24 (PCRTC→0x23B490), 8 (PFIFO→0x23BAD0), 16; loops while a handler returns ≠0; restores `PMC_INTR_EN_0` from B+0xB4 | `sub_0023BC60` |
| `0x0023BA20` | PGRAPH interrupt service: reads `PGRAPH_INTR/TRAPPED_ADDR/NSOURCE`, W1C ack, method 0x100 → `0x23B7B0(data)` | `sub_0023BA20` |
| `0x0023B7B0` | software-method data handler: opcode = data&0x1F, arg = data>>5; 1 flip, 5 wake event block, 6/7, 8 RDI pair, 9, 11-14; others DbgBreak | `sub_0023B7B0`, jump table `0x0023B9E4` |
| `0x0023B490` | vblank DPC: count++, vblank status, clear `PCRTC_INTR_0` and wait `PMC_INTR_0` bit24 clear, `KeSetEvent(B+0x194,1,0)`, flip release via `0x23B3B0` | `sub_0023B490` |
| `0x0023B3B0` | flip queue release: when vblank count reaches the slot target → `NV_PGRAPH_INCREMENT (0x40071C) |= 2` (READ_3D), `0x239AF4`, gamma if pending | `sub_0023B3B0`, `0x23B270` = `rdtsc` |
| `0x002348D0` callers | far path of BlockOnTime, flip handler 0x23B7B0 (8/9), `sub_0023F5A0` | `sub_00234BE0 @0x00234CAC/@0x00234CDD` |
| `0x0022CE40 / 0x0022D030` | emit the present/flip block (see §3.5) | `sub_0022CE40 @0x0022CEFA–0x0022CF8C` |
| `0x0022D180` | Present: pre-fence `BlockOnTime`, flip block, `0x22D140` post-fence block, frame counter++ | `sub_0022D180` |
| `0x00239AF4` | write `time` (adjusted by the vblank timer) to `0xFD600800` | `sub_00239AF4` |
| `0x00239B76` | gamma ramp via VGA palette port `0xFD6013C8/9` | `sub_00239B76` |

### NV2A registers touched (MMIO base `0xFD000000`)

| Offset | xemu name | D3D use |
|---|---|---|
| `0x000100` | NV_PMC_INTR_0 | polling: bits 8, 12, 16, 20, 24 (`sub_0023BC60`, `sub_0023B2FC`); W1C by gadget `0x23BCD0` clears PCRTC bit |
| `0x000140` | NV_PMC_INTR_EN_0 | ISR gate (reads ≠0 @`0x23B2A6`), ISR writes 0 (`0x23B389`), DPC restores from B+0xB4 (`0x23BD2A`) |
| `0x003240/44` | NV_PFIFO_CACHE1_DMA_PUT / GET | consumption check `sub_0022FE30` |
| `0x100410` | NV_PFB_WBC (`FLUSH`=bit16) | kickoff RMW (`sub_00234A10 @0x00234A37`), spin `@0x00234A50`; same in `0x234AC0` and `0x2348D0` |
| `0x400100` | NV_PGRAPH_INTR | handler reads/akes: bit 12 CONTEXT_SWITCH (W1C `0x1000`), bits 20 ERROR / 0 NOTIFY gate dispatch; handler writes back re-read value (`0x23BA81`) |
| `0x400108` | NV_PGRAPH_NSOURCE | NOTIFICATION (bit 0 = 1), bit 6 suppresses dispatch |
| `0x400144/148` | NV_PGRAPH_CTX_CONTROL / CTX_USER | context switching (bit-12 branch → `0x23D455`); subchannel in bits 24.. (`0x400148`) |
| `0x400700` | (unnamed; D3D's "PGRAPH busy") | spin target in `0x23BA63`, `0x23C17F`, `0x22FE30` |
| `0x400704/708` | NV_PGRAPH_TRAPPED_ADDR / DATA_LOW | method (mask `0x1FFC`), data; D3D also reads CHID bits 20..24 in the context-switch branch |
| `0x40071C` | NV_PGRAPH_INCREMENT | `|= 2` (READ_3D) when a flip completes (`0x23B44B`) |
| `0x400720` | NV_PGRAPH_FIFO (ACCESS bit0) | handler sets 0 at entry, 1 at exit (`0x23BA28`, `0x23BAB7`); `0x23D455` saves/clears/restores |
| `0x400750/754` | NV_PGRAPH_RDI_INDEX / RDI_DATA | indirect register pairs in opcodes 8 (`0x23B966`) and `0x23D455` |
| `0x400780/784/788` | NV_PGRAPH_CHANNEL_CTX_TABLE/POINTER/TRIGGER | context save/restore in `0x23D455` |
| `0x400B10` | latch of subch-5 method 0x0310 | compared with `*[dev+0x30]` low 5 bits (`sub_00234850 @0x00234870`) |
| `0x600100` | NV_PCRTC_INTR_0 | vblank bit 0, W1C by writing 1 (`0x23B540`) |
| `0x600800` | NV_PCRTC 0x800 (xemu: PCRTC_START) | D3D writes an adjusted time here (`0x239AF4`) — role not identified |
| `0x6013C8/9`, `0x6013D4` | gamma palette port / saved byte | `0x239B76`, `0x23B490` |
| port `0x80C0` bit5 | vblank retrace | read by ISR/DPC (`0x23B50D in al,dx`, `0x23B30C`) |

## 3. The protocol, step by step

### 3.1 Kickoff (`sub_00234A10`, `sub_00234AC0`)

`sub_00234A10(D)`, new write value `new = D+0` (or `D+0x76C` if D+8 bit 2 set):

1. `mov edx,[D]; test ah,0x20 → jne 0x234A86`. The branch tests D+8 bit 13
   against `sub_00234A10 @0x00234A24`. That bit is only ever set at the end of
   this function, behind `[0x0024AC30] != 0` `@0x00234A6B–0x00234A7D`, and
   `0x0024AC30` lies in the zero-filled section tail and is never written: the
   branch is **dormant** in SSX 3 (it points `D+0x1C10` at the static block
   `0x24ABE0`, sets its PUT/GET to `new & 0xFFFFFFF`, sets the fence word to
   `[D+0x2C]-2` and copies `[0x2468]` to `[0x1DD4]`).
2. Normal path (`@0x00234A29–0x00234A5A`, same in `sub_00234AC0` and
   `sub_002348D0`):
   - `eax = [[0x24B0D8]+0x1C18]` = MMIO base;
   - `sfence`;
   - `ecx = [eax+0x100410]; ecx |= 0x10000; [eax+0x100410] = ecx`
     (NV_PFB_WBC, NV_PFB_WBC_FLUSH);
   - spin `test [eax+0x100410], 0x10000; jne` until the bit reads zero.
     Hardware clears the bit when the PFB write-buffer flush completes.
3. `[ [D+0x1C10] + 0x40 ] = new & 0x0FFFFFFF` — NV_USER DMA PUT
   (`0xFD800040`), `@0x00234A5C–0x00234A68`.
4. `if ([0x0024AC30] != 0) { do 0x22FE30 until 0; D+8 |= 0x2000; }`
   (`@0x00234A6B–0x00234A7D`). `[0x0024AC30]` is 0 here, so SSX 3 does **not**
   wait and does **not** set bit 0x2000. The wait predicate (`0x22FE30`):
   `PFIFO CACHE1_DMA_PUT == CACHE1_DMA_GET` and `PGRAPH 0x400700 == 0`. The
   only unconditional users of that wait are device init (`0x23A840 @0x23AC30`)
   and teardown (`0x23AD10 @0x23AD50`) and `sub_00234AC0`.

`sub_00234AC0(D)` is the same kick with the wait always executed; the D3D8
band callback `0x230BE0` (registered at `D+0x2478` area, `@0x23A840 @0x23ACDB`)
reaches it for request `0x87000001` (`@0x230CFC`).

### 3.2 Fence block (`sub_00234B30(D, flags)`) and records

Before writing, `if (D+0 >= D+4) call 0x234E90` (MakeSpace → `0x234D50`).
`seq = [D+0x2C]`; block at `b = [D+0]` (4-byte aligned pushbuffer VA):

| Word | Value | Meaning |
|---|---|---|
| `b+0x00` | `0x0004A310` | subch 5, method 0x0310, count 1 (increasing) |
| `b+0x04` | `(b << 5) \| (seq & 0x1F)` | latched into NV_PGRAPH 0x400B10; **fence bits are the low 5 bits** |
| `b+0x08` | `0x00041D70` | NV097_BACK_END_WRITE_SEMAPHORE_RELEASE, count 1 |
| `b+0x0C` | `seq` | the fence value |
| `b+0x10` | `0x00041D90` | NV097_SET_COLOR_CLEAR_VALUE(0) — slot A |
| `b+0x14` | `0` | |
| `b+0x18` | `0x00041D90` | NV097_SET_COLOR_CLEAR_VALUE(0) — slot B |
| `b+0x1C` | `0` | |

Then `[D] = b + 0x20`; hash `[D+0x60 + ((seq>>1)&0x3F)*8] = {seq, b}`; if
`flags & 1` append `{seq, b}` to the ring at `[D+0x44]` (index `[D+0x34]`,
mask `[D+0x38]`); `[D+0x3C] = 0`; `[D+0x2C] = seq + 2`; if `!(flags & 2)` call
`sub_00234A10(D)` (kickoff). Returns `seq`.

Record lookup `sub_00234750(seq)`: when `[D+0x2C] - seq <= 0x80` walks the
64-entry hash at `D+0x60` (probe to `(write idx)>>1 & 63`), else the ring at
`D+0x44` from `D+0x34`; returns the pointer to the 8-byte `{seq, b}` record.

Ring wrap `sub_00234D50`: when the request would cross `D+0x28`, it writes a
JUMP at `[D]` (`[D] = (ring_base & 0xFFFFFFF) + 1`, `@0x00234DC2–0x00234DCE`),
stores the lap size in `D+0x40`, rolls `[D]` to the ring base, and calls
`BlockOnTime(prev, 8)` plus `sub_00234B30(D, 3)` (no kickoff) — the kick follows
from the caller.

### 3.3 BlockOnTime (`sub_00234BE0(time, flags)`)

Entry (`@0x00234BE0–0x00234BFE`): `cur = *[D+0x30]`; `wr = [D+0x2C]`;
`ahead = wr - cur`; `if ((unsigned)(wr - time) >= ahead) return;`
(i.e. return immediately when `time <= cur`, unsigned).

1. `if (time == wr) call 0x234B30(D, 0)` — emit + kick a fence block for `wr`
   (`@0x00234C04–0x00234C0A`).
2. `rec = sub_00234750(time)`; if 0 return (`@0x00234C10–0x00234C1B`).
3. `progress = sub_00234850(D, 0)`; `p = lap(progress)`, `blk = lap(rec->block)`
   (lap = add `D+0x40` when ≤ `[D]`); `dist = blk - p`
   (`@0x00234C24–0x00234C49`). `sub_00234850(D,0)` returns
   `0x80000000 | USER_DMA_GET` when that lies in `[D+0x24, D+0x28)`, else
   fence-derived progress: `[D]` if `cur+2 == wr`, else `record(cur+2)->block`
   (or `[D]+4`).
4. If `dist < 0` or `dist < 0x2400` → **near**.
5. *(callback: if `[D+0x19EC]` set, `[D+0x19F0]=time`, call cb(flags).)*
6. Re-measure `dist2 = sub_00234420(D, rec, sub_00234850(D,0))`; if
   `dist2 < 0x2000` → **near** (`@0x00234C6B–0x00234C82`).
7. **Far path** (`@0x00234C84–0x00234D21`):
   - `b = rec->block`; `[D+0x1DC0] = 0` — this is the **SignalState dword of the
     BlockOnTime KEVENT** (event base `D+0x1DBC` = B+0x1A4; the KEVENT header is
     at B+0x1A4, SignalState at B+0x1A8). D3D resets the event by hand.
   - if `!(flags & 8)`: `[b+0x10] = 0x00040110`, `[b+0x14] = 0`
     (NV097_WAIT_FOR_IDLE, count 1, data 0);
   - `[b+0x18] = 0x00040100`, `[b+0x1C] = 5` (NV097_NO_OPERATION, count 1,
     data 5 = software method opcode 5, arg 0);
   - `sub_002348D0()`: `NV_PFB_WBC |= 0x10000`, spin until clear — **a flush
     only: no DMA_PUT write** (the block was already submitted by the kick in
     step 1 or earlier);
   - `sub_00234850(D, 1)`: spin until `(PGRAPH 0x400B10 ^ *[D+0x30]) & 0x1F == 0`
     (`@0x00234870`) — the `0x0310` latch of a consumed kick matches the fence;
   - `dist3 = sub_00234420(D, rec, progress)`; if `dist3 < 0x2000` → undo
     (`[b+0x10]=0x40100,[b+0x14]=0,[b+0x18]=0x40100,[b+0x1C]=0`, flush again,
     `time = rec->seq`) → **near**;
   - else far wait: `do eax = KeWaitForSingleObject(D+0x1DBC, WaitReason 6,
     WaitMode 1, Alertable 0, Timeout NULL) while (eax != 0); return`
     (`@0x00234D21–0x00234D43`). It returns after **one** successful wait and
     does not re-check the fence.
8. **Near path** (`@0x00234CE5–0x00234D1E`): callback (if any) with
   `flags | 0x80000000`, `[D+0x19F0]=time`; then spin
   `do { cur = *[D+0x30]; if ((wr - time) < (wr - cur)) goto loop } while` —
   return once `cur >= time` (unsigned).

Return condition summary: near = fence has reached `time`; far = one signal of
the event at `D+0x1DBC`, delivered by the software-method opcode 5 handler.

**When is the wake lost?** Two classes:

- *Protocol race (design margin).* The patch is safe only while the executor's
  fetch pointer is behind `b+0x18`. Hardware's `DMA_GET` is the fetch pointer,
  and the guards (0x2400 bytes at entry, 0x2000 after the patch + flush + latch
  sync) leave room for the FIFO prefetch. An executor that republishes
  `DMA_GET` less often than it fetches (or whose GET reads out of the ring
  range so `sub_00234850` falls back to fence-derived progress) can look
  "≥0x2000 behind" while it already consumed slot B: the NOP then never traps
  and the far sleep has no timeout. With GET published before each header read
  (`nv2a_pb_run`, nv2a_pb_scan.c:597-604) the guard is conservative — if GET has
  reached `b+0x18`, `blk - GET <= 0` and D3D takes the near path. Also note
  `0x1D70` (fence = `seq`) precedes slot B in the block: the fence can pass
  `time` before the wake is due; the near-spin exits on the fence, the far wait
  does not look at it.
- *Delivery losses in the emulator (the ones actually logged).* `PGRAPH_INTR`
  is acked by write-back (`0x23BA81`); on plain RAM the bit stays set, the DPC
  re-dispatches forever (fixed today by the wrapper + 2 ms pulse). If the pulse
  clears the registers before the guest DPC ran, or the ISR declines because
  `PMC_INTR_EN_0` is not what D3D expects, or a second software method
  overwrites the toolkit's single pending slot, the trap has happened but the
  `KeSetEvent` never runs and the far wait sleeps past its fence (the logged
  `[BLOCK-RESCUE] … fence 0x1ED3 … time 0x1ECF`, `swm pending 2` / `pending 0`).

### 3.4 Software-method trap and D3D's ISR/DPC

Hardware/xemu behaviour for `NV097_NO_OPERATION(data != 0)`
(`xemu pgraph.c DEF_METHOD(NV097, NO_OPERATION)`): TRAPPED_ADDR = CHID |
(subch<<16) | method, TRAPPED_DATA_LOW = data, NSOURCE = NOTIFICATION (1),
`PGRAPH_INTR |= ERROR` (bit 20, `0x00100000`), FIFO stalls until the interrupt
is acknowledged. The toolkit's `kernel_swm_tick` writes exactly these
(`kernel_bridge.c:3060-3064`): TRAPPED_ADDR `(subch&7)<<16 | method&0x1FFC`,
DATA, NSOURCE=1, PGRAPH_INTR|=0x100000, PMC_INTR_0|=0x1000.

What D3D reads and expects (all static):

- **ISR** `0x23B290`: needs `B+0xA0 != 0` and `PMC_INTR_EN_0 (0xFD000140) != 0`
  (`@0x23B295–0x23B2AE`); optional vblank pre-work when
  `PMC_INTR_0 & (1<<24)` (`@0x23B2FC–0x23B32A`); then `PMC_INTR_EN_0 = 0`
  (`@0x23B389`) and `KeInsertQueueDpc(B+0x84)`, returns 1. Nothing in the ISR
  inspects PGRAPH registers.
- **DPC** `0x23BC60`: re-reads `PMC_INTR_0` each pass
  (`@0x23BC70`). Bit 12 (`0x1000`, PGRAPH) → `0x23BA20`; bit 20 → `0x23B5A0`;
  bit 24 (PCRTC) → `0x23B490` (or a W1C loop if B+0x820/824 ≠0); bit 8 →
  `0x23BAD0`; bit 16 → check `[mmio+0x8100]&1`. Loops while the OR of handler
  return values (`ebp`) is non-zero (`@0x23BD16–0x23BD18`); at the end
  `[B+0xA4]=0`, `PMC_INTR_EN_0 = [B+0xB4]` (`@0x23BD1E–0x23BD2A`).
- **PGRAPH handler** `0x23BA20(B)`: `PGRAPH_FIFO (0x720) = 0` on entry and `= 1`
  on exit; reads `PGRAPH_INTR`, `TRAPPED_ADDR & 0x1FFC` → method, `NSOURCE`.
  - If `PGRAPH_INTR` bit 12 (`CONTEXT_SWITCH`): writes `0x1000` to clear it
    (W1C), computes `chid = (TRAPPED_ADDR >> 20) & 0x1F` *(the code masks
    TRAPPED_ADDR with 0x1FFC first, so the shift always yields 0 — compare
    `@0x0023BA44` and `@0x0023BA4F`)*, spins `[0x400700] == 0` (`@0x23BA63`),
    calls `0x23D455(chid)` (context save/restore through
    `PGRAPH_CTX_CONTROL/USER`, `CHANNEL_CTX_POINTER/TRIGGER`, `RDI`).
  - Then `if (NSOURCE != 0)` writes the re-read `PGRAPH_INTR` back
    (`@0x23BA81` — a W1C acknowledge), and if `PGRAPH_INTR & 0x100001`
    (ERROR bit 20 or NOTIFY bit 0), `NSOURCE & 0x40 == 0`:
    - method == 0x100 → `0x23B7B0(data = TRAPPED_DATA)` (`@0x23BA9B–0x23BAA6`),
    - otherwise → `0x23B760` (DbgBreak / log).
  - Returns the re-read `PGRAPH_INTR` value — the DPC's loop variable. This
    means the W1C ack must actually clear: on ram-backed registers the returned
    value stays `0x100000` and the DPC never exits (why the toolkit wraps
    `sub_0023BA20` and pulses the trap, ssx3_overrides.c:2833-2846).
- **Software method opcodes** (`0x23B7B0`, jump table `0x23B9E4`,
  `opcode = data & 0x1F`, `arg = data >> 5`):
  1 = flip scheduling (§3.5); 5 = `KeSetEvent(B+0x1A4, 1, 0)` (BlockOnTime
  event, `@0x23B933–0x23B949`); 6/7 = `call [mmio+0x401A88]( [mmio+0x40186C] )`;
  8 = write `PGRAPH RDI_INDEX/DATA (0x750/0x754)` with `0x00E00050`/arg then
  `0x00DF0008`/arg (`@0x23B966`); 9 = `[mmio+0x401A88] += 0x4000186C`-style
  store (`@0x23B98E`); 11-14 = stack-flip/id pairs (restore); 2,3,4,10 =
  DbgBreak.

### 3.5 Flips

**Emission** (`sub_0022CE40` from Present `0x22D180`; `sub_0022D030` the
special case): the present block is

```
[ 0x00040110, 0 ]          ; NV097_WAIT_FOR_IDLE(0)   (only when [0x24B03C] != 0x80000000)
[ 0x00040100, (v << 5) | 1 ] ; NV097_NO_OPERATION: opcode 1 (flip), arg v
[ 0x0004012C, 0 ]          ; NV097_FLIP_INCREMENT_WRITE
[ 0x00040100, 0 ]          ; NV097_NO_OPERATION(0)
[ 0x00040130, 0 ]          ; NV097_FLIP_STALL
```

`v = [swapchain+4] | flags([0x24B03C])` where `[0x24B03C]` is derived from the
display mode in `sub_002384F0` as 1, 2, 4, or `0x80000000|1/2/4`
(bit0→|1, bit1→|2, bit2→|3, negative→|8; `sub_0022CE40 @0x0022CEFA–0x0022CF51`).
Order matters: the trapped NOP stalls the FIFO *before* FLIP_INCREMENT_WRITE
and FLIP_STALL; hardware resumes the stream only after D3D acked the trap.

**Handler** (`0x23B7B0` case 1, `@0x23B7D8–0x23B8E8`): `arg = data>>5`;
`off = arg & 7`, `flags3 = arg & 8`, `iv = arg & ~7`; `target = [B+0x1C8] + off`;
if `target <= [B+0x1C0]` (vblank count) it is clamped to `count + (flags3 ? 0 : 1)`;
`[B+0x1C4] = target + off`, `[B+0x1C8] = target`;
if `[B+0x1D4]` (vblank interval in `rdtsc` ticks, measured by `0x23B490`) ≠0 it
computes a deadline `[B+0x1D8] + interval*(target-count) - now` for the
callback; enqueues `{target, iv}` in a 2-slot queue (`[B+0x174+12i] = 1`,
`[B+0x178+12i] = {target, iv}`, `[B+0x1CC]++`), calls `0x23B3B0`, then the
optional callback `[B+0x18C]`.

**When the flip happens**: at the vblank whose count equals the slot's target.
The vblank DPC `0x23B490` increments `[B+0x1C0]` per vblank and calls
`0x23B3B0`; when the count reaches a slot's target, `0x23B3B0` clears the slot,
calls `0x239AF4` (writes `0xFD600800`), uploads the gamma ramp if pending
(`0x239B76`), sets **`NV_PGRAPH_INCREMENT (0x40071C) |= 2` (READ_3D)** — the
signal that releases the GPU's FLIP_STALL — and advances the queue index.

**Next frame**: the GPU is released from FLIP_STALL, the present fence block
(`0x22D140`, `sub_00234B30` flags 0, then `BlockOnTime` on the previous frame's
fence, `0x22D180 @0x22D1F8–0x22D226`) completes, frame counter `[D+0x2468]++`.

### 3.6 Vblank interrupt

Raised by hardware as `PCRTC_INTR_0` bit 0 + `PMC_INTR_0` bit 24. D3D's vblank
DPC `0x23B490(B)`: `rdtsc` delta into `[B+0x1D4]`; `[B+0x1C0]++`; reads port
`0x80C0` bit 5 (vblank state) into `[B+0x1D0]`; tracks `[B+0x1C0]` against
`[B+0x1C4]`; then the ack loop
`mov [0xFD600100], 1; test [0xFD000100], 0x01000000; jne` (`@0x23B540–0x23B54C`)
— i.e. writing 1 to `PCRTC_INTR_0` (W1C vblank) must clear `PMC_INTR_0` bit 24;
then `KeSetEvent(B+0x194, 1, 0)` (`@0x23B558`, `[0x281c94]` = KeSetEvent),
optional callback `[B+0x190]`, restores byte `[mmio+0x6013D4]`.

## 4. Heuristic audit

| Toolkit mechanism | What the code says | Verdict |
|---|---|---|
| **Idle wake** — NO_OPERATION(5) posted when the executor is at PUT for 30 ms (`xbox_memory_layout.c:1842-1861`, `xbox_Nv2aIdleWake` `kernel_bridge.c:3029-3046`) | Not part of the protocol. The only producer of the wake is PGRAPH trapping an executed `NO_OPERATION(5)`; D3D resets the event (`@0x00234C8C`) before patching and relies on the distance guards (`@0x00234C49`, `@0x00234CC3`). When the executor is idle at PUT, either the NOP already executed (its trap is on the way) or it is at/behind GET, where `blk - GET <= 0` makes BlockOnTime take the near path (fence spin), never the sleep. | Remove (debug switch only). It can only fire because trap delivery is unreliable (next rows), and it injects a wake that hardware never produces; it also shares the single `g_nv2a_swm_pending` slot with real traps. |
| **[BLOCK-RESCUE]** — host `KeSetEvent(dev+0x1DBC)` when a wait is ≥2 ms old and `cur - t >= cur - fence` (`ssx3_overrides.c:2641-2770`) | Matches D3D's own done-condition for the *near* spin (`@0x00234BF8`, `@0x00234D10–0x00234D18`); the far path deliberately returns after one signal without re-checking (`@0x00234D21–0x00234D43`). Because `0x1D70` precedes slot B, the fence can be reached while the NOP's trap is still pending. | Keep only as a diagnostic (`[BLOCK-STUCK]`); default off once traps are exact. It is a correct liveness condition but it hides lost wakes and adds up to 2 ms latency (with the idle wake it was 30 ms). |
| **SWM 2 ms pulse + `sub_0023BA20` wrapper** (`kernel_bridge.c:2933-2952`, `ssx3_overrides.c:2838-2846`) | Compensates for ram-backed `PGRAPH_INTR`: D3D's handler acks by writing the re-read value back (`@0x23BA81`) and the DPC loops while `0x23BA20` returns non-zero (`@0x23BD16`). On hardware those registers are write-1-to-clear (xemu: `PGRAPH_INTR |= ERROR`; TRAPPED_ADDR/DATA/NSOURCE; `waiting_for_nop` stalls the FIFO). | Model W1C for `PGRAPH_INTR (0x400100)`, `PMC_INTR_0 (0x000100)`, `PCRTC_INTR_0 (0x600100)`, the PMC aggregation (PGRAPH_INTR having no raised bits clears PMC_INTR_0 bit 12; a PCRTC_INTR_0 write of bit 0 clears PMC bit 24), keep `PMC_INTR_EN_0` (0x140) and `TRAPPED_ADDR/DATA/NSOURCE` as registers the guest reads/writes. Stall the executor at the NOP until `PGRAPH_INTR.ERROR` is acked, run ISR+DPC synchronously (as now), and delete the pulse and the wrapper. `xbox_Nv2aSoftwareMethod`'s 500 ms bound then only fires if the guest is broken. |
| **PFB flush ack** (`xbox_memory_layout.c:1521`, `1537-1578`, `1676-1735`) | Real handshake: `NV_PFB_WBC (0xFD100410)` bit 16 is set by an RMW and self-clears (`@0x00234A37–0x00234A5A`, also `0x2348D0`). Clearing it asynchronously is the hardware behaviour. | Keep only the `0x100410` bit. The same function also blanket-clears `PGRAPH_INTR/PFIFO_INTR/PBUS_INTR` and the PMC/PCRTC bits (`NV2A_ACK` table `xbox_memory_layout.c:518-541`); with W1C those must clear on guest writes only — this is what races the vblank DPC's read of `PMC_INTR_0` (see the file's own comment at `xbox_memory_layout.c:1549-1557`). |
| **Vblank tick + `sub_0023B490` wrapper** (`ssx3_overrides.c:2855-2874`, `kernel_bridge.c` vblank ack thread) | Real chain: `PCRTC_INTR_0` bit 0 + `PMC_INTR_0` bit 24 → vector-3 ISR `0x23B290` → DPC `0x23BC60` → `0x23B490`. The wrapper pre-clears `PMC_INTR_0` bit 24 only because the ack `mov [0xFD600100],1` does not clear it in RAM (`@0x23B540`). | With W1C + PMC aggregation the spin ends at once and the wrapper is unnecessary. The port `0x80C0` bit-5 read (`@0x23B50D`, `@0x23B30C`) should reflect the same vblank phase. |
| **GET pointer** (`nv2a_pb_run` publishes `USER_DMA_GET` before each header, `nv2a_pb_scan.c:597-604`; loop also writes `*get = get_va & 0x0FFFFFFF` at `xbox_memory_layout.c:1840`) | `sub_00234850` reads `[[D+0x1C10]+0x44]` and assumes a fetch-pointer meaning (bounds + 0x2400/0x2000 guards). | Keep exactly this ordering (publish at or before the read of the header word; never after). Method data words are consumed with GET still at their header — conservative, fine. Also mirror `PFIFO CACHE1_DMA_PUT/GET (0x3240/0x3244)` and keep `PGRAPH 0x400700 == 0` for `sub_0022FE30` (currently both read 0 → equal → passes). |
| **0x0310 latch** (`nv2a_pb_exec.c:5212-5228`) | For this build the data is `(block_addr << 5) \| (seq & 0x1F)` (`sub_00234B30 @0x00234B47–0x00234B51`) and D3D compares the **low 5 bits** (`sub_00234850 @0x0023487A`). The toolkit's mirrored-fence remap `(param & ~0x7C) \| ((sem & 0x1F) << 2)` puts them in bits 2-6 (a different build's layout) and would never match SSX 3's test. Harmless today: SSX 3 does not set `RECOMP_PB_WALK=dma`, and `xbox_Nv2aSemaphoreRelease` writes `0x400B10 = fence = value` (`xbox_memory_layout.c:1410-1416`), so both always agree. | If the latch is ever modelled from `0x0310`, use bits 0-4 for SSX 3. Note the hardware order (latch before the 0x1D70 release) can satisfy the sync earlier than the toolkit does; slightly conservative, no hang. |
| **flip handling** (`nv2a_pb_exec.c:5446-5558`; `xbox_FlipHoldSwap` for NO_OPERATION, `nv2a_flip_hold.h`) | Toolkit's D3D flip path has the right parameter shape (opcode = param & 0x1F, interval bits above) but the presenter's own pacing is separate from D3D's: D3D's release signal at the target vblank is `NV_PGRAPH_INCREMENT |= 2` (`0x40071C`), written by its vblank DPC, and FLIP_STALL stalls the FIFO until then. The toolkit completes FLIP_STALL immediately and optionally paces on its vblank count. | Exact model: release a FLIP_STALL only when a guest write sets `PGRAPH_INCREMENT` bit 1 (or at once if the vblank DPC queue is empty). Optional — the current flip-hold is off by default, and Present also fences itself through `BlockOnTime`. |

## 5. Open questions / what to instrument next

1. **`PGRAPH 0x400700`** — unnamed in xemu's register list; D3D treats non-zero
   as "busy" (`0x23BA63`, `0x23C17F`, `0x22FE30`). It reads 0 in emulation and
   nothing writes it, so the spins pass; confirm on xemu what hardware presents
   there if a title ever blocks on it.
2. **`0xFD600800` write in `0x239AF4`** — xemu names PCRTC+0x800
   `NV_PCRTC_START`, but D3D writes a *time* there (`arg − vblank_interval/2`
   etc.). Probably a different Xbox PCRTC register at that offset; not on the
   hand-off path. Check against xemu if flips are ever modelled faithfully.
3. **If the exact model stalls the FIFO at a NOP, the desk-check prediction**
   (inferred, needs a run once builds are allowed): with W1C registers and no
   pulse, D3D's DPC should exit by its own ack (one pass), `KeSetEvent` run
   once per trap, and `[BLOCK-RESCUE]`/idle-wake logs to disappear. Instrument:
   `RECOMP_SWM_STATS`, a counter of "trap raised but never acked" (should be
   0), and `[BLOCK]` repeats.
4. **`sub_0022D030` (the second flip emitter)** — taken when the swap-chain
   state has a GPU→GPU/driver copy path (`[D+0x1A00]` etc.);
   `0x40210` (method 0x210) is written after the flip block. Not needed for the
   hand-off; read `sub_0022D270`/`sub_0022DA70` if the swap model is extended.
5. **Band callback `0x230BE0`** — request codes 0x87..0x8b and its caller (the
   pointer at `fs:[0x20]+0x250` is filled by D3D). Only 0x87000001 (→
   `sub_00234AC0`, a kick + full consumption wait) touches the pushbuffer.

## 6. Ruled out

- **`D+8` bit 13 (0x2000) and the `0x234A86` short kick path**: reachable only
  when `[0x0024AC30] != 0`; that word is in the zero-filled tail of the D3D
  section and never written by D3D → not part of SSX 3's steady state. (The
  0x285218 I first read there was file data past the section's raw size, not
  mapped.)
- **The kickoff waits for consumption**: no — `[0x0024AC30]` is 0, so the
  `0x22FE30` loop is skipped for every steady-state kick. The PFB flush spin is
  the only wait in `sub_00234A10`. (`sub_00234AC0` and init/teardown do wait.)
- **BlockOnTime patches into a freshly-written block always**: no — if
  `time != [D+0x2C]` no block is emitted; it patches the block of the record
  `sub_00234750(time)` found, and the flush in the far path does not write
  `DMA_PUT`.
- **`PGRAPH_INTR` bit 12 (`CONTEXT_SWITCH`) is the software-method trap**: no —
  xemu raises ERROR (bit 20) for `NO_OPERATION` and CONTEXT_SWITCH only for a
  channel switch; D3D's bit-12 branch calls `0x23D455` (context save/restore),
  the method dispatch is the `0x100001` test with `NSOURCE`. The toolkit's
  choice of bit 20 is the correct one for the method trap.
- **The `0x0310` latch fence bits in bits 2-6 for this title**: no — SSX 3's
  kicker and its compare both use bits 0-4 (see §4); the `<< 2` in the toolkit
  is a different D3D build.
- **The NOP patch changes both slots on fallback back to their original
  methods**: no — the undo writes `NO_OPERATION(0)` into both
  (`@0x00234CCA–0x00234CDA`), not `0x41D90`.
