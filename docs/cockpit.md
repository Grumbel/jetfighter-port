<!--
SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
SPDX-License-Identifier: GPL-3.0-or-later
-->

# How the cockpit is drawn

Head-up display (HUD), instrument panel and status bar of v1.05wp, traced in
the running game. Addresses are segment:offset as in
[model_format.md](model_format.md), with the variables in segment 7B7E.

## Pages

The game draws in turn to three pages of graphics memory, at 0000, 4000 and
8000, and shows one while it works on the next (6538:30DC). It can be done with
the next picture before the last one has left the screen, so whoever pairs
captured scenes with the display has to keep three of them.

## Order within a picture

| Code | What it draws |
| --- | --- |
| 3738:5543 | panel, only if 7B7E:2DB5 is positive (called from 3738:0D8D) |
| 3738:069C to 079D | sky, terrain and objects |
| 42BC:3AFC, 395E | small things on the panel, among them the warning lamps |
| 289A:95E4 | HUD |
| 289A:A92F to A92E | within it, the frame of its glass |
| 3738:5D71 | compass strip |
| 289A:CBA4 | displays and other instruments |
| 3738:5757 | artificial horizon |
| 289A:D51E, D32B, D3C1, D272, CFA7 | status bar of the outside views |

3738:0DD0 calls everything below the world. It first raises the lower clipping
limit to the whole screen (3738:0EBC) and afterwards sets it back (0ED5).

The panel is a bitmap that stays in the page. In ordinary flight it is not drawn
again: the world is clipped along its outline, and instruments overwrite their
own places. The outline is a table in 6538 from 03B6 on, two words per
row (left, right), for the rows from 77h down. They include the shift of
[2F4A](#looking-around); values from 6001h on stand for rows without a panel. The HUD in contrast is drawn over
the world every time.

This is why the port can separate the layers exactly. Every byte of graphics
memory remembers whether the world, the frame of the HUD's glass or something else
was the last to write it, and a panel drawn
long ago still counts as panel.

A collision paints the whole picture red for a moment. That is the game's own
effect, and the native view shows it as well.

## Looking around

| Variable | Meaning |
| --- | --- |
| 2F4A | pixels by which HUD and panel have moved to the right; 800 when out of sight |
| 2DEC | the same, downwards |
| 2BFF | brightness of the HUD, 0 is off |
| 00AF | set in the outside views |
| 42BF | kind of cockpit; 2 has another panel layout |

Panning left by one step sets 2F4A to 112, then 224, then 800. Each drawing
routine adds the two offsets and does its own clipping. The HUD therefore belongs
to the aircraft and not to the direction of view.

2DEC was 0 in all flights observed; its meaning is read from the code. So is
that of 42BF.

## The 2D library

All of it goes through a table of far jumps at 145C:ABBC, 5 bytes each. In the
VGA version they lead to segment 210C. The color is the byte at DS:00B2 of the
caller. Coordinates are pixels, x in AX and y in BX.

| Entry | To 210C | Function |
| --- | --- | --- |
| ABDA | 4B1D | pixel, clipped by the panel's outline |
| ABE4 | 4B25 | block of 2x2 pixels, clipped likewise |
| ABE9 | 4A94 | read a pixel into CL |
| ABEE, AC2F | 4CD6 | pixel, not clipped |
| ABF3 | 4BFE | pixel moved by 2F4A and 2DEC, clipped by the screen |
| AC02 | 4D71 | filled circle, radius in DI (sun, moon) |
| AC07, AC0C | 510D, 57E4 | fill the polygon B521 has prepared: AC07 for the world, AC0C for the artificial horizon |
| AC16 | 5AC6 | text |
| AC20 | 7531 | line from AX, BX to CX, DX, limited by the screen |
| AC25 | 7542 | the same, limited by the world's lower edge |
| AC34, ABDF | 4B21 | two pixels side by side, clipped by the panel's outline |
| ACB1 | 4B50 | two pixels side by side, not clipped by it |
| B521 | | polygon from DS:0298: count, then x and y of each corner |

Text takes the string at DS:BP, the row in DI, the number of characters in
6538:317B, the color in 6538:3132 and the background in 6538:3133 (FF for none).
SI points to two bytes per character, which put it at 8 * first + second pixels.
Glyphs are found through a table of offsets at 7B7E:4B6C, starting with the
space. They have one byte per row with the leftmost pixel in the highest bit.

The HUD consists of such text and of single pixels and pairs of pixels at whole
coordinates; only its frame is made of lines. Drawing the calls again at a
higher resolution would show the same squares. A sharper HUD needs symbols
of its own, placed from the values behind them.
