<!--
SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
SPDX-License-Identifier: GPL-3.0-or-later
-->

# JetFighter II: keys

The keys of the VGA version, collected from Pete Bonanni, *JetFighter II:
The Official Strategy Guide* (Prima Publishing, 1992). "p." is a page of
that book. Entries marked *game* are not in the book; they come from the
in-flight help (`Esc`, INFO, KEYBOARD CONTROLS) or `NOTES.TXT` of v1.05wp.
[Differences](#where-the-sources-disagree) lists where these disagree and
what the game does.

"Keypad" means the numeric keypad. The top-row digits are the throttle,
so the two are not interchangeable in flight.

## The port

These keys work in all games.

| Key | Action |
| --- | --- |
| `F12` | Menu: savestates, graphics, headset, controls, full screen, quit |
| `Alt`+`F12` | Switch between new and original graphics |
| `Alt`+`Enter` | Full screen on / off |
| `Ctrl`+`F12` | `F12` for the game, which is REMOTE CONTROL in JetFighter III and Full Burn |

On a gamepad, Start opens the menu, as does the guide button.
Arrow keys, d-pad or left stick move in it, Left and Right change a value, `Enter` or A
selects, `Esc`, B or Back goes back, and `F12` or Start closes
it. The mouse works as well. The game stands still meanwhile. Around the menu, boxes tell
the present controls and how the game is played: beside it where the window is wide enough,
and below it.

### Other keys and buttons

CONTROLS in the menu changes what the buttons of a gamepad and the keys do in a flight.
Select an action, then press the button for it, alone or while RB is held, or the key. An
action that had this button or key gets the one that became free. `Delete` or Y takes a
button away, or gives an action the game's own key back. The choices are true for all
games and are kept in `settings.conf`, as lines like `pad.map=rb+b` and `key.fire=x`.

Keys that are held together with `Shift`, `Ctrl` or `Alt` stay the game's, and so do all
keys in its menus. `Esc` and `F12`, RB and Start by itself, the sticks and the triggers have
fixed meanings; only the stick's up and down can be exchanged. The tables below tell how it
is at first.

## Flight

| Key | Action | Source |
| --- | --- | --- |
| Keypad `8` / `2` | Nose down / nose up | p. 24 |
| Keypad `4` / `6` | Roll left / right | p. 24 |
| Keypad `0` / `+` | Yaw left / right | p. 24 |
| `Z` / `X` | Yaw left / right | p. 26 |
| Arrow keys | Same as keypad `8` `2` `4` `6` | *game* |
| `G` | Landing gear up / down | p. 22 |
| `B` | Wheel brakes on / off. Set at the start of a takeoff | p. 22 |
| `Backspace` | Speed brakes out / in | p. 22 |
| `A` | Arrestor hook, for carrier landings | p. 22 |
| `W` | Wing sweep (F-14 only), `Shift`+`W` overrides | *game* |
| `Shift`+`O` | Landscape Traversal Mode on / off: cross the map faster. Not available in the Adventure | p. 192 |
| `Ctrl`+`E` | Eject | *game* |
| `Ctrl`+`R` | While a headset is in use: recenter it | the port |

## Throttle

| Key | Action | Source |
| --- | --- | --- |
| `1` … `9` (top row) | 10% … 90% | p. 25 |
| `0` (top row) | 100% (military power); again for the afterburner | p. 25 |
| `+` / `-` (top row) | Up / down by 1%, continuous while held | p. 26 |
| `Tab` or `` ` `` | Power off | p. 26, *game* |

## Weapons and countermeasures

| Key | Action | Source |
| --- | --- | --- |
| `Space` | Fire the selected weapon, drop a bomb | p. 54, 105 |
| `Enter` | Select the next weapon | p. 50 |
| `T` | Next target; the display on the right decides between air and ground targets | p. 54, 103 |
| `R` | Radar range | p. 53 |
| `C` | Chaff, against radar-guided missiles | p. 79 |
| `F` | Flare, against infrared-guided missiles | p. 79 |
| `J` | ECM jammer on / off | p. 123 |

## Cockpit displays

| Key | Action | Source |
| --- | --- | --- |
| `F1` | Left display: landing system (CLS-ILS) / stores | p. 38, 50 |
| `F2` | Right display: step through the pages below | p. 53 |
| `F3` | Flight info | *game* |
| `F4` | Time and position | *game* |
| `F5` | Air targets | *game* |
| `F6` | Countermeasures left | p. 123 |
| `F7`, `F8` | Ground targets | p. 103, *game* |
| `H` | HUD brightness, including off | p. 26 |

## Views

| Key | From the cockpit | From outside | Source |
| --- | --- | --- | --- |
| Keypad `-` | Go outside | Return to the cockpit | p. 18 |
| Keypad `7` / `9` | Pan left / right | Swing left / right | p. 18, 19 |
| Keypad `3` / `.` | Look up / down | Swing up / down | p. 18, 19 |
| Keypad `5` | Look forward | From above | p. 18, 19 |
| Keypad `1` | Look behind | From behind | p. 18, 19 |

| Key | Action | Source |
| --- | --- | --- |
| `.` / `,` | Zoom in / out, also on the map | p. 20 |
| `M` | Map on / off | p. 20 |
| Keypad `*` | Control tower | p. 20 |
| `F9` | Follow the missile or bomb | p. 105 |

`Shift` with a keypad digit goes straight to an outside view (p. 19):

| | | |
| --- | --- | --- |
| `7` front left, looking aft | `8` 12 o'clock, looking aft | `9` front right, looking aft |
| `4` left | `5` above | `6` right |
| `1` behind left | `2` 6 o'clock | `3` behind right |

According to p. 20, `Shift`+`Ctrl` with a digit stores the current outside
view in that place. This was not confirmed in the game.

## Sound, pause and menus in flight

| Key | Action | Source |
| --- | --- | --- |
| `P` | Pause / resume | p. 28 |
| `S` | All sounds on / off | *game* |
| `E` / `Shift`+`E` | Engine volume up / down | *game* |
| `Esc` | In-flight menu; `Esc` again to go back | p. 17 |
| `Esc`, `O` | Display and sound options | *game* |
| `Esc`, `J` | Calibrate the joystick | p. 18 |
| `Esc`, `M` | Preview a mission | *game* |

In the menus the arrow keys move and `Enter` selects. The Free Flight
menu also takes `A` aircraft, `B` bandits, `T` time of day (arrow keys
choose hours or minutes, `+` and `-` change them), `K` take off from and
`L` land at (p. 15, 28, *game*).

## Main menu

The mouse works here as well.

| Key | Action |
| --- | --- |
| `1` | The Adventure |
| `2` | Combat Missions |
| `3` | Free Flight |
| `4` | Pilot Roster |
| `5` | Notes / Hints (`PgUp`, `PgDn` scroll) |
| `6` | Adventure Stats |
| `7` | Design Credits |
| `8` | Instant Flight |
| `9` | Setup / Options |
| `?` | Interactive Help |
| `X` | Exit to DOS |

In the mission lists the digits choose a mission, `PgUp` and `PgDn`
scroll, `Enter` starts and `Esc` goes back. Before takeoff, `A` changes
the aircraft and `W` the weapons load (p. 14 to 16).

## Joystick

The game knows one joystick with two buttons (p. 200).

| Control | Action |
| --- | --- |
| Left / right | Roll |
| Forward / back | Nose down / up |
| Button 1 | Fire, like `Space` (p. 54) |
| Button 2 | Next weapon, like `Enter` (*game*) |

The keyboard keeps working while the joystick is on.

## Gamepad

This layout is the port's own. Except for the left stick, the pad presses
the keys listed here. Buttons are named as on an Xbox pad.

| Control | In flight | With RB held |
| --- | --- | --- |
| Left stick | Roll, nose down / up | Up / down: zoom in / out (`.` `,`) |
| Right stick up / down | Throttle up / down (`+` `-`) | Look up / down (keypad `3` `.`) |
| Right stick left / right | Yaw (`Z` `X`) | Look left / right (keypad `7` `9`) |
| LT / RT | Yaw left / right (`Z` `X`) | the same |
| A | Fire (`Space`) | Look forward (keypad `5`) |
| B | Radar range (`R`) | Map (`M`) |
| X | Next weapon (`Enter`) | Look behind (keypad `1`) |
| Y | Next target (`T`) | Full power, at 100% again for the afterburner (`0`) |
| LB | Missile view (`F9`) | |
| Back | Menu of the game (`Esc`) | Pause (`P`) |
| Start | Menu of the port | Eject (`Ctrl`+`E`; `Shift`+`E` in JetFighter I) |
| Left stick click | Chaff (`C`) | Outside view (keypad `-`) |
| Right stick click | Flare (`F`) | Tower view (keypad `*`) |
| D-pad up | Speed brakes (`Backspace`) | HUD (`H`) |
| D-pad down | Landing gear (`G`) | Wheel brakes (`B`) |
| D-pad left | Arrestor hook (`A`) | Left display (`F1`) |
| D-pad right | ECM (`J`) | Right display (`F2`) |

While RB is held the left stick does not fly.

| Control | In menus, briefing and pause |
| --- | --- |
| Left stick | Mouse pointer (main menu only) |
| D-pad | Arrow keys |
| A | Click in the main menu, `Enter` in the simulator |
| X | `Enter` |
| B, Back | `Esc` |
| Start | Menu of the port |
| Y | `Y`, to answer questions |
| RB + Back | `P`, ends the pause |
| LB / RB | `PgUp` / `PgDn` |
| Right stick up / down | `+` / `-` (simulator only) |

### JetFighter III

This is also true for JetFighter: Full Burn. The same layout, but for these. The keys are those of the game's own help.

| Control | In flight | With RB held |
| --- | --- | --- |
| Right stick left / right, LT / RT | Rudder, as far as they are moved | LT / RT do the same |
| Right stick up / down | Throttle, one percent after the other | |
| Right stick | | Looks around, inside and outside; A looks forward again |
| X | Next weapon (`Enter`) | Look behind (`F4`) |
| LB | Closest target (`Y`) | Most centered target (`U`) |
| Back | Menu of the game (`Esc`) | Panel on and off (`P`) |
| D-pad left / right | Arrestor hook, ECM | Left / right display (`F5`, `F7`) |

There is no pause key; the menus (Start, Back) stop the flight.

The rudder is an axis of the joystick (RUDDER in the CONTROLS menu). When it is off
there, the pad presses `Z` and `X`. When buttons have been assigned in the game's
joystick menu, the look-around uses the keypad.

## Where the sources disagree

The game itself was used to decide, except where noted.

* CLS-ILS display: p. 30 says `F2`, p. 38 says `F1`. It is `F1`.
* 50% throttle: p. 110 says `F5`. That is the air target page; the
  throttle is the digit `5`.
* Landscape Traversal: the book has `Alt`+`O`, `NOTES.TXT` and the
  in-flight help `Shift`+`O`. Both work.
* `E`: one list in `NOTES.TXT` has plain `E` as "Engine Sound". In-flight
  help has `E` louder, `Shift`+`E` quieter, `Ctrl`+`E` eject. This was
  not tried.
* Yaw with the joystick: figure 1-14 on p. 24 shows a third stick
  movement labeled "Joystick 3" for yaw. The simulator reads two axes and
  two buttons only, and p. 200 says that rudder pedals are not supported.

## JetFighter I

From its in-flight help (`Esc`, INFO, THE KEYBOARD CONTROLS). Flight, throttle,
weapons and views have the keys above. Different are:

| Key | Action |
| --- | --- |
| `E` | Engine sounds |
| `Shift`+`E` | Eject |
| `S` | Sounds on / off |
| `Shift`+`Y` | Center the joystick |
| `F1` / `F2` | Next page of the left / right display |
| `F3` … `F8` | Right display: flight info, time and position, airborne targets, countermeasures, ground targets (`F7`, `F8`) |
