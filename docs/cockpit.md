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
| 42BF | kind of cockpit: 1 for the F-14, F-16 and F/A-18, 2 for the F-22 and F-23 with another panel |
| 2E0E | throttle in percent, a byte; 2CE8 in segment 781A of JetFighter I |

Panning left by one step sets 2F4A to 112, then 224, then 800. Each drawing
routine adds the two offsets and does its own clipping. The HUD therefore belongs
to the aircraft and not to the direction of view.

2DEC was 0 in all flights observed; its meaning is read from the code.

The player's aircraft is the first record, at 0310 (0300 in JetFighter I). Its matrix, +92,
is the camera's turned the other way (transposed) while the pilot looks ahead, and stays that
of the aircraft when the view pans. The words at +27 and +29 follow the stick: nose down and
left are positive, up to about 7400.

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

## The 3D cockpit

`src/cockpit.cpp` has a model of a cockpit, which the game lacks: panel, glare shield, consoles,
stick, throttle, seat, canopy frame and the glass of the head-up display. `src/cockpit_view.cpp`
draws it. It takes the place of the panel's picture on a headset, or everywhere, or nowhere
(3D COCKPIT on the menu's GRAPHICS page, `--cockpit headset|always|never`).

One model serves both games and all aircraft. JetFighter I and the F-14, F-16 and F/A-18 of
JetFighter II have the same panel. That of the F-22 and F-23 has other instruments in other
places, with three displays side by side. Both sets fit into the same panel, so only the
instruments are exchanged (`cockpit::Panel`).

- **Live instruments.** Displays, keys and dials show their places of the game's
  picture, so all they tell comes from the game. The buttons around the displays, the small
  switches and all that is on the consoles are decoration. What the original paints
  around them is modelled: marks between the buttons, cut corners, seams, lamps, screws, and the
  striped lever at the left, which has the game's colors. Seen from the seat, every instrument is in
  the same direction as in the original; `tests/vr_tests.cpp` checks that, and that nothing hides
  one.
- **Moving parts.** The stick follows the game's, the throttle its percentage.
- **Light.** The game's panel looks the same day and night. The model is lit by the sky's
  color straight above and by the sun or moon, so it is dark at night. The instruments keep
  their colors. The panel's sheet has the two grays of the original's in turn, at the size of its
  pixels, and is darker below the edge of the shield.
- **Looking around.** The cockpit is fixed to the aircraft, whichever way the game's own view keys
  look. The game does not draw instruments out of its picture; they keep what they showed last.
  In the window the seat is left out, as it would hide the view behind.
- **Field of view.** In the window it is 60 to 120 degrees (FIELD OF VIEW on the GRAPHICS page,
  `--fov`), measured across a shape of 16:9. World, cockpit and head-up display change together,
  around the point straight ahead. 90 is the original's; below that the displays are partly out
  of view. A headset has its own.
- **Head-up display.** Its symbols stay the game's, infinitely far away. The frame of the glass is the
  model's, as wide as that in JetFighter II.

## G-forces and shaking

In the 3D cockpit of JetFighter I and II the pilot's head moves (G-FORCES AND SHAKING on the
menu's GRAPHICS page: off, normal or strong; `--g-forces off|normal|strong` for one run). A load
presses it into the seat, acceleration pushes it back, braking throws it ahead, and a roll
moves it to the side. The cockpit shakes with the afterburner, the gun, a missile that leaves or
explodes nearby, a touchdown, a hit, in hard turns, close to a stall and while rolling on the
ground. Only the eye moves, never the game, and only with the model; the original's panel stays.

`src/pilot_motion.hpp` has the head on springs, by the same method as the port of F29 Retaliator.
`SceneCapture::read_flight` takes what it needs from the player's record (0310, or 0300 in
JetFighter I) at each picture. The offsets are the same in both games:

| Offset | Content |
| --- | --- |
| +01 | 80h: crashed. 289A:0158 sets 20h, it seems for what is shot down |
| +02 | 80h: on the ground, 10h: wheel brakes, 08h: afterburner |
| +14, +18, +1C | place; a jump tells that the game has started over |
| +42 | vertical speed, 32 bits, about 6 for a foot per second |
| +56 | rate of pitch, from which the load is calculated |
| +60 | rounds left for the gun |
| +6C | speed, 3 for a knot |
| +76 | angle of attack in degrees |

The other records are 512 bytes apart. A weapon that is fired takes a free one, at the place of
the aircraft; chaff and flares do not.

The load is that of the head-up display (289A:D1D8): +56, shifted left by 2 less
the byte at 2E48, twice, plus the word at 2F1A unless that is within 1 of 0. An eighth of this is
the change of the load in tenths of g, downwards, from 1 g, or from -1 g while bit 1 of 00B7 says
that the aircraft is upside down. In JetFighter I these are 2D22, 2DF0 and 0093. The word at
2E0A (2CE4) also has the speed, in knots, but only while the page FLT INFO is shown.
