<!--
SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
SPDX-License-Identifier: GPL-3.0-or-later
-->

# JetFighter IV: Fortress America

*JetFighter IV: Fortress America* (Mission Studios, 2000) descends from
JetFighter III: the simulator says "Copyright (C) 1992-2000 RD Simulations,
Inc." and still reads `JF3X01.DAT` to `JF3X09.DAT`. Around that it is a 32-bit
Windows program, so `jetfighter123`, which emulates a DOS PC, cannot run it.
Wine can.

| | JetFighter III | JetFighter IV |
| --- | --- | --- |
| System | DOS extenders | Windows, DirectX 7 |
| Picture | drawn by the CPU, 256 colors | Direct3D, or Glide 2 on 3dfx cards |
| Terrain | streamed from CD | aerial photographs of California and Nevada on the hard disk |
| Sound | HMI drivers | Miles Sound System, MP3 |

## Programs

`jf4.exe` is a loop, as `JF3.EXE` was: it runs the menus in
`FeData\FrontEnd.dll` and `jf4sim.exe`, the simulator, in turn, until one of
them returns something other than 0. **Exit JETFIGHTER IV** in a flight
therefore ends the game; **End Mission** goes back to the menus.

* The menus write `jf4.ini`, with all settings, and the mission to
  `Simdata\jf4x10.dat`.
* `jf4sim.exe` is not in the installer's archive but uncompressed on the first
  CD. The menus look for `JF4SIM.EXE` in the CD-ROM drives to tell whether the
  CD is there.
* `debug.txt` is the simulator's log.

`simVidRes` in `jf4.ini` counts through 640x480, 800x600, 920x720, 1024x768,
1152x864, 1280x960, 1280x1024, 1600x1024 and 1600x1200, a table in the
simulator. There are no wide modes.

## Installation

Both CDs have an InstallShield 5 archive. The first holds the game. The second
holds `GEOTEX1`, the finest of four levels of terrain textures (256x256, 8 bits),
for fifteen square degrees of northern and central California. **Hi-Res Terrain Textures** in
the graphics options switches them on; they appear only near the ground.

`tools/unpack-jetfighter4.sh` makes `game`, the installed game, and `cd`, with
what the menus look for. It changes one thing in the installed `jf4sim.exe`: the
style of the window, `WS_OVERLAPPEDWINDOW` (0xCF0000, pushed at 0x401229), becomes
`WS_POPUP`. In Wine the title bar would otherwise cover the top of the picture in
full screen and push the rest down.

## Wine

`tools/jf4-wine.sh` keeps a prefix of its own beside the game.

* `cd` is drive X:, of the type `cdrom`. Wine gives D: to the computer's own drive
  and replaces a link of that name.
* A virtual desktop in the resolution of the flights keeps the game from changing
  the mode of the monitor. `explorer /desktop=` finds programs only by their full path.
* gamescope scales that desktop to its window and keeps the aspect ratio.
* A new `jf4.ini` gets `winMode=1`, **Full Screen Main Menu**. The menus then switch the
  virtual desktop to 800x600, and gamescope enlarges them as well. Otherwise they are a
  small window in the middle.
* Below `gamescopereaper`, a `winedevice.exe` of Wine 11.0 outlives its `wineserver`, and
  gamescope would never end. The launcher stops that process after the game.
* The mouse is read through DirectInput, as movements.

Tried with Wine 11.0 and gamescope 3.17.3, on X11: menus, briefing, free flight, the start of a
mission, the high-resolution terrain and the way back to the menus. Not tried: a joystick,
Glide, multiplayer and a whole campaign.
