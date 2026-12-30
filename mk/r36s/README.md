<!-- SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com> -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# JetFighter for the R36S (ArkOS) and other PortMaster handhelds

Runs the DOS versions of JetFighter, JetFighter II, JetFighter III and
JetFighter: Full Burn. Flights are drawn with OpenGL ES 3.0. The program is
native aarch64, translates the games to the code of the processor, and is linked
against the userland of ArkOS (Ubuntu 19.10). SDL3 comes in `libs/`, because
ArkOS does not have it.

The games are not included. Copy the folder of each unpacked game into
`jetfighter123/games/`. With several games the program asks which one to play.

## Install

Copy `JetFighter.sh` and the `jetfighter123/` folder to `/roms/ports/`, or put the
zip into `ports/PortMaster/autoinstall/` and start PortMaster once. Then copy the
games into `/roms/ports/jetfighter123/games/`.

## Controls

| Button | In menus | In flight | With R1 held |
|---|---|---|---|
| Left stick | mouse pointer | roll and pitch | zoom |
| Right stick | | throttle, rudder | look around |
| D-pad | arrow keys | speed brakes, landing gear, hook, ECM | HUD, wheel brakes, displays |
| A (right) | click or Enter | fire | look forward |
| B (bottom) | Esc | radar range | |
| X (top) | Enter | next weapon | look behind |
| Y (left) | Y | next target | full power |
| L1 | Page Up | missile view | |
| L2, R2 | | rudder | |
| Select | ends the pause | map | pause |
| Start | Enter or Esc | menu | eject |
| L3+R3 (both sticks pressed) | menu of the port | menu of the port | |
| Select+Start | quit | quit | |

Which of A and B, and of X and Y, is where depends on the setting of the system.
JetFighter III asks for the name of a new pilot, which needs a keyboard.

If a game is too slow, the program gives it fewer cycles, as on a slower PC. Lower the
details in the game's own options then.

The menu of the port has savestates and switches between the new and the original
graphics.

What the games write, the savestates and the settings stay in `jetfighter123/conf/`.

Licensed under GPL-3.0-or-later.
