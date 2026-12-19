# On-screen controls on the device

What the pad is, where its hit boxes actually are, and the parts of the front end
that do not read it the way a console pad would. Written from device runs on the
S24 (2340x1080), because the glyph you see is not the zone you press.

## Geometry

The layout is built from `h` (window height) and `w`; for 2340x1080 the source's
formulas put the hit boxes at:

| control | hit box centre (device px) | radius |
| --- | --- | --- |
| left stick | 199, 648 | 113 |
| trigger L | 199, 286 | 86 |
| D-pad up / down | 562, 759 / 562, 969 | 56 |
| D-pad left / right | 457, 864 / 666, 864 | 56 |
| right stick | 1755, 648 | 103 |
| trigger R | 2141, 286 | 86 |
| A / B / X / Y | 1778, 969 / 1883, 864 / 1674, 864 / 1778, 759 | 56 |
| HAND | 2048, 924 | 56 |
| BACK / START | 1030, 81 / 1310, 81 | 39 |

Two traps worth knowing before scripting a run:

- The arrow *glyphs* are drawn outside their circles, roughly 70 px further out
  than the hit box. Aiming at the glyph misses the zone; aim at the numbers above.
- A press must last long enough for a poll to see it. `input tap` is about a
  millisecond and a 60 Hz poll never samples it; `input swipe x y x y 300` lands
  every time.
- A/B/X/Y answer well inboard of their centres in practice (1686, 980 is what the
  runs in this repo used for A, and it lands every time), so the radius the hit
  test uses is more generous than the one it draws.

The layout follows the window, so the same formulas on a 1920x1080 window
(OnePlus 5) put D-pad up at 511, 759, left at 406, 864 and A at 1409, 969.

## D-pad

The four arrows are one zone: a finger that lands on the pad takes the
direction from where it touched (corners give a diagonal) and sliding past 4.2%
of the window height switches direction, so one thumb can reach down+left.
The finger keeps its directions until it lifts, and they are independent of
every other control: holding a direction while pressing, dragging or releasing
A/B/X/Y/HAND/L/R/START/BACK or the sticks leaves the direction on (issue #47).
A second finger on the D-pad holds its own direction as well; two fingers can
hold two arrows at once, and lifting one leaves the other's on. Controls held
draw in the bright fill.

## Which part of the front end reads what

Measured by pressing each control on screens that report a visible cursor:

| screen | reads |
| --- | --- |
| title, main menu, pause menu, race HUD | D-pad and face buttons |
| save / load slot list | the **stick**, not the D-pad |
| name entry keyboard | the D-pad for both axes; the stick did nothing |

The keyboard's cursor starts on `Done`, and `Back` deletes a character. A name
that already exists on the same memory card is refused with "This save name
already exists", so a second profile has to differ by at least one character.

## Screens reached on the device

Front end: title, main menu, character select, setup, `Select Peak / Mode /
Event`, My Rules, race briefing, race, results, pause menu, quit dialog (defaults
to No), event results. `Select Peak / Mode / Event` keeps whichever of the three
panels it was left on, and the peak panel is reachable with the D-pad while the
other two were not driven in these runs.

Conquer the Mountain goes further: `lodge / station prompt`, `lodge`, `message
box`, `save / load game`, name keyboard, freestyle briefing, a Big Air run, and
the heat standings table.

## Save data

`files/ssx3/home/.local/share/xboxrecomp/Partition0..5.img` is the emulated hard
disk (Partition5 is the 750 MB one the game sees as "Hard disk"). The game's own
save screen answers "Save complete." and the profile appears in the slot list
afterwards. Uninstalling the app deletes the whole directory.
