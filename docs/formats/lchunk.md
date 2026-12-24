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

- `Unit`: id, position, 1.0, angle in radians (for walls the direction that they run in, which is the second axis of their models), 1.0, the name of its type in the tables, and 32 unknown bits
- `UtFt`: the size of the map in cells and the count of trees; each has its position in two numbers of 16 bits, of which 128 are a cell,
  the name of its type and three unknown bytes

Scenarios have many more chunks for objectives and the like, which aren't read. What happens in them is compiled into `scriptlibs/*.dll`.
