# The files of JetFighter III's world

What `src/third_data.cpp` reads. All numbers are little-endian. Offsets are
in bytes, and in hexadecimal where they begin with `+`. `jetfighter-viewer` shows
the contents, and `jetfighter-viewer --check CD` decodes every file.

The world is left-handed: x points east, y up, z north. A unit is 9/8 feet
(0.343 m). Half a degree of latitude is 28000h units. Longitudes have the same
number, and the cosine of the latitude squeezes them when they are drawn.

## Textures

`JF3X12A.DAT` has those of the terrain, `JF3X13.DAT` those of everything else.
`JF3X12.DAT`, `JF3X132.DAT` and `JF3X138.DAT` are smaller versions for less
memory. A file starts with pairs of an offset and 0, one for each texture; an offset of 0
means that there is none. Texture numbers start at 1.

| Offset | Content |
| --- | --- |
| +0C | word, size − 1; both sides are equal, 32 to 512 |
| +10 | dwords, the offsets of the rows from here on, one more than there are |

Rows have one more pixel than the size says, a copy of the first. Pixels are
numbers in the palette `JF3X03.DAT` (256 times red, green, blue, 0 to 63). Pixel 0
is open where a polygon asks for that.

## Models

`JF3X06.DAT` begins with 129 offsets of models, 0 for the 58 that are not there.
Their names are in `JF3X.EXE`, in the same order: records of a number, a flag,
another number and flag, all dwords, a short and a long name, both ending in 0. A number of
−1 ends them. The first number is the type by which the terrain asks for a model.
Several models of one type are versions of it, such as a ruin.

All further offsets count from the start of the model.

| Offset | Content |
| --- | --- |
| +00 | number |
| +08 | how to draw it: 0 for what stands on the ground, 0Ah for what turns freely |
| +0C | offset of the levels of detail |
| +10 | offset of the level that the pilot of this aircraft sees |
| +14 | scale s: vertices are in 1/2^s units |
| +38 | size in units |

A level of detail has 24 bytes. One with a distance of −1 follows the last.

| Offset | Content |
| --- | --- |
| +00 | up to which distance it is used |
| +08 | offset of its list of instructions |
| +0C | offset of its vertices |
| +10 | offset of the vertices that move, at rest and seen from their hinge |
| +14 | offset of the movements, or 0 |

Vertices are a word with their number and 16 bytes for each: a word that is 0,
x, y, z, and the normal, 4000h long, as signed words. The normal is 0 for vertices
of edges, which take that of their polygon. References to vertices are always offsets in this
table, that is, 16 times their index.

### Instructions

A list has offsets of instructions and ends with −1. An instruction is a
dword, followed by its data:

| Instruction | Data |
| --- | --- |
| 4000h + n | choice n: a dword with the last version, then the offset of a list for each version |
| 8000h + offset | a list of instructions, of which the original draws up to the first that can be seen |
| 08h, 4Ch | lights of 12 bytes: vertex, size, color; −1 ends them |
| 14h, 18h | lines of 12 bytes: two vertices, color |
| 1Ch, 34h | smoke and fire of engines |
| 20h | a polygon |
| 24h | offsets of polygons, −1 ends them |
| 2Ch | the shadow |
| 00h, 04h, 38h | nothing |

Which version of a choice is drawn depends on the object, for example whether the
gear is out.

### Polygons

| Offset | Content |
| --- | --- |
| +04 | normal, three words; 0, 0, 0: to be computed |
| +0A | word: 2 is not drawn from inside; 20h only with a switch, C2769 in the data |
| +0C | flags |
| +18, +1B | color of front and back |
| +1E, +1F | front: in the dark and in full light |
| +20, +21 | the same for the back |
| +22, +24 | words, textures of front and back |
| +26, +27 | not 0: the texture has open pixels |
| +32 | word, number of corners |
| +34 | a word for each corner: the vertex |
| … | two words for each corner: place in the front's texture, in pixels |
| … | the same for the back's, if it has one |

| Flag | Meaning |
| --- | --- |
| 10h | the front is seen from both sides |
| 20h | there is a back |
| 40h, 800h | front, back: one light for all of the polygon |
| 80h, 1000h | front, back: a light for each corner, with highlights |
| 100h, 2000h | front, back: with a texture |
| 10000h | lies on another polygon and wins against it |
| 40000h | with 80h or 1000h: glass, which only shows highlights |
| 1000000h | smoke of the engines: values 1 to 3 turn what is behind into shades of gray, but leave the colors of fire (0–0Fh) alone |
| 2000000h | a flame, bright at the first corner |

