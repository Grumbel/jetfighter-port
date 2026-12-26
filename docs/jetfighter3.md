<!--
SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
SPDX-License-Identifier: GPL-3.0-or-later
-->

# JetFighter III: how it works

*JetFighter III* (Mission Studios, 1996, v1.22) shares its author, Bob
Dinnerman, with the earlier games, and nothing that the port could have reused:

| | JetFighter I and II | JetFighter III |
| --- | --- | --- |
| CPU mode | 16-bit real mode | 32-bit protected mode with DOS extenders |
| Memory | 640K | 16M |
| Picture | EGA and VGA planes | 256 colors, linear 320x200 and VESA 640x480 |
| Terrain | flat polygons | textured landscape on a globe, streamed from CD |
| Files | one directory | a tree on drive C: and the CD |
| Sound | AdLib, PC speaker | HMI drivers: digital sound and MIDI |

## Programs

`JF3.EXE` (16K, real mode) is a loop: it runs `STARTUP.EXE` and `JF3X.EXE` in
turn, each with the argument `return` after the first round. If there is no
`JF3.CFG` it runs the installer instead.

* `STARTUP.EXE`: roster, the ship with its rooms, planning, movies. Watcom C on
  the CauseWay extender 3.14, whose compressed format (`CWC`) it uses.
  Exit code 1 leads to the simulator.
* `JF3X.EXE`: the simulator. An extender of its own (Doug Huffman, 1991-1994);
  the program begins after a stub of 1341 bytes with a second MZ header.
* `DRIVERS\JF3CFG.EXE`: a text-mode editor for `JF3.CFG`.

Between the two programs, `JF3X10.DAT` describes the flight and `JF3.RES` its result.

## What the port provides

**DPMI host** (`src/dpmi.cpp`). Both extenders can run on one. Real mode is one
Unicorn engine and protected mode another, with the same memory, because
Unicorn cuts EIP to 16 bits in an engine opened for 16-bit code. Things
that cost time to find:

* CauseWay looks for a DPMI host only if the environment variable `CAUSEWAY`
  says `DPMI`. `JF3.EXE` sets it to `NOVM`; the port puts `DPMI` in front.
* The simulator's extender uses a DPMI host only if INT 2Fh/1600h reports Windows.
* Its interrupt vectors all point into a table of `PUSH CS; POP SS`. The second
  instruction faults, and the handler of exception 13 gets the number of the
  interrupt from EIP. Unicorn never notes the end of an exception, so that the next
  would be a double fault: `Machine::clear_pending_exception`.
* CauseWay takes a program for damaged if a relocated pointer is outside of it.
  Pointers up to megabytes before the program are normal, so memory begins at 16M.

**Drives.** `C:\JF3` is the game directory with the state directory on top, and D:
the CD, known by the label, by `ENCYCLO\ENCYCLO.LIB` and by having no free space.

**Picture.** VESA modes 100h, 101h, 103h and 105h, with banks and a linear buffer.

**Mouse.** The menus only read the motion, in a tight loop, and move their own cursor
by half of it. The port finds the cursor's variables and reports the motion that
brings it under the host's pointer.

**Sound.** `HMIDRV.386` drives a Sound Blaster 16 (HMI's device E016h) at 220h with
IRQ 7 and DMA 1 and 5, `HMIMDRV.386` an OPL3 (A009h).

## A picture of the flight

The simulator is a painter: far things first, no depth buffer. The addresses are
those of the program, which begins at linear 1000000h.

| Address | Part of `234BF`, the routine for a frame |
| --- | --- |
| 736BB | sky and ground, then the stars (73FD0) |
| 6382D | own cockpit, which keeps the rest away from its pixels, terrain, objects |
| 2F861 | 60 records of 40h bytes at B32FC: explosions, chaff, flares, tracers |
| 73C34 | sun (74410) and moon (74231); the vector of light for the next frame |
| 37573 | trails |
| 3C612 | the clouds |
| 236E3 | the world is complete; displays and texts follow |

All angles have 7080h units for a full circle. Places are 24.8 fixed point in the
frame of the nearest cells. x is east, y up, z north, and x shrinks with the cosine
of the latitude (FAEA8). The eye is at 1B81C0, its axes are the rows of the matrix
at 1C5824 in 2.14.

*Primitives.* Polygons, lines and points come as corners seen from the eye, 40h bytes
apart at 228000, in units of 1/4000h: 3C7D4 polygon, 3BBA4 line, 3B744 dot, 3B694 disc
with its radius in pixels.

*Clouds* are one plane at the height 1B81E8 with texture 2 of the third set, again
and again every 28000h units. The haze does not reach them.

*Glare.* The palette the game wants is at 11E5B2. What the VGA gets is that, mixed with
a bright color when the sun is ahead, or with black in a fade.

*Lookup tables* at 124E78 and every 10000h after it, [color * 256 + amount]: haze,
clouds, glass, shade; at 164E78 [color * 4 + value] the smoke of the engines.

`src/third_scene.cpp` reads all that for the native view. It takes the world from
the state in memory and the CD, not from the original's polygons, since a headset also
looks where those are not. Only what is in the air comes from the primitives:
those are called for things behind the eye as well.

## JF3.CFG

1108 bytes, all fields 32 bits unless noted. The names are those of `JF3CFG.EXE`.

| Offset | Field |
| --- | --- |
| 000 | digiOn, digiBoard, digiPort, digiIRQ, digiDMA |
| 020 | midiOn, midiBoard, midiPort, midiIRQ, midiDMA |
| 040 | musicVolume, chatterVolume, effectsVolume, up to 7FFFh |
| 080 | joySim, joyFront, joyType, joyExtra0 to joyExtra7; joyExtra5 (0A0) switches the stick on |
| 0AC | 16 bytes: commands of the joystick's buttons |
| 0BC | X axis: minimum, middle, maximum, dead zone, two scales (7F00h / half of the range) |
| 0D8 | the same for Y; throttle and rudder follow |
| 12C | modemType |
| 2E8 | ffCampaign, ffMission |
| 2F0 | free flight: latitude, longitude, time, clouds, haze, height, ..., aircraft |
| 38C | simVidMode: 0 is 320x200, 1 640x350, 2 640x400, 3 640x480 |
| 3D4 | cdDrive |
| 3DC | startMode, aniVidMode, drawScheme, menuMovies, gameMovies, flicFps, debug, develop, pilot |
| 414 | vesaBankShift, then the VESA modes for 640x350, 640x400, 640x480, 512x384 |
