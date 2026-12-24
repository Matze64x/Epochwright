# Maps of the second game

`maps/*.map` and `scenario/*.scn` (and `scenario_ee2x/*.scn`), in the same format. All numbers are little-endian. A text is its length in
16 bits, then its characters. Positions are in cells.

A file starts with `LChunkFile` and a checksum of 32 bits. Chunks follow, which form a tree. The header of each is:

| Bytes | Contents |
|---|---|
| 4 | name |
| 4 | where the chunk ends |
| 4 | version, always 1 |
| 4 | where the next chunk on the same level starts, or -1 |
| 4 | where its first child starts, or -1 |

These positions count from the start of the file. The chunk's own data is between its header and its first child. On the highest level are
`Vers` and `Wrld`, whose children are the rest.

## `Terr`, the first one: the ground

- 32 bits each: how many corners there are per row and in how many rows; that is one more than cells
- the height of every corner as a float, row by row; the water is at 0, and one is as long as a cell
- the kind of terrain of every corner in 16 bits
- the color of every corner in 32 bits, always gray (`80 80 80 ff`)
- a text with the climate: `Temperate`, `Arid` or `Tropical`
- the count of cliffs, each with 12 bytes: the cell as two numbers of 16 bits; four numbers of 4 bits (the lower half of a byte first)
  that say whether the cliff goes up (1), down (-1) or not on (0) at the bottom, right, top and left side; whether the cell is split the
  other way; an unknown byte; and the kind of terrain. `db/Terrain/dbcliff.csv` has the models for them, which have to be turned.
  They are 50 units wide, which are a cell. Their height is the difference to the slope between the corners of the cell, where 50 units are
  a step of the cliff.
- 0
- the count and names of the kinds of terrain; `db/Terrain/dbterrain_<climate>.csv` says how they look

## `Terr`, the second one: territories

A byte that is 1, the count of territories, another 1, then per cell the number of its territory in 32 bits, or -1 where nobody can build
(water, mountains). A description of each territory follows.

## `SPSL`: where players start

Its children `SPos` have a position and the number of the player.

## `Wrld` within `Wrld`: what is on the map

A row of `Plyr`, each followed by what belongs to them, starting with nature as player 0:

- `Unit`: id, whose upper five bits are the player that it belongs to, position, 1.0, angle in radians (for walls the direction that they run in, which is the second axis of their models), 1.0, the name of its type in the tables, and 32 unknown bits.
  Its children `UAbD` are the states of its abilities, without names. Pieces of roads, bridges and walls have one of 21 bytes: the length of a bridge in cells, the ids of up to
  four others that they are connected to (`ff ff ff ff` for none), and an unknown byte
- `UtFt`: the size of the map in cells and the count of trees; each has its position in two numbers of 16 bits, of which 128 are a cell,
  the name of its type and three unknown bytes

## What only scenarios have

Names of children are not in them: the parent has a count of 32 bits and the first name, and each other name is in the gap between two children. Those of the
expansion differ in some of this.

- `Plyr`: the player, the civilization (-1 for none) and an unknown byte; the key of the leader's name as a text; a float, always 35; the color in 32 bits; the
  key of the player's name; the name itself as a text, or `ff ff`; whether a computer plays it in 32 bits; 32 unknown bits. In older files, a byte is in the place of the second name. Its child `TeTr` has the player, the epoch from 1, the civilization
  and the epoch again
- `ArLs` with its children `Area`: 0 and a circle (center, radius), or 1 and a rectangle (center, half of both sides, angle)
- `UtNm`, `UDpT`, `TNmT`: a count, then texts with a number each: the names by which the script knows units, the keys of what units are called, and the names of territories
- `GpNm` with children of the same name: groups of units, a count and the number of each unit twice
- `DipM`: for each of 16 x 16 players, what the first is to the second one (0 hostile, 1 neutral, 2 allied) and when that ends, or -1; more follows
- `ShtT` with its children `Shot`, ways of the camera: a float; a byte that says whether it follows a unit, whose name and the distance to it come next; a count of points with a position (3 floats), the
  progress from 0 to 1 and a byte; a byte; a count of what it looks at, with the progress from which on, a kind (1 a direction, 2 a point, 3 a unit, 4 an area), 3 floats, and the name for the last two; a byte; a count of
  times, with the progress, the seconds and a byte. Fading follows
- `CinT` with its children `Cine`, cinematics: a count and the names of their shots
- `EtyM` starts with the path of the library that has the [script](scriptlibs.md), or `NULL`

## Maps of the third game

A `.map` is a ZIP file with two of these files. `<name>_map.map` has the ground in `SMap`, `Terr`:

- 32 bits each: 0, the count of corners per row and of rows, how many small cells there are per cell in each direction (3), then 4, 12, 4, 4 and 12345
- the height of every corner of the small cells as a float
- per small cell: up to four kinds of terrain (one byte each, 63 for none), of which the last is at the bottom; for each of the others a byte whose lower four bits say
  which corners it covers; a brightness for each
- two times four bytes per corner, for light and shadows
- `ed 5f 84 00`, the climate as a text, then the count and names of the kinds of terrain. All their images are parts of one texture, see `TerrainInfo` in
  `db/Terrain/Types/*.xml`
- more that is only for drawing, such as decals

`<name>.data` has everything else in `Wrld`:

- `Terr`: the territories, as in the second game
- `SPMg`: places where something can be built, each with its position first: `PsPl` for towns (the third number behind the position is 3 or 5 where players start, 2 where there is a village), `PsMn` mines,
  `PsQu` quarries, `PsFr` forests, `PsSc` fish
- `Wrld`: `Unit` as in the second game, and `UtFt` with trees, which have another four bytes behind the position
