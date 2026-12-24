# NIF files of the second and third game

Its engine is Gamebryo, whose own file format it uses for models (`.nifcache`), animations (`.kf`), textures (`.texcache`) and the player
colors of textures (`.pcpatch`). All numbers are little-endian; a text is its length as 32 bits, then its characters. Links to other
blocks are 32 bit numbers, of which negative ones lead nowhere. Truth values take one byte.

| Part | Contents |
|---|---|
| Text | `Gamebryo File Format, Version 10.1.0.0` or `NetImmerse File Format, Version 10.0.1.0`, then a line feed |
| Header | the version as a number, from 10.1 on another number (0), the count of blocks |
| Types | their count (16 bits), their names, then the type of every block (16 bits) |
| Groups | their count, always 0 |
| Blocks | one after another, each starting with the number of its group, always 0 |
| Roots | count and links |

Blocks don't tell how long they are. Each kind has to be known completely to find the next one.

Three versions occur: 10.0.1.0 in some animations, 10.1.0.0 in the original's models, and 10.2.0.0 in those of the expansion. Between the
last two, only shapes differ: from 10.2 on, they have another 32 bits at their end. 10.0.1.0 lacks 16 bits in a few controllers.

## Models

- A `NiNode` has a name, a transform (translation, rotation as rows, scale) and children. `NiLODNode` has a child per level of detail,
  the finest first. `NiBillboardNode` always turns to the viewer. The lowest bit of a node's flags hides it.
- Properties (texture, transparency and so on) also apply to everything below the node that has them.
- `NiTriShape` and `NiTriStrips` refer to vertices and triangles. `NiSourceTexture` has the file name of the texture, whose ending is not
  the real one: `stone.tga` is `cache/texcache/stone.texcache`.
- A shape with a `NiSkinInstance` follows bones, which are other nodes: a vertex is at the weighted sum of `bone's place in the model *
  transform of the bone in NiSkinData * vertex`.
- `NiStringExtraData` has notes of the artists, such as `AnimatedTextureSetName = <name>`.
- A few models have undefined texture coordinates (NaN), and a few lasers keys that aren't in order.

## Animations

A `NiControllerSequence` lists names of nodes, each with a `NiKeyframeController` whose `NiKeyframeData` has keys for rotation, translation
and scale. The kinds of keys are 1 (straight), 2 (curves with tangents), 3 (tension, bias, continuity), 4 (only rotations: curves for
each axis) and 5 (constant). `NiTextKeyExtraData` has texts at certain times: `start` and `end`, and what should happen, such as sounds.

## Textures

A file with a single `NiPixelData`: format, sixteen bytes of color masks, bits per pixel, sixteen unknown bytes, the count of mip levels,
bytes per pixel, then width, height and offset per level, and the byte size of all pixels, which follow. Formats are 4 (DXT1) and
5 (DXT3).

## Player colors

Textures with player colors have eleven patches, whose names end with `A` to `K`, one for each color in the order of `db/UI/dbcolor.csv`:
blue, red, green, orange, magenta, cyan, yellow, lavender, purple, gold and gray. Each is a `NiPixelData` with format 2 whose data is:

- the count of runs, then per run the first block of the texture that is replaced and the count of blocks; `0xffffffff` and 0 ends a mip level
- the blocks of all runs, in the compression of the texture

## The third game

Its files have version 20.2.0.8, some animations 20.2.0.7 or 20.0.0.4. What differs:

- After the version comes a byte that is 1 for little-endian numbers. Blocks have no group in front of them.
- From 20.2.0.7 on, the size of every block follows the types, then a table of all texts (count, longest length, texts). Blocks have the index of
  a text there instead of the text. As sizes are known, blocks that only matter for its own way of drawing, such as those of PhysX, can be skipped.
- Shapes have a list of shaders instead of a single one, their data starts with a group and ends with a link, and a skin also links to its partition.
- In `NiTexturingProperty` and its textures, two bytes of flags replace the numbers for filtering. The eighth slot has another number.
- `NiPixelData` describes each channel (what it is, how it is stored, its bits), as pixels can be stored as blue, green, red. Format 6 is DXT5.
- A model for the distance is a file of its own, ending with `_LOD_LOW`.
- Animations have interpolators instead of controllers. `NiTransformInterpolator` has a fixed place and may link to keys.
  `NiBSplineCompTransformInterpolator` has curves of the third degree whose points are 16 bit numbers in a `NiBSplineData`: a value is
  `middle + half range * number / 32767`. The curve goes through its first and last point, and the knots between are evenly spread. A value of
  -3.4e38 isn't set, and 65535 as the first point means that there is no curve.
- In 20.0.0.4, the names of nodes are places in a long text, a `NiStringPalette`.

Three animations have undefined numbers and can't be read, and two models have undefined places of a node.
