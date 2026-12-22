# Scenarios

`*.scn` in the campaign archives. All numbers are little-endian; integers are unsigned with 32 bits unless noted.

A scenario starts with a briefing: a number, then strings such as the file name, a description, the names of the players and the
date, then settings per player and the texts for the player. It is not known yet how long it is. What follows are chunks up to the
end of the file, so the first one can be found by trying where such a sequence starts. A chunk is

| Size | Contents |
|---|---|
| 4 | 0 |
| 4 | version, 231 in all of the game's campaigns |
| 4 | type |
| 4 | size of the contents |
| | contents, mostly [packed](ssa.md) with the `PK01` header |

The types come in the order 1, 2, 4, 3, 6, 10, 12, 5, 7, 8, 11. Only 4 is known.

## Terrain (type 4)

The map is a rectangle of W x H, measured in diagonals of its square cells: it is rotated by 45 degrees against them, so that it is
upright on the screen, with north at the top. x counts the cells to the southeast and y to the northeast. It has the cells with

- 0 <= x + y <= 2 W and
- -(2 H - 1) <= x - y <= 1

which are N = 2 W H + W + H. They are stored row by row, by y and then by x, both ascending. So are the corners, which are all corners of these
cells: C = N + 2 (W + H) + 1.

| Size | Contents |
|---|---|
| 4, 4 | W and H |
| 4 | 17 |
| 44 N | per cell the height of its lowest corner, a float, then zeros |
| 4, 4 | W and H again |
| 2 N | per cell a byte with its index in [dbterrain](dat.md) and a byte with flags |
| 5 C | per corner its height, a float, and a byte with a shade |
| 16 | not known |

The water is at height 0. The flags follow from the heights: 1 if any corner is below the water, and then 2, 4, 8 and 16 for the
corners (0, 0), (0, 1), (1, 1) and (1, 0) that are not. The shade is in the range that dbterraintype has for a kind of ground, for
example 40 to 47 for grass.
