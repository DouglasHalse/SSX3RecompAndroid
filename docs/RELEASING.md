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
code. So test builds need a band under the next release:

```
release, any day          yymmdd00      26121100
test 1, same day          yymmdd01      26121101
test 2, same day          yymmdd02      26121102
next day's release        yymmdd00      26121200   (above every test so far)
```

`release.sh` emits the `00` form by default. A test build passes its own code:

```bash
NATIVE=build-android/libmain.so IMPORT=build-android/libssx3import.so \
  VERSION_CODE=$(date +%y%m%d)01 VERSION_NAME=0.2.2-test1-audio \
  ./android/build_apk.sh
```

Two rules that cost real time when broken:

- **Never tag a test build `android-v*`.** `release.sh` takes the changelog base
  from the newest such tag, so a test tag silently becomes the reference point
  for the next release's notes.
- **Pass `--target <branch>`.** Left out, `gh release create` tags the
  repository's *default branch*, and the release then names code that contains
  none of the change: the APK exists, and nothing in git rebuilds it. Replacing
  an asset later (`gh release upload … --clobber`) keeps the tag where it was,
  so move it with `git tag -f <tag> <commit> && git push -f <remote> <tag>` when
  the build has moved on.
- **Never hand-pick a code above the date band** (a `270000` series did once).
  The device then refuses every date-coded release that follows, and the only
  way back is a wipe.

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
