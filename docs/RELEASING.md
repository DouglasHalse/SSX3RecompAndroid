# Releasing, and getting a build into one person's hands

Three lanes. Nothing moves to a stricter lane without passing the one below it.

| Lane | Holds | Who sees it |
| --- | --- | --- |
| `main` | merged, reviewed code | everyone |
| branch (`test/audio-servo`) | the experiment, with a PR open | reviewers |
| pre-release (`test-audio-1`) | the APK built from that branch | the reporter, by link |

A test build is a GitHub **pre-release**: its own permanent APK URL, labelled
*Pre-release*, and `--latest` untouched so nobody's installer treats it as an
update. Not an Actions artifact — downloading one needs a GitHub login.

## Version codes

Android refuses an APK whose `versionCode` is below the installed one, and it
refuses it even after `pm uninstall -k`, because the kept data remembers its
code. `release.sh` picks the code as `max(today's yymmdd00, the highest code
any published release carries + 100)`: the clock is only a floor, so the codes
cannot fall below a release already out — even one cut ahead of the date. The
x100 band leaves room for test builds:

```
release                  26121100   (the band's 00)
test 1, same band        26121101
test 2, same band        26121102
next release             26121200   (above every test so far)
```

A test build passes its own code — the band after the latest release, not
the day's:

```bash
NATIVE=build-android/libmain.so IMPORT=build-android/libssx3import.so \
  VERSION_CODE=26121201 VERSION_NAME=0.2.2-test1-audio \
  ./android/build_apk.sh
```

Rules that cost real time when broken:

- **Never tag a test build `android-v*`.** `release.sh` takes the changelog base
  from the newest such tag, so a test tag silently becomes the reference point
  for the next release's notes.
- **Pass `--target <branch>`.** Left out, `gh release create` tags the
  repository's *default branch*, and the release then names code that contains
  none of the change: the APK exists, and nothing in git rebuilds it. Replacing
  an asset later (`gh release upload … --clobber`) keeps the tag where it was,
  so move it with `git tag -f <tag> <commit> && git push -f <remote> <tag>` when
  the build has moved on.
- **Never hand-pick a code above the latest release's band.** 0.2.2–0.2.7 were
  bumped by hand past the calendar, so 0.2.8's date code (26121800) came out
  below 0.2.7's (26122100) and Android refused the update (#88). `release.sh`
  now derives the floor from the published releases, so the release path
  recovers by itself; a device already carrying the higher code cannot go back.

## Publishing the test build

```bash
cp build/android/ssx3-debug.apk build/release/ssx3-0.2.2-test1-audio.apk

gh release create test-audio-1 build/release/ssx3-0.2.2-test1-audio.apk \
  --repo DouglasHalse/SSX3RecompAndroid --prerelease \
  --target test/audio-servo \
  --title "TEST BUILD: audio servo (0.2.2-test1)" \
  --notes-file notes-test1.md
```

Then hand the URL to the reporter. When the result is in:

```bash
gh release delete test-audio-1 --yes --cleanup-tag
```

The code lives on in the PR whether the experiment worked or not; main never
sees it until the answer says it should.

## What a test build owes its tester

1. **Install over the current release, not instead of it.** Same package, higher
   code, saves kept. Say so, because "you may lose your progress" ends most
   testing before it starts.
2. **A name they can quote back**: `0.2.2-test1-audio`, visible in the build
   report.
3. **One specific thing to send**, not "any logs" — a line pattern or a named
   file, and where to find it.
4. **Permission to say it is worse**, with the rollback named.

### Message template

> There's a test build for the crackling: **<pre-release URL>**
>
> It's a pre-release, not an official version — install it over 0.2.1 like a
> normal update, it keeps your saves. It changes how the audio queue is paced.
>
> If you can spare five minutes: play a race for about three minutes, then open
> **LOGS** in the launcher and paste the report. If there is an
> `audio_stats.log` beside the game files, that too.
>
> If it sounds worse, say so and reinstall 0.2.1 — that is a result as well.

## When a test build carries a toolkit change

The toolkit is a submodule (`third_party/xboxrecomp`, branch `android-port-018`
on `DouglasHalse/xboxrecomp`). Push the toolkit commit **before** bumping the
pointer, or the port's branch names a commit nobody else can fetch — this has
already happened once, and the fork sat eight commits behind while the port
built from it happily.
