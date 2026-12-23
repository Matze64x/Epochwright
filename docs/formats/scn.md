# Scenarios

`*.scn` in the campaign archives. All numbers are little-endian; integers are unsigned with 32 bits unless noted.

A scenario starts with a briefing: a number, then strings such as the file name, a description, the names of the players and the
date, then settings per player and the texts for the player. It is not known yet how long it is. What follows are chunks up to the
end of the file, so the first one can be found by trying where such a sequence starts. A chunk is

| Size | Contents |
|---|---|
| 4 | 0 |
| 4 | version: 231 in all of the original's campaigns, 248 to 250 in most of the expansion's, which are the same otherwise |
| 4 | type |
| 4 | size of the contents |
| | contents, mostly [packed](ssa.md) with the `PK01` header |

The types come in the order 1, 2, 4, 3, 6, 10, 12, 5, 7, 8, 11. Type 4 is the terrain and 5 the players with their objects. Type 6
is the script of the mission. The others are not known.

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

The water is at height 0, and a height of 1 is as long as a cell. The flags follow from the heights: 1 if any corner is below the water, and then 2, 4, 8 and 16 for the
corners (0, 0), (0, 1), (1, 1) and (1, 0) that are not. The shade is in the range that dbterraintype has for a kind of ground, for
example 40 to 47 for grass.

## Players and objects (type 5)

One section per player with everything about them, of about 49 KB plus their objects. Most of it is not known. The first
player is nature, called "World". After a player's name, a text with its length including the terminating zero, come

| Size | Contents |
|---|---|
| 4 | how many objects the player has |
| 4 | not known |
| | the objects |

For nature, the objects follow one another and the count is exact. For the others it is a few higher than what can be found on the
map. An object starts with

| Offset | Size | Contents |
|---|---|---|
| 0 | 4 | object, the number in [dbobjects](dat.md) |
| 4 | 1, 1 | 1, then 0 or 1 |
| 6 | 4, 4 | its cell: the position in its row of the map's square and the row, both counted from 0. The square has W + H cells per side, and x and y from above are at x + H - 1 and y |
| 14 | 4 | number of this very object, with its player in the highest byte; nature is 0 |
| 18 | 2, 1 | 0, then 0 or 1 |
| 21 | 4 | resource that it holds, as in dbobjects, or 0 |
| 25 | 4 | 1, a float |
| 29 | 4 | how much of the resource is left |
| 33 | 4 | 0 |

Plants and resources end here, sometimes after 4 more bytes. All others have

| Offset | Size | Contents |
|---|---|---|
| 45 | 4 | number C of objects inside it, as with transports and airports |
| 49 | 4 C | their numbers, as at offset 14 |
| 49 + 4 C | 4 | number P of points on the way that it is moving on |
| 53 + 4 C | 20 P | the points, each with x and y as floats and three more numbers |
| 65 + 4 C + 20 P | 64 | transform of the model, a matrix of 4 x 4 floats, row by row. Its last column is the position in cells and the height; the last row is 0, 0, 0, 1 |
| 222 + 4 C + 20 P | 4 | which alternative look of [dbgraphics](dat.md) it has. If that has no model, the usual one is used |

and further contents of varying size, at least 561 bytes in all. As they are not known, objects can only be found by searching for
what looks like the start of one.

Walls use the looks 9 (straight), 10 (diagonal), 6 (corner) and 11 (a tower where segments meet). A gate takes up several cells, of
which those in the middle have look 11, an invisible model. Units have 7 or 8, for which they have no model.

An object with -10000 as both coordinates of its cell isn't on the map, but is counted. Some of them are inside of another one.

### What the players start with

The part of a player starts with its number, its color as three floats, and its name. After its objects and much that is not known come

| Size | Contents |
|---|---|
| 1 | 1 |
| 4 | number of epochs: 14, or 15 in the expansion |
| 4 | not known |
| 4 | number N of technologies; those that are as usual are missing |
| 7 N | the technologies: the number in the [tech tree](dat.md), then three flags: it is done, it is outdated, it is forbidden |
| 72 or 76 | not known; the larger size is that of the expansion |
| 4 | 7 |
| 28 | the resources: 0, 0, food, wood, stone, gold, iron |

The player's epoch is the technology for it that is done. Somewhere after that is how the player sees the 17 others, each as 0 for an ally or 1 for an enemy
in 4 bytes, and a byte that is always 1.

## Script (type 6)

Lists that start with their count, one after the other: triggers, conditions, effects, selectors, areas, and two that are always empty. Texts have
their length before them, including the terminating zero. Entries refer to each other by their position: conditions, effects and selectors are counted from
1 (0 is none), triggers from 0, and areas from 2 (1 is the whole map). Most entries have a number of their own as well, which nothing uses. After the lists come
7 numbers and 7 texts: an empty one, hints, the history behind the mission, a movie (always `<NONE>`), the sound file and the text of the introduction, and the
picture behind it.

`src/formats/scenario_script.cpp` has the order of the fields. What they mean:

- **Trigger**: whether it is on at the start, whether it can fire again, and for how many seconds its conditions have to be met. Each condition can be negated and is
  linked to the next one by 1 (and) or 2 (or). Each effect has a delay in seconds.
- **Condition**: 1 objects exist that match a selector, 2 a player's attribute compared with a number, 3 a player has a technology or epoch, 4 another trigger is on or has
  fired, 5 a player is an ally or an enemy of another one, 6 time since the start or time of the day, 7 the player has written a certain text.
- **Selector**: which objects are meant, either certain ones by the number that they have in type 5, or by owner, family and kind. They can be
  narrowed down by area, closeness to other objects, an attribute, who sees them, what they do, whether they are selected, and by another selector. It matches if there are at least and at most
  so many of them.
- **Effect**: 1 does something with objects, 2 with a player, 3 with other triggers, 4 shows or plays something, 5 concerns the whole game, 6 tells a computer player what to do. Each has
  its own list of actions, which are in the order of the enumerations in `scenario_script.hpp`.
- **Area**: a rectangle of cells, or all of the land or water around a cell.

Players are 0 for nature, 3 for the human, 4 for all computer players, 5 for anybody, and from 7 on the players from 1 on.

The numbers of a unit's attributes include 0 hit points in percent, 2 to 6 what can be gathered from it (stone, gold, wood, food, iron), 7 flight time, 8 passengers, 9 garrison, 13 size in percent,
14 power, 16 whether it is complete, 17 to 19 variables that only scripts use, 49 attack, 51 altitude, 52 sight and 60 speed. Those that change a whole kind of units are 27 attack,
33 hit points, 36 range, 37 sight and 38 speed, among others. A player's attributes include 1 all resources, 2 to 6 one of them in the order above, 7 population, 8 its limit, 9 number
of units, 11 to 20 variables, 22, 24, 28 and 30 what was given as tribute (food, wood, gold, iron), 43 number of soldiers, 44 of citizens, and 48 any of the resources.
