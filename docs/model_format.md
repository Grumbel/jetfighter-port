<!--
SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
SPDX-License-Identifier: GPL-3.0-or-later
-->

# Models, map tiles and palette

JetFighter I has an earlier form of the same; [jetfighter1.md](jetfighter1.md)
lists the differences.

How v1.05wp stores its 3D world. The engine is the one of F/A-18
Interceptor, moved from the 68000 to the 8086: level of detail lists,
packed vertices, draw streams with dividing planes and the 32×32 cell maps
all have a counterpart there, described in that port's `docs/mesh_format.md`
and `docs/world_format.md`. The numbers of the operations, the shaded
surfaces and the file containers are different.

The executable reference is `src/model_data.cpp` (files) and
`src/model_draw.cpp` (models). `jetfighter-viewer` shows the result, and
`model-tests GAME-DIRECTORY` compares it with the original code, see
[Verification](#verification).

Numbers are hexadecimal where they are addresses, offsets, operations or
colors. Addresses are `segment:offset` as in a running flight with the
default memory layout. All words are little endian.

| Segment | Content |
| --- | --- |
| 145C | renderer |
| 3738 | tile loader and placement |
| 5538 | models, vertex pool and the renderer's variables ("data segment") |
| 6538 | color remapping |
| 7B7E | the simulator's variables |

## Coordinates

x points left, y up and z ahead, a right-handed system. The original's view
is 320×176 pixels: column `319 - (160 + 160 x/z)` and row
`175 - (88 + 88 y/z)`. Its view matrix scales x by 168/256, y by 252/256 and
z by 128/256, so half the width is a tangent of 128/168 and half the height
one of 128/252, about 75° by 54°.

A model's vertices are 16-bit integers with a scale in the header: `shift` 7
means 1/128 unit. Positions in the world count in whole units, a map tile is
524288 units wide.

## Files

| File | Content |
| --- | --- |
| `VDATA.EXE`, `VDATA.DAT` | the simulator, with the built-in models: weapons, ships, buildings, parachute, explosions |
| `O14.DAT` `O16` `O18` `O22` `O23` `O27` `OAW` `OHI` | one aircraft each |
| `ORAA.EXE` `ORA9` `OR99` `OR88` `OR89` | map tiles: models of buildings, runways and fields, and where they stand |

`VDATA.DAT` is packed and scrambled. The viewer does not unpack it itself:
it lets the original program do so on the emulated CPU, for less than half a
second of emulated time, and reads the data segment from memory.

### Aircraft, `O*.DAT`

A 512-byte header, then data that is copied to 5538:1770 for the first and
5538:2AA2 for the second aircraft in a flight. Nothing is relocated, all
offsets inside are relative. `O27.DAT` serves two kinds.

| Offset | Content |
| --- | --- |
| +0 | kind: 10 F-14, 11 F-16, 12 F/A-18, 13 F-22, 14 F-23, 15 OAW, 16 and 17 O27, 1A and 1C OHI |
| +0E | second level of detail list, one that is always the nearest |
| +16 | model base, which is also the first level of detail list |

The table at 42BC:32AA maps a kind to its file. It also names an `OAP`
(kind 1B) that the package does not contain.

### Map tiles, `OR*.EXE`

Not programs. After 512 bytes of header the data goes to the free space of
the data segment, 5538:7D32 for the first tile. The loader adds the load
address to the words marked with *.

| Offset | Content |
| --- | --- |
| +0 | number of the tile |
| +8* | type table: `routine, base` for each type; the base* is relocated from the second type on |
| +0A | number of types |
| +0C* | templates, 10 bytes: routine, base*, level of detail list*, second list*, extra* (if not zero) |
| +0E | number of templates |
| +10* | maps |
| +12* | list of `type, slot`, ends with FFFF |
| +14* | runway records, filled in while loading (3738:7803) |

If bit 15 of a type's routine is set, the rest of the word is the number of
a template and the level of detail list comes from there. Otherwise the list
is at the base. Routines are numbers in the jump table 145C:2F84: 0, 3, 6,
9, 12, 15 and 18 draw solid models, C and F ground objects, 27, 2A and 2D
wreckage.

The game keeps up to four tiles and the scenario's objects in the group
table 5538:1516, 16 bytes each. The built-in types are at 5538:15BE, the
built-in templates at 5538:1702.

### Maps

`+10` points to three tables of 32 offsets, one for each row, 40 bytes
apart. Offsets are relative to the start of their own table.

| Table | Cells | Cell | Unit | Seen |
| --- | --- | --- | --- | --- |
| +00 | 8×8 | 65536 | 4 | far, first set |
| +40 | 8×8 | 65536 | 4 | far, second set |
| +80 | 32×32 | 16384 | 1 | near |

A row is a word `n` (negative: nothing in this row), then n/2 column
numbers and n/2 offsets of cell lists. A cell list is a sequence of 6-byte
objects that ends with a byte FF:

| Offset | Content |
| --- | --- |
| +0 | bits 0-3 `s`, the quarter of the cell; bit 6: built-in type; bit 7 is used at run time |
| +1 | type |
| +2, +4 | x and z in units of the table |

```
x = column * cell + (3 - (s & 3)) * cell/4 + x * unit
z = row    * cell + (3 - (s >> 2)) * cell/4 + z * unit
```

The far tables show large areas such as fields, runways and coasts as points
and simple shapes. One object each in ORA9 and ORAA has a type without a model.

The order in which the game draws the objects comes from small programs in
the renderer's code (145C:8278, 9A2E, 9C8C, A49A). They have not been
decoded. The viewer draws ground objects first and the rest from far to near.

## Level of detail

`D` is an eighth of the distance to a solid object and a sixteenth of that to
a ground object (145C:3B0F, 0389, 50F8). In zoomed views the game scales it by
`zoom/128`. A model's list for solid objects:

| Entry | Meaning |
| --- | --- |
| `threshold, next, header` | use this level if `threshold > D`; else go on at base + next |
| `threshold + 4000, header, word` | the same, with the next entry right after it |
| `header` with bit 15 | the last level, without a limit |
| `FFFF` | nothing to draw |

The draw stream starts after the header word. Bits 0-12 of that word are the
offset of the vertex header from the base. Without bit 14 the whole object is
skipped when its first vertex is out of view. Bit 13 marks levels for other
views than the pilot's.

Ground objects have simpler entries, `threshold, next, header, stream` or
`negative, header, stream`.

## Vertices

| Offset | Content |
| --- | --- |
| +6 | bits 0-3: shift, the vertices are divided by 2^shift |
| +7 | bit 0 with turning parts; 1 vertices without y, for objects on the ground; 3 rows of vertices follow; 1 and 6 together: hidden near the ground unless in sight |
| +8 | number of vertices that are always transformed |
| +9 | another count, not needed for drawing |
| +0A | the vertices, x y z or x z |

The game transforms vertices into a pool at 5538:0498. References to
vertices are byte offsets into it, that is 6 × number, also for models
without y. The slots after the stored vertices are filled by operations.

Rows of vertices (145C:0FF4) are for skyscrapers and the like: corners with a
number of steps, between which vertices are interpolated.

Ground objects have a 6-byte header with the number of vertices in the first
byte, then x and z without a scale.

**Joints.** The first word of a stream can have bits 12 and 13 set. Then
bits 0-11 point to 32-byte records for radar dish and rotors: which vertices
to turn, about what axis and point (145C:0A6C). The decoder skips them and
shows the stored position.

## Draw stream

A sequence of words (145C:1335):

| Word | Meaning |
| --- | --- |
| `FFFF` | end |
| bit 15 | polygon lists, see below |
| bit 12 | sorted parts: n records follow |
| else | a dividing plane |

**Polygon lists.** The low 12 bits are an offset from the base. With bit 12
the offset is in the next word instead and counts from the start of the file.
With bit 13 it is one polygon list and the object ends there. Without, it is
a table of such references whose last one has bit 15 set. Bit 14: the object
ends after it.

**Dividing plane.** `word, flags, …, near, far`. If the eye is on the
turned-away side, the stream goes on at `far`, else at `near`, both relative
to the base. How the plane is given depends on the flags:

| Flags | Plane |
| --- | --- |
| FC00 all set | none, a jump to `near` |
| 0C00 | an axis through vertex `word`: 1 y, 2 x, 3 z; bit 12 reverses it |
| 2000 | six words follow, a point in world units and a normal |
| else | vertex `word` and two more vertices follow |

**Sorted parts.** The movable parts of aircraft are a tree of 20-byte
records: normal, point (scaled like vertices), parent, two children at +0E
and +10. If the eye is on the normal's side the child at +10 is drawn first.
A child without bit 12 is a polygon list reference as above. The game marks
visited children in the records.

## Polygon lists

Each entry can begin with a word without bit 15, a distance band:

| Words | Drawn |
| --- | --- |
| `7FFF` | always |
| `a, negative` | if a ≥ D |
| `a, b` | if a < D ≤ b |

Outside its band, the rest of the list is skipped. After a band comes a count
and, if that is not zero, an offset: more stored vertices to transform.
The entry itself is `operation | 8000`, plus 4000 for the last one, and its
arguments.

**A polygon that is turned away ends its list.** A list is one side of the
model, and what follows the first polygon lies on it. Operation BA turns this
off for the rest of a list.

### Polygons

`06` has the vertices (the last with bit 15), flags and colors:

| Flags | Meaning |
| --- | --- |
| 8000 | visible from both sides |
| 4000 | the back has a color of its own |
| 0C00, 3000 | test the side with an axis or a stored plane instead of the first three vertices |
| 0040 | shaded |

The color is a palette index. A shaded polygon has a normal, a base color, a
brightest color, and in the high byte of that one the color when shading is
off. With flag 4000 a second pair for the back follows. A normal of zero is
computed from the vertices; the game stores it for the next time. The shade
(145C:5BF6) mixes diffuse and mirrored sunlight:

```
diffuse = -(sun · normal), nothing but the base color if that is negative
shine   = mirrored sunlight · direction to the eye, not below 0
mix     = min(1/2, 8 * diffuse)
color   = base + (brightest - base) * (diffuse + (shine - diffuse) * mix)
```

At night shades above 1A go down by up to 7 steps, but not below 1B: by
`(100 - high byte of 5538:1136) >> 5`.

The original computes in 16 bits, and at the coarser levels with whole units.
Small surfaces then flicker between their two sides. A native renderer gets
them right without trying.

### Operations

Vertices are `v`, colors `c`. "Moved" means by the difference of two vertices.

| Op | Arguments | Draws |
| --- | --- | --- |
| 02, 74 | v, c | point |
| E4 | v, c | the same, only on a tall building: the red lights on roofs, see below |
| 04, 60, B0 | v, v, c | line |
| 06 | | polygon |
| 0C | count, 4 v, c | lines between two edges |
| 0E, 10 | c, two v, tip, base | the visible side of a pyramid; moved |
| 12, 14 | c, v | roof edge, only when less than 256 above the ground; opposite side |
| 16, 18 | count and c, v | lines between successive vertices; moved |
| 1A, 1C | c, pairs of v | lines; moved |
| 1E, 20 | c, v | parallelogram with a dark back |
| 24 | v … | quads |
| 26, 28, 40 | c, v, count | stripes: as lines; as quads; as quads with a color |
| 2A, 72, DE | v, count | rows of quads; with a color; as points beyond a distance |
| 2C | c, v, rows, counts | rows of lines |
| 2E | c, v, count | stripes of a runway threshold |
| 30, 32, 34 | | polygon without a side: any, the first, successive vertices |
| 36, 3C | c, v | parallelogram |
| 4E | c, c, v | the visible sides of a box |
| 62 | 3 v, flags, c | point on a surface |
| 6E | table | polygons sorted behind each other |
| 7C, 8E | v, c, radius | ball; several, the last marked with bit 15 of its radius |
| 8A | 3 v, … | parallelogram with the flags and colors of 06 |
| B2, B4, B6 | | as 1A, 26, 2C, left out in low video modes |
| E8 | c, c, pairs | as 1A, the second color is for VGA |
| C0 | c, parts, count, edge, v | lights along an edge, from 22:00 to 6:00 |
| D8, DA | c, v … | dots; moved |
| D0, D2 | c, v, pattern | lit windows of a building at night, see below |
| E0, E2 | c, v, pattern | the same as points, from farther away |
| CE, D4 | | shadow of a low, of a tall building, see below |
| 08 | altitude, polygons | shadow of an aircraft, see below |

A ball's size divided by its distance is the radius in pixels. In units the
radius is `size / 2^shift / 105`. Points are 2 by 2 pixels up to a
distance of 48, 2 wide and 1 high up to 80 (145C:ABDF), then one pixel. For dots
the limits are 384 and 704. 145C:9F8B only projects a point and draws nothing.

CE and D4 are followed by polygons for each quadrant the sun can be in, 1Ch and
38h bytes a set. They move the roof corners that make the shadow's outline to the
ground, into the vertices from 8 or 12 on, and go on at the set for the quadrant:

| Shadow falls to | Set | CE: corners | D4: corners |
| --- | --- | --- | --- |
| -x -z | 0 | 0 4 7 | 0 6 7 11 9 |
| -x +z | 1 | 4 7 5 | 7 11 9 8 0 |
| +x +z | 2 | 7 5 0 | 11 9 8 0 6 |
| +x -z | 3 | 5 0 4 | 8 0 6 7 11 |

The direction is that of the sun at 5538:1130 (z), 1132 (y), 1134 (x), with
the time held between 10:00 and 14:00 so that shadows stay short. The moon throws
none: then the light at 1128 is not the sun at 112E, and all sets are skipped.

08 (145C:60E0) is the shadow of an aircraft or a weapon: a list of `altitude,
count, flag, v …` that ends with a negative word. From an entry on whose altitude
is below the aircraft's, nothing is drawn. The vertices are those of the aircraft,
turned with it. All are taken at the height of its origin, moved along the light of
5538:1130 to the ground and joined to black polygons. A flag of 0 would test the
side; all have 1. Bits C0 in byte +4 of the object's record switch the shadow
off. From the cockpit distant shadows are left out by the detail setting at
5538:00B1, and one's own shows only below 32 units and not at the lowest setting.

D0 and D2 (145C:8857) repeat a parallelogram, the window, in rows and columns.
Vertices are v0 to v2 for the window, then its place in the next row and in the
next column. E0 and E2 (145C:8664) are the same for a building farther away:
points, with only v0 and the two places. Below a distance of 78 they have 2 by 2
pixels and the next color. The parameters of a building are at 5538:[1160]: bit 2 of +10
turns windows on, bit 4 marks a tall building, 5280 units and up, whose roof has the
lights of E4 (145C:55F5), +28 (D0, E0) or +26 (D2, E2) is the number of rows and +24 that
of columns plus one. 52 sets the three numbers.

The word at 5538:1136 is the brightness of the sky; from D000 up no window is lit.
Below, one is lit if its bit is set in two words, highest bit first:

- one of 16 at 145C:8C7C, by the darkness (the top 4 bits of the negated
  brightness; the darker, the more bits), with a bit for each column;
- one of a pattern of two blocks of 16 at 145C:8B7C, a word for each row and the
  second block from column 16 on. The number in the list picks the pattern through
  145C:8B68, or 8B72 for points from a distance of A0 on. The low two bits of the
  building's place (5538:0200, 0204) shift it, so that neighbors differ.

The patterns lie transposed in the file. 145C:8ACC turns them at the start.

These fill vertex slots:

| Op | Vertices |
| --- | --- |
| 44, 46, 48, 4A, DC | the missing corners of boxes |
| 4C, 5A, 70, 80 | parts of particular buildings, spelled out as code |
| 76, 7A | an aircraft's fuselage, intakes and tail from its first vertices |
| 68 | hinged panel |
| 6A | three wheels from one |
| A2, A4 | the F-14's wings: turn about y, and the mirror image |
| A6, A8, AA, AC | landing gear and hook: turn about x |
| E6 | copy a shape |

And these choose what follows:

| Op | Skips |
| --- | --- |
| 3E, 42 | parts hidden from an eye near the ground; the rest of a sinking ship |
| 64, 84 | by the position of the landing gear |
| 66, 6C | by the state of engine and canopy |
| 86 | a block, if a surface is turned away |
| 88, 8C | to one of 16 steps of an animation, of 40 of an explosion; past an age of 128 nothing |
| 98 | the end of the list while a counter at 7B79:2DCE is below 6, probably the tail hook |
| CC | by the state of the carrier |
| AE | a block, except in replays |
| BA, CA | keep going after a polygon that is turned away; stop if not |
| C4 | unless the eye is within an angle of a light's direction |
| C6 | unless the runway is in use |

One list has a mistake: that of type 18 in ORAA has no end and only stops
because of its distance band.

## Palette

256 colors of 6 bits per channel, in `VDATA` after unpacking. The map from a
model's color to a palette index (5538:12C2) is the identity in VGA.

| Colors | Use |
| --- | --- |
| 00-0F | fixed colors |
| 10-2F | shades of gray, for shaded polygons |
| 50-6F | sky and horizon, computed in flight |
| 70-FE | haze: rows of three ramps of 5 and a single color |

In a haze ramp only the first color is stored. The game computes the four
after it, on the way to gray, and picks one by distance: `min(4, D >> 9)` in
units (6538:316C). The viewer has the ramps but draws without haze.

## Verification

`model-tests GAME-DIRECTORY` draws every level of every model from up to 26
directions and two distances, once with `src/model_draw.cpp` and once with the
original code at 145C:0364 on the emulated CPU, stopped where it calls the
rasterizer. Both must produce the same polygons, lines, points and balls with
the same colors in the same order.

Of 22352 views 97% are equal. The others are close views and coarse levels of
the aircraft, where a surface seen almost edge-on or an eye almost in a
dividing plane falls to the other side by the original's rounding. The test
requires 95%. It leaves out what the game hides from an eye near the ground,
balls and points at the edge of the view, and compares with one state of the
aircraft: gear position 0, in daylight, with the engine on.

Configure with `-DJF2_GAME_DIR=/path/to/local/jf2-105` to have `ctest` run it.

## A running flight

`src/world_state.cpp` reads what is around the eye from the simulator's memory,
and `src/scene_capture.cpp` makes a scene of it for each picture.
`jetfighter123 --native` shows it. Only the camera and things without a table,
such as smoke and tracers, are taken from the original renderer at work.

| Address | Content or moment |
| --- | --- |
| 3738:0652, 069C, 079D | a picture begins, its sky begins, the world is complete |
| 145C:27B8 | a terrain polygon is about to be transformed |
| 145C:04A9, 5184 | a solid, a ground object is about to be drawn, its level chosen |
| 289A:153D | sines and cosines of the view, more precise than the matrix |
| 7B7E:2FF4 | time of day in seconds, 32 bits, low word first. Instant Flight (3738:DD39) starts at 23:30 if the DOS clock's second is odd, else at 06:08 |
| 7B7E:0012 | view matrix, 1/256, rows scaled by 168, 252 and 128 |
| 7B7E:0084 | minus the eye's position, x y z, 32 bits, high word first, 1/256 unit |
| 5538:0200, 0206 | the object's position in 2^[21E] units: whole, and as 0084 |
| 5538:00A4 | the object's record in 7B7E: +62 kind, +7C gear, +92 orientation (1/16384) |
| 5538:021C | a sixteenth of the distance, in 2^[21E] units |
| 6538:316C | haze, added to every color |
| 6538:30DC | the display page being drawn |
| 471F:0AA8, 0B46 | bands of the sky and of the ground: elevation, color |

The emulated VGA remembers for every byte whether the world or something else
wrote it last. Head-up display and panel are laid over the scene that way.
[cockpit.md](cockpit.md) describes how the game draws them, and its three display
pages.

City buildings share a few models. Before each one the game writes the next set
of shapes and colors into the model (145C:0194, 01DA, 0223 choose the kind, 8354,
81DF, 804C fill it in), so a model's data is only right at that moment.

Op 4E leaves out the roof while the byte at 7B7E:010D is 0. The game sets it
while an eighth of the word at 7B7E:00B8 (00BE if 00AF is set) is between 450 and
3150; what that word measures is not known yet. The new code always draws the
roof.

Between ground objects and solid ones the game scatters specks over the ground
(145C:1D12), which give a feeling of speed. They stay in place: a field of 2048
by 2048 units that repeats, out to 2 to 4 times 1024 units around the eye. There
is a table for eyes up to 128 units high (4ACF:9118), one up to 224 (935A) and one
above (953C). Each begins with the number of specks and the reach, then come x, z
and a kind: dots of 1 or 2 by 1 pixels, or triangles of three sizes (-2, -4, -6;
their shapes are at 96BE). Specks on water, color 9F, are light (24), all others
dark (BA). Above 2048 units there are none.

The original's view matrix is rounded to 1/256. Its picture is therefore up to
half a degree off, more than 5 of its pixels when zoomed 4 times.

### The world in memory

The original picks what it draws by the direction of view, for its own 75
degrees. The tables behind that hold everything:

| Address | Content |
| --- | --- |
| 7B7E:0080, 0082 | the eye's cell of 16384 units; 0084 counts from there |
| 6A31:22D0 | 4 by 4 regions of terrain: tables of 32 by 32 near tiles, 65536 units each; FFFF is none |
| 6A31:22F0 | 16 by 16 far tiles of 1048576 units |
| 6A31:16C4 | offsets of tiles around the eye's own, by distance: the first 9, 25, 49 |
| 5538:1516 | groups of objects, 16 bytes: types, templates, maps, base, and at +8 and +9 the tile's place. Four map tiles, then the built-in types |
| 7B7E:0310 | 16 aircraft and ships, 512 bytes each: +0 bit 6 in use, +14 x, +18 y, +1C z (32 bits, low word first, 1/256 unit), +92 orientation |
| 7B7E:2510 | 16 small things, 32 bytes each: +2 type, places as above |

An entry of a terrain table is an offset from that table. There, a word points to a
simpler version of the tile, used farther away; the full one follows. Both are lists
of polygons, ended by FF in the high byte of a word:

| Word | Meaning |
| --- | --- |
| bit 14 | a count and numbers of near tiles follow. A far polygon is left out if all of them are drawn |
| bit 15 | ends the list unless the eye is higher than 4 times bits 0-13 |
| neither | the word is the number of vertices, which else follows |

After that come x and z of each vertex, in 16 units (near) or 256 (far). Below 1016
units only near tiles are drawn, above 458752 only far ones.

Objects come from the three maps described above: both far maps first, then the near
one together with everything that moves. The scene takes the 5 by 5 cells around the
eye, as far as the original ever looks, sorted from the outside in and within a
quarter cell by distance.

The original keeps an object's distance for some pictures, so its level of detail and
haze lag behind in fast flight. The scene uses the exact one. `scene-tests` compares
with the original's.

The ground is not terrain but bands of color below the horizon, from 65 (bare) to 6F
(horizon) in even steps, by elevation. That is its haze. Terrain is painted over it
in one color, 9F for water and 65 for land in water, so in the original water stays
dark blue to the horizon. The native view mixes terrain with 6F by the same bands.

## Towards a native renderer

- `decode_model` turns a model into a `DrawList` of world space primitives
  without looking at the screen, so nothing is clipped and any projection
  can follow.
- A list is made for one eye position: sides, shades and order depend on
  it. For VR one list, made for the point between the eyes, is drawn once
  for each eye. `--stereo` does this. It is also what the Interceptor port
  settled on.
- `GlView` uses one shader source for OpenGL 3.3 core and OpenGL ES 2.0,
  which ES 3.0 takes as well.
  `projection` takes the tangents of four angles, as OpenXR gives them, with
  the far plane at infinity.
- Drawing in list order without a depth buffer gives the original picture.
  With `--depth` the order between objects no longer matters, but surfaces in
  the same plane, such as runway markings, fight for it.

The viewer shows city buildings (VDATA-5FD8) in one shape and without windows,
because the game sizes them only when it draws them.

Still missing: joints, movement between the game's own pictures, and OpenXR.
Smoke, tracers and explosions of the kind that has no table are still only known
where the original draws them, so they end at the sides of its 4:3 view.
