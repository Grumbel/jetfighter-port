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
instance of the CPU (`src/cpu.c`) and protected mode another, with the same memory.
Things that cost time to find:

* CauseWay looks for a DPMI host only if the environment variable `CAUSEWAY`
  says `DPMI`. `JF3.EXE` sets it to `NOVM`; the port puts `DPMI` in front.
* The simulator's extender uses a DPMI host only if INT 2Fh/1600h reports Windows.
* Its interrupt vectors all point into a table of `PUSH CS; POP SS`. The second
  instruction faults, and the handler of exception 13 gets the number of the
  interrupt from EIP.
* The menus depend on the pace of the CPU: a repeated string instruction counts as
  one instruction, however long it is. With one for each step, loading takes so much
  longer that the clicks of the tests come too early.
* CauseWay takes a program for damaged if a relocated pointer is outside of it.
  Pointers up to megabytes before the program are normal, so memory begins at 16M.

**Drives.** `C:\JF3` is the game directory with the state directory on top, and D:
the CD, known by the label, by `ENCYCLO\ENCYCLO.LIB` and by having no free space.

**Picture.** VESA modes 100h, 101h, 103h and 105h, with banks and a linear buffer.
Mode 11Ch, 640x350, is not in the standard, but the simulator asks for it.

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
| 236E3 | what the world has put off: see-through surfaces and the shine on the edges of the head-up display's glass (6E4C4), dots (6CBA7) |
| 236ED | the world is complete; lens flare (7446B), radar MFD (290F2) and markers follow |
| 22EB5 | cockpit HUD (18309); then outside HUD (23E7A) and radio/status texts (1D011, 1D4B4, 1D583) |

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
those are called for things behind the eye as well. For the lens flare (7446B), the
cockpit and outside HUDs (18309, 23E7A) and the status texts (1D011, 1D4B4, 1D583), it
intercepts their 2D drawing routines (3C1DE, 3C1E8, 3C1ED, 3C206, 3C21A, 3C274) plus
pixel-plotted HUD sprites (192E7: velocity vector, heading triangles, waypoint chevrons)
and reticles/arcs (1AE9A), drawing them natively with OpenGL (`TexturedView::draw_overlay`)
and skipping their pixel writes in the software buffer. HUD and MFD text uses a crisp
MIL-STD-1787 vector stroke font (`src/hud_font.hpp`) rendered together with lines and
ticks via an analytical capsule-SDF anti-aliased stroke shader in true output-pixel space.
The pitch ladder (19319) is computed anew (`src/hud_ladder.hpp`): the original turns it
with a matrix of small whole numbers (1C576E, up to 178) and rounds the ends of each
dash to pixels, so that the dashes of a rung (195B3) do not line up. The angles of the
eye at 1C58EA are exact.
For the cockpit's live MFD texture (23C4D), it captures
its text, lines, pixels, fill clears (1E078) and radar circles (29769 as 64-segment
rings), and composites them into a 4x supersampled (up to 2048x2048) mipmapped OpenGL
texture (`TexturedView::composite`).

## Pace

The simulator draws as many pictures as its processor allows. With the native view, the
three routines that fill polygons (3D2FC, 570D2, 59179) return at once while it
draws the world, which nobody would see. That leaves it time for four times as many.

A thread of its own draws them with OpenGL at the rate of the display.
`src/third_motion.cpp` finds what lies between two pictures: the eye and all aircraft, each
of which is a piece of the picture with a list of its own, move and turn evenly from
one to the next. So the native view is late by the time between two pictures and up to a
step of the emulation, 14 ms. Smoke, tracers and the head-up display change with each picture.

`src/governor.hpp` lowers the emulated speed if the computer is busy for more than 85
percent of the time, since otherwise the sound would stop again and again.
`--scene-stats` tells how far it went.

## JF3.CFG

1108 bytes, all fields 32 bits unless noted. The names are those of `JF3CFG.EXE`.

| Offset | Field |
| --- | --- |
| 000 | digiOn, digiBoard, digiPort, digiIRQ, digiDMA |
| 020 | midiOn, midiBoard, midiPort, midiIRQ, midiDMA |
| 040 | musicVolume, chatterVolume, effectsVolume (JF3X.EXE treats these as 0 = FULL .. 4 = OFF, and its sound menu only updates the low byte) |
| 080 | joySim, joyFront, joyType, joyExtra0 to joyExtra7; joyExtra5 (0A0) switches the stick on, 0A4 the throttle, 0A8 the rudder |
| 0AC | 16 bytes: a command for each combination of the four buttons. If 0AF is 0, button 1 fires and button 2 lets the stick look around instead |
| 0BC | X axis: minimum, middle, maximum, dead zone, two scales (7F00h / half of the range), sensitivity |
| 0D8 | the same for Y; 0F4 for the rudder, 110 for the throttle |
| 12C | modemType |
| 2E8 | ffCampaign, ffMission |
| 2F0 | free flight: latitude, longitude, time, clouds, haze, height, ..., aircraft |
| 38C | simVidMode: 0 is 320x200, 1 640x350, 2 640x400, 3 640x480 |
| 3D4 | cdDrive |
| 3DC | startMode, aniVidMode, drawScheme, menuMovies, gameMovies, flicFps, debug, develop, pilot |
| 414 | vesaBankShift, then the VESA modes for 640x350, 640x400, 640x480, 512x384 |