Without a texture, "in the dark" and "in full light" are colors, and the light
selects one of the scale of the palette between them. With a texture they
are fixed, F0h and 0, and mean columns of a table that darkens each color.

The light of a polygon is twice the cosine between normal and sun, at most 1. The light
of a corner is half that cosine plus half of the cosine between the reflected sun and
the eye.

### Movements

Gear, flaps, rudders and the like. A movement has 32 bytes, and a word of −1 ends them:

| Offset | Content |
| --- | --- |
| +00 | word, which of the object's positions moves it |
| +04 | offset, from the first movement, of the vertices: pairs of words, −1 ends them |
| +08 | word: 0 turns, 1 turns or hides the part, 2 moves, 3 stretches |
| +0A | byte: 1 around or along x, 2 y, otherwise z |
| +1A | the hinge, three words |

They are carried out from the last to the first, so a wheel turns before its strut does. In
a pair, the second word is the vertex. With bit 8000h its place at rest is taken from the
first word, an offset among those at rest; otherwise it moves on from where the
movement before has left it. A position is an angle, 7080h for a full circle, or a
distance. Negative angles hide the part.

### Full Burn

`JF3X06.DAT` begins with pairs of a model's number and its offset. The program that
has the names is `JFFBX.DAT`. Most models have wider entries; the bombs and
tanks that were taken over from JetFighter III have the old ones:

* A level of detail has 32 bytes. The offsets are in the same places.
* The pairs of a movement are dwords instead of words, and the flag is bit 31.
* The corners of a polygon are dwords, and so are the places in the textures, of which
  the lower 16 bits count.

## Terrain

A file covers half a degree in both directions. `W075S35/W071S35A.TER` is in the directory of
the south-west corner of five degrees, and its name has that of one degree. The
letter is the quarter: A south-west, B south-east, C north-west, D north-east. Files with
1 to 4 instead are the same places in less detail, for the distance. There
are 4300 of each.

The file is a dword and then a block, from whose start offsets count. At +10
are the offsets of 10×10 cells of 4000h units, by row from the south-west.

| Offset in a cell | Content |
| --- | --- |
| +04, +08 | squares from west to east and from south to north: 6×6, or 1×1 in a coarse file |
| +38 | offset, from here, of the objects |
| +3C | offset, from here, of the divided squares |
| +44 | corners: one more than squares in each direction, by row from the south-west |

A corner has 10 bytes. All but its height belong to the square to its north-east:

| Offset | Content |
| --- | --- |
| +00 | height in 64 units |
| +02 | texture, or 4000h + the number of a divided square |
| +04 | a second texture with open pixels on top, or 0 |
| +06 | darkness |
| +08 | how the texture lies: 1 and 2 mirror it in x and z, 4 then turns it a quarter, 8 is another turn |

The numbers of textures go through a table of words, `JF3X01A.DAT`. 400h further on it has
smaller ones for the distance.

A divided square has a straight coast through it. Its 32 bytes, all words:

| Offset | Content |
| --- | --- |
| +00 | texture of the first side, not from the table; the other side is water, texture 1 |
| +02, +06 | the ends of the coast, x and z in units from the corner of the cell |
| +0A, +0E | their places in the texture, in units of the square |
| +12 | 1 + which corners of the square are on the first side, see `read_tile` |

Objects follow each other; a length of −1 ends them.

| Offset | Content |
| --- | --- |
| +00 | word, length of this record |
| +06 | word, type: the number of the model |
| +08 | flags; 2 in all files |
| +0D | byte, which model of the type |
| +14, +16, +18 | x, z and height in units, from the corner of the cell |
| +1A | heading, 7080h for a full circle |

Type 42h, 292 bytes long, has a procedural building box in place of a model: half-depth,
half-width and height are at +26, +28 and +2A (1/16 unit, matching template `270604h` in
`JF3X.EXE`), and +0A indexes the 11 facade styles at `C26B8h` (textures 14–24 in
`JF3X13.DAT`). `build_box` constructs its four textured walls, flat gray roof (color 32)
and four corner warning lamps (color D3h).

In Full Burn, a file is compressed: `JF-3`, a dword with the size, and a stream of
PKWARE's Data Compression Library (`implode`, 00 06). What comes out is as above. Its
map goes from 0 to 40 degrees east and has names like `E010N65/E011N65A.TER`. Next to the
files, `*.TXT` have aerial pictures of 128×128 pixels, one for each half degree, which
the port does not use.
