# Android diagnostics

Files the port writes beside the game data, in
`/sdcard/Android/data/com.douglashalse.ssx3/files/ssx3`:

| file | what it holds |
| --- | --- |
| `boot.trace` | one line per boot step (`step1: load XBE` … `step7: entry`); the last line says where a boot stopped |
| `layout.trace` | guest-window mapping, one line per step |
| `layout.log` | the windows after init: guest address, host address, permissions, range |
| `signals.log` | one line per entry into the crash handler: signal, `si_code`, `si_addr`, `pc`, guest `esp` |
| `crash.txt` | the report the handler writes: signal, registers, fault address, the maps line of `pc` and of the fault, backtrace |
| `vkr_pipe_<vendor>_<device>_<driver>_v1.bin` | the driver's pipeline cache for this device and driver. Safe to delete; it rebuilds over the first few minutes |
| `vkr_pipe_keys_<vendor>_<device>_<driver>_v1.bin` | the pipeline keys seen so far; with a warm driver cache they are built in the background at startup (`[VKR] preload:` lines). Safe to delete with the cache |

`signals.log` exists because the report is written once and the signal is
re-raised: by then the thread can be anywhere, so the report can describe the
second entry while the first was the fault. Read `signals.log` first. It is
capped at 2000 entries per run, whatever the `si_code`: an unclaimed crash
still gets its full report in `crash.txt` and the tombstone.

The log pump drops the last lines of a dying process, so a run that dies leaves
the trace files above as the only record. `logcat -s SSX3` has everything the
live process logged.

## Knobs without a rebuild

Write `KEY=VALUE` lines into `files/ssx3/env.cfg`. It is read after
`recomp.cfg` (which the settings screen rewrites) and before the port starts:

    adb push env.cfg /sdcard/Android/data/com.douglashalse.ssx3/files/ssx3/env.cfg

The same directory is writable from `adb shell` on the S24, so knobs can be
changed and the run repeated without touching the APK. The port logs
`[ANDROID] N setting(s) from <path>` for every file it reads; a knob that has
no effect is usually a file that was not read. `/sdcard/Download` is **not** a
reliable channel: the port reads `ssx3-env.cfg` there too, but a stale copy is
easy to leave behind and it silently wins.

Two knobs this build adds:

    RECOMP_VK_WAIT_MS=8000     # a fence may stay unsignalled this long before the run stops and says why
    RECOMP_TUNE=1              # pin the game thread to the fastest CPU cluster (the nicer priority is tried either way)