The port writes a calibrated stick and rudder. The deflection is (counts · scale / 256
− dead zone − 4) · sensitivity / 256, up to 127. The game's own dead zone of 9 and sensitivity
of 102h leave 113 for a stick at its limit, so the port has 2 and 10Eh. A `JF3.CFG` that still
has the port's earlier values gets the new ones; one that the player calibrated stays.

For the gamepad the port looks at `B2ED0` (not 0: the menu is open), `1C7CF8` (the rudder is
an axis) and `1C7C7D` (the buttons have commands). The game takes one key per picture.

### Airports

Runways are neither in the terrain's polygons nor among its objects. `106B58` has four slots
of 20h bytes for the quarters of terrain around the eye:

| Offset | Content |
| --- | --- |
| +00 | address of the airports file; with flag 20h that at [`FB034`] is used instead |
| +18, +1A | words, x and z of the quarter, in half degrees |
| +1C | flags; 1: in use |

The dword at +04 of the file is the offset of a list of offsets from that list, one for each
runway, up to −1. All places are in 1/256 units from the corner of the quarter. x is
stretched like the map; a runway gets its true shape back around its middle (`61C36`).

| Offset in a runway | Content |
| --- | --- |
| +00 | name, as `SAOC_04` |
| +14, +18, +1C, +20 | x and z of both ends |
| +39 | which list of pieces: 0 `26EE44`, 1 and 2 `26F024`, 3 `26E920` |
| +3C | how often the picture of the surface repeats |
| +44, +54 | words; 0: there is no surface before this end |
| +60 … | pieces of 34h bytes: flags (1: not there), a word with the character, four corners |
| +950 | rows of lamps of 30h bytes, up to −1 |

The lists of pieces have 20h bytes for each: at +18 the offset of its corners in the
runway, at +1C the material. An earlier piece lies on top of a later one. Materials are at
`26F428`, 20h bytes each: the texture (of the models) and u, v, u, v of two opposite corners,
1000000h for the whole picture. A negative texture stands for a digit or letter, whose
material is at `26F604`.

| Offset in a row of lamps | Content |
| --- | --- |
| +00 | the last level of distance that has it; they begin at 3072, 4096 and 10240 units |
| +04, +10 | first and last place |
| +1C | number of lamps less one, halved with each level |
| +20 | which one is lit in a row that runs |
| +24, +28 | color, and that from the other side |
| +2C | flags: 1 other way around, 2 has two colors, 4 runs, 8 shows red below the glide path |

### Shadows

Instruction 2Ch of a model draws its shadow (`37B85`): the outline, projected along the
sunlight onto the polygon below, darkens what is there. The native view does the same with all
polygons of the model.

## Full Burn

*JetFighter: Full Burn* (1998, v1.27) is made of the same sources, but not with
the same extender. `FB.EXE` takes the place of `JF3.EXE` and starts `JFFB.DAT`, new
menus in 640x480, and `JFFBX.DAT`, the simulator. Both use DOS/4GW Professional.
Their segments begin at 0, so what the port knows of the simulator are linear
addresses, where JetFighter III's count from the start of the program.
`src/third_scene.cpp` has a table for each of the two (`Places`).

* **Files.** The installer would write `FULLBURN.INI` and `CAMPAIGN\AVLCAMPS.DAT`, the
  list of campaigns; the port does (`full_burn_files`). Paths that begin with `*:` are searched on every CD.
* **CDs.** They are the drives D: to G:. Before a mission, the menus compare the label of
  the first drive with the one in the campaign's file (`FULLBURN1` to `FULLBURN4`, 1 and 2
  American, 3 and 4 Russian), and ask for another CD if it differs.
  `Machine::change_cds` puts the right one into D: just before that, at `10BD44A`.
* **Drawing.** 2D routines are called through a table of pointers at `11D5B60`, because there
  is a version for 3dfx cards, which the port does not use.
* **Objects** have 400h bytes, and parts that hang on them have a number each.
* **Displays.** Each display of the cockpit is a texture of its own, and the table of rows at
  `133A108` points into that while it is drawn. That is how the native view knows
  which one a text belongs to; JetFighter III draws them in the same way.
* **Mouse.** The menus look at the buttons 20 times a second, from the timer interrupt, and
  miss a click that is over before that. They wait in a loop of BIOS calls, during which
  DOS/4GW disables interrupts, so `Machine::run_until` looks for the gaps in between.
