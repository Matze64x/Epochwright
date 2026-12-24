# NIF files of the second game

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
