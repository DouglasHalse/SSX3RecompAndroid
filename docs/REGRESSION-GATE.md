# Regression gates: what can be tested here, and what "no worse than the last release" means

Written after issue #44, where 0.2.4 rendered every frame twice (a merge kept
both publishes, `40f1784`) and a tester's race went from 60 to under 40 FPS.
The classes we have hit:

| where it came from | what it looked like |
| --- | --- |
| a merge resolution | a call kept from both parents (the double publish), the Android device queue dropped (`3f6be09`) |
| persisted state | one crash wrote `gpu.cfg` and every later start ran the software rasteriser (fixed in 0.2.4 by making the record build-stamped) |
| an unbounded file | `signals.log` growing to gigabytes (fixed in 0.2.5) |
| audio | queue drift, underruns, crackle |

None of these was caught by anything the project runs; each was reported by a
player. This note is the inventory of what could catch them, ordered by what it
buys per hour.

## The constraint that shapes everything

The APK cannot be built in CI: `src/recomp/gen` (77 files lifted from the
owner's disc rip) is not in git, the data is 2.3 GB, and the build needs the
NDK and the 16 KB-page SDL. The build gate is therefore a **local script** run
on this PC. CI can still carry the parts that need neither the rip nor a phone:
static checks and unit tests.

Device behaviour (GPU family, pipeline compiles, AAudio) needs real phones, so
"at least as good as the previous release" is measured as an **A/B of the two
APKs on the same phone, back to back** — not against a stored number that rots
and cannot see a driver change.

## What already exists

| instrument | covers | runs | state |
| --- | --- | --- | --- |
| `tests/` host unit tests + CTest (`gpu_profile_test`, `mods_list_test`, `hdtex_dump_test`, `tests/xiso`) | pure modules: the GPU table and `gpu.cfg` record, mod lists, texture-dump filters, the XISO reader | build host (`if(UNIX AND NOT ANDROID)` — so not on the Windows build) | not run by `release.sh` |
| `vkr_selftest` | the Vulkan device, pipeline creation, frame pixels | Android target, on a phone | does not compile: `gpu_profile.c` includes `build_info.h`, which nobody puts on that target's include path |
| `third_party/xboxrecomp/tests/` | ~90 standalone CMake projects: kernel, NV2A (combiners, vsh, pushbuffer walk, raster batch), APU, MMIO, guest CPU, present cadence, vblank grid/fifo, XISO, input | anywhere; the toolkit's README reports **988 passed / 1 skipped** on its own CI | not built by the game; `scripts/gate_toolkit_tests.sh` (added here) runs the Windows leg: 57 pass of 88, the rest a known-fail baseline (item 4) |
| `LogReport.java` | the pasteable report: build, device, renderer, audio, settings, last run, system log, traces | in-app | manual (the tester pastes it) |
| on-device files | `boot.trace`, `layout.log`, `signals.log`, `crash.txt`, `vkr_report.txt`, `stderr.log`, pipeline cache | every run | pulled by hand |
| `RECOMP_AUTONAV=race` | boot → menus → race, hands-free by game screen id (~27 s) | every platform | used by the tester scripts, not by a gate |
| save fixtures (`RECOMP_SAVE_DIR`) | comparable runs (fixed unlocks/rider) | every platform | exists, unused by scripts |
| `scripts/perf_bench.sh` | FPS mean/p10, GPU ms, battery per settings | phone, by adb | **stale**: starts `org.libsdl.app.SDLActivity` (the activity is now `.GameActivity`), sets `RECOMP_FPS_LOG`, which nothing reads (`[FPS]` is gated on `RECOMP_FPS_STATS`), and parses the wrong field |
| `scripts/perf_probe.sh`, `profile_guest.sh` | thermal/CPU/GPU sampling; in-app PC sampler (`RECOMP_PROFILE`) | phone | fine |
| `[FPS]` counters | updates / game frames / presented | `RECOMP_FPS_STATS=1` | **Windows only**: `xbox_FramebufferCounters` has no SDL-presenter implementation, so on Android only "updates" is real |
| pre-release lane | an APK a reporter can install, with its own version code | `docs/RELEASING.md` | exists, manual |

## The list

### Tier 0 — instruments that must work before anything can be gated (½ day)

1. **Repair `perf_bench.sh`**: `.GameActivity`, `RECOMP_FPS_STATS=1`, parse
   `presented N` from the `[FPS]` line, require `SERIAL`, and refuse to run when
   the device on adb is not the one the baseline names.
2. **`xbox_FramebufferCounters` for the SDL presenter** (`s_flips`,
   `shown_new`, loops): without it the log's presented/frame counters are zero
   on Android and no rate gate can be read from a log. The in-app FPS overlay
   already shows these numbers; they should agree.
3. **Make `vkr_selftest` build** (`${CMAKE_BINARY_DIR}` on its include path,
   depending on `ssx3_build_info`) and run it on the phones as the first device
   check after install: device, dynamic rendering, a pipeline, a frame.
4. **`scripts/gate_toolkit_tests.sh`** (added): configures, builds and ctest-runs
   every project under `third_party/xboxrecomp/tests/` with MSVC, writes
   `build/gate/toolkit/results.tsv`, exits non-zero on any build failure or
   failing test. Exit code 77 from a test is SKIP, not failure (POSIX-only
   cases on Windows).

   Full run on this PC (88 projects with `apu_servo`, ~8 min): **57 pass,
   6 fail, 11 build-fail, 14 configure-fail**. What the non-passes are:

   - 14 configure-fail: the `*_posix` projects and the SDL input ones cannot
     configure on Windows (expected; they are the Linux leg's work);
   - 9 of the 11 build-fails are one root cause: a toolkit source pulls
     `platform/xbox_winnt.h` and the standalone project's CMakeLists do not put
     the toolkit's `src/` on the include path — that is a small fix in the
     toolkit's test projects and it would bring the NV2A renderer tests
     (`nv2a_vsh`, `nv2a_raster_batch`, `nv2a_pb_walk`, `nv2a_ffp_backend`,
     `nv2a_tex_filter`, `nv2a_rhw0_quad`, `nv2a_pb_constants`) — the ones worth
     gating — into the Windows leg;
   - the APU link failures (`apu_lifecycle`, `apu_monitor`) define XAudio2 stubs
     that collide with the real backend at link on Windows;
   - genuine drift: `apu_vp` references `s_ssl_advance`, which this toolkit
     revision does not declare.

   The Linux leg (the configuration the toolkit's 988 number comes from) is one
   container command away: gcc/cmake are in the `video2splat` image, that
   toolkit build additionally wants `libssl-dev`. Either way the gate's rule is
   the same: a baseline of known-fail per platform, and **any new failure
   blocks** — which is how `apu_vp`-shaped drift gets caught instead of shipped.

### Tier 1 — the release gate: A/B against the previous release (1–2 days)

5. **`scripts/gate_release.sh <version>`** — the check that answers the user's
   question. It downloads the previous release APK, then on one phone:
   install previous → run (fixed `recomp.cfg`, fixed save fixture, autonav to
   Snow Jam, 75 s sample) → collect; install candidate → same run → compare.
   Writes `build/gate/<tag>.json` with both runs and a verdict. Blocking
   thresholds (tune once two releases exist):
   - FPS mean ≥ previous − 2; p10 ≥ previous − 3; min ≥ previous − 10;
   - GPU average ≤ previous × 1.1 + 0.5 ms (`RECOMP_VKR_GPUPROF`);
   - `[AUDIO-HOST]` underruns ≤ previous, starves ≤ previous;
   - 5 cold boots reach the briefing (the class that left 0.2.2 on software);
   - forbidden sentinels absent, required sentinels present (item 6);
   - screenshot set at the anchors (item 7) ≥ 0.97 SSIM against the previous
     release's set.
6. **Log sentinels** (`scripts/gate_sentinels.txt`, checked by both gate
   scripts): forbidden — `[ICALL] Failed to resolve`, `[ALLOC] FAILED`,
   `[BLOCK-STUCK]`, `software rasteriser kept`, `[VKR] no pipeline`,
   `VK_ERROR`/`device lost`, `shared presentation stopped answering`,
   `Failed to create`, `[PB] unhandled`, any `signals.log` entry, a
   `crash.txt`, `underruns`/`starves` above the previous run's, and a
   `[VKR] pipeline:` slower than 200 ms. Required — `[VKR] device:` (the GPU
   path was taken), `[PLAY] screen: title screen`, `at the briefing`,
   at least N `[FPS]` samples.
7. **Screenshot anchors**: capture with `adb exec-out screencap` at game-state
   anchors (title, main menu, character select, briefing, race +10 s and +30 s,
   keyed off `game_state.txt` and a delay). Compare perceptually against the
   previous release, keep the set beside the gate JSON, and attach it to the
   release so a later comparison does not depend on the phone that took it.
   This is the check that sees a visual regression the FPS number cannot
   (black wedge, missing shadows, wrong text, pink ground).
8. **Boot reliability**: N cold starts per build; record N/N. The Windows side
   already does this (`race_test.ps1`); the Android side has none.

### Tier 2 — catch merge and integration defects before a device run (1 day)

9. **`scripts/merge_audit.sh <merge>`**: for each merge since the previous
   release, print hunks that equal *neither* parent (a "keep both sides"
   resolution — exactly the shape of the double publish), flag a call repeated
   in the same function, and diff the exported symbols of `libmain.so`
   (previous release vs candidate) so a function a merge dropped shows up as a
   missing symbol instead of a tester report.
10. **A test or a sentinel with every fix** (state it in the PR template).
    Unit-testable classes we have already met: `gpu.cfg` table and retry
    (exists), gamma-copy against a reference, publish-once per frame, version
    code monotonicity, XISO, hdtex dump, mod lists, aspect/scissor math,
    combiner specialization words, save-dir override, autopilot steer sign.
    For the rest: a sentinel line or a screenshot anchor, chosen in the PR.
11. **CI for what needs neither the rip nor a phone**: build and run the host
    unit tests on `ubuntu-latest` (`gpu_profile_test`, `mods_list_test`,
    `hdtex_dump_test` are UNIX-gated, so they run there), the portable part of
    the toolkit suite, `merge_audit.sh` on every PR, a version-code check
    against the latest release, and a link check on the ledger. The workflow
    comment should say plainly that the APK and the device gate are local.

### Tier 3 — the ledger and the rules (½ day)

12. **Gate ledger** (`docs/android/BASELINES.md`): one row per release — tag,
    code, commit, toolkit, device(s), FPS mean/p10, GPU ms, underruns, boots,
    sentinel verdict, screenshot set id, toolkit-suite result — with the JSONs
    kept under `build/gate/<tag>/` and attached to the release. This is the
    "at least as good as the previous release" record, readable without
    running anything.
13. **Version codes**: the documented `yymmdd00` band no longer holds —
    0.2.4 = 26121700, 0.2.5 = 26121800 and 0.2.6 = 26121900 are all above
    today's date code, so tomorrow's `yymmdd00` would be refused by every
    installed device. Make `release.sh` compute `max(date00, previous released
    code + 100)` from the latest release instead of the clock, and record the
    code in the ledger.
14. **`docs/RELEASING.md` gains the gate**: no tag until `gate_release.sh`
    exits 0 and the ledger row exists. A regression against the previous
    release blocks the tag unless the ledger row records why it was accepted.

### Tier 4 — beyond frame rate (later)

15. **Determinism**: same save + autonav, compare the `[STATE]` timeline and
    the update/frame counts — catches a 30 Hz mode, a pacing change, a timer
    regression without needing a slow device to feel it.
16. **Long session**: 10 minutes of race with RSS and FPS sampled; assert the
    RSS slope and the FPS drift (the toolkit has had a long-session slowdown
    class).
17. **Audio**: thresholds on `[AUDIO-HOST]` (underruns, starves, gap max,
    queue depth) rather than eyeballing — this class has been fixed twice.
18. **Device matrix**: record which GPU class the gate covered — S24
    (Xclipse), OnePlus 5 (Adreno, software path) — and mark the rest
    unverified. The reporter's Adreno 830 is not on this desk; for that class
    the answer is the pre-release lane (hand over a build and the report he
    can already generate), not automation pretending otherwise.

## Mapping: the failures we had → the check that would have caught them

| failure | check |
| --- | --- |
| double publish (0.2.4, #44) | gate_release FPS/p10 vs 0.2.2; merge_audit (both-sides hunk); a publish-once unit test |
| device queue lost in the sync | merge_audit symbol/hunk diff; vkr_selftest on device; 5 cold boots |
| `gpu.cfg` stuck on software after one crash | required sentinel `[VKR] device:` + "reached the briefing" boots; `gpu_profile_test` already covers the record's rules |
| `signals.log` growth | a size check in the gate's collected files (and the cap's own test) |
| audio crackle/underruns | `[AUDIO-HOST]` thresholds |
| visual regressions (shadows, trails, text) | screenshot anchors + SSIM |

## First run order

1. Tier 0 (items 1–4).
2. Gate 0.2.6 against 0.2.5 on the S24 (and on the OnePlus for the software
   path) and write the first ledger row — 0.2.6 should read as a p10 win at
   1224p, which also validates the gate itself.
3. `merge_audit.sh` + CI static checks.
4. Backfill ledger rows for 0.2.2–0.2.5 from their release APKs (runnable
   today; they are all still downloadable).
