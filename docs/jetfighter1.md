<!--
SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
SPDX-License-Identifier: GPL-3.0-or-later
-->

# JetFighter I: how it differs

*JetFighter: The Adventure* (1992, `JF.EXE` with the EGA simulator `EDATA.EXE`)
is an earlier state of the program that became JetFighter II v1.05wp. The
map, the models, the lists of objects and the renderer have the same form, so
one reader serves both. [model_format.md](model_format.md) describes them with the
addresses of JetFighter II; `src/simulator.cpp` has the addresses of both. This
page lists what is different. Segments are those of a program loaded at the
lowest place, as for JetFighter II.

| Segment | JetFighter II | JetFighter I |
| --- | --- | --- |
| Renderer | 145C | 12A6 |
| Frame, placement | 3738 | 3CF3 |
| Math, head-up display | 289A | 2DE8 |
| View, specks, stars | 4ACF | 4BE2 |
| Data | 5538 | 56E6 |
| Raster | 6538 | 6AAA |
| Terrain | 6A31 | 646F |
| Stack | 7B79 | 7815 |
| Variables | 7B7E | 781A |

The variables from 7E to E4, among them the eye, are 24h lower.

## Picture

- Mode 0Dh, 320 by 200 with 16 colors in four planes. There are three pages, 2000h
  apart. The view has 180 rows instead of 176, with the same field of view.
- One color each for sky and ground (7815:2B80 and 2B82), without haze. The sky
  goes by the time of day, or by what the menu's TIME OF DAY/SKY CONDITION says:
  black before 5:00, purple to 6:00, pink to 6:15, blue to 21:00, purple to
  22:00, then black. Stars show only in a black one.
- Sun and moon are discs of 8 pixels in a few fixed places, chosen by the time
  (12A6:9A23, table at 992A). A second disc in the color of the sky covers a part
  of the moon.
- No light and no shades: a polygon has one color, or one for each side.
- Specks on the ground are black, on water cyan.

## Models

- Offsets of vertices in a level have 12 bits (mask 0FFF) instead of 13.
- Solid objects choose their level by the distance times the zoom. JetFighter II
  takes twice that.
- There are no city buildings made on the fly, no window lights and no parts to
  sort (bit 1000 of a stream's word).
- An aircraft's shadow lies straight below it.

Draw operations (table at 12A6:4DF0) are the same but for these:

| Op | Difference |
| --- | --- |
| 06, 8A, 62 | The low byte of the flags is the color. Then come the plane, if the flags name one, and the color of the back, if they have bit 4000 |
| 6E | The same for its polygons. The first argument is the address of its table, not an offset |
| 16, 1E, 20, 24, 28, 2A, 34 | Fixed colors, as there is no table for shades: 8 for 24 and 34, 7 for 28 and 2A |
| 52, 7E | Nothing, and no arguments |
| 54, 56, 58, A0 | More vertices of an aircraft from its first ones, relative to the one that the argument names |
| 86 | Skips 18 bytes if the surface is turned away |
| 88, 90 | To one of 16 steps, of 34h and 12h bytes |
| BC, BE, C0 | Skip 12 bytes. Lights in JetFighter II |

## Smoke, chaff and explosions

3CF3:9C61 draws a cloud of up to 12 lines, triangles or balls. It projects
their corners itself and passes pixels on, so `SceneCapture` takes the corners at
9E13, where they are still in view space, and the piece at 9E82.

## JFCON.DAT

The joystick's settings, 32 words:

| Word | Meaning | As shipped | By the port |
| --- | --- | --- | --- |
| 0–3 | Limits: x low, x high, y low, y high | 500, 1500 | 150, 450 |
| 4–7 | 7F00 / distance from the center to each limit | 65 | 216 |
| 8–9 | Center | 1000 | 300 |
| 10–11 | Gain, 256 is 1 | 256 | 256 |
| 12 | Dead zone | 10 | 10 |
| 13 | Has been saved | 1 | 1 |
| 14 | Joystick on | 0 | 1 |

So the game as shipped ignores the joystick, and with it switched on takes one
that rests at 300 for one held in a corner.

## Starting a flight

There is no separate menu program, so nothing can be handed over. The port
presses the keys instead: PRACTICE, FREE FLIGHT, then AIRCRAFT and TAKEOFF FROM or
LAND AT. `Space` shortens the zoom into the map that follows. Missions come in
the order of the story, for a pilot with four landings on the carrier.
