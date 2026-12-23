# DAT tables

`db/*.dat` in `data.ssa`. Numbers are little-endian with 32 bits. Most tables are a count followed by that many records of the
same size, without any description of their columns. The columns are being worked out one table at a time.

## The expansion

The tables of The Art of Conquest have the same columns at the same places. Some records are longer, by columns at their end that
aren't known yet:

| Table | Original | Expansion |
|---|---|---|
| dbobjects | 1948 | 1960 |
| dbtechtree, before the count | 264 | 268 |
| dbeffects | 68 | 88 |
| dbcivilization | 416 | 600: 23 more bonuses, which are the powers of civilizations |

Column 244 of dbtechtree is one of the new ones, with a flag in each of its bytes. If the second is 1, it is only there for
scenarios. dbcivpowers is new and has the 23 powers in records of 152 bytes: the name in 100 bytes, at offset 104 its position in the
bonuses of dbcivilization, counted from 1, and at 116 the number of a tech, or -1. A civilization with the power has done that from the
start: its event replaces units by their better versions, and other techs need it.

In dbgraphics, dbbuttons and dbterrain, the paths of textures end with `.sst`, also if the file is a `.tga`.

## dbgraphics

What objects look like. The count, then per entry 33 texts, each a length followed by as many characters without a
terminator, and 716 bytes of fields:

| Text | Contents |
|---|---|
| 0 | name |
| 1, 2 | model and texture |
| 3 to 30 | 14 alternative looks, each a texture and then a model |
| 31 | always empty |
| 32 | shadow texture |

Citizens use the alternative looks for their tasks: 3 hunts, 5 builds, 7 carries, 9 chops, 15 farms, 21 mines. Texts 11 and
13 are the texture of the dead object, 17 to 29 also parts of the user interface.

The fields start with the name again in 100 bytes, then a number, then the entry's index in the table, which `dbobjects` refers
to. The animations follow in records of 40 bytes, as a model has the frames of all of them one after another:

| Offset | Animation |
|---|---|
| 120 | attack |
| 160 | walking |
| 200, 240 | two for standing around |
| 280 | death |
| 368 to 608 | citizens: hunting, mining, foraging, farming, chopping, building, carrying |

| Offset in a record | Contents |
|---|---|
| 4, 8 | first and last frame |
| 12 | milliseconds per frame |
| 16 | 1 if it repeats |
| 20 | the longest pause until it repeats, in milliseconds |
| 24 | the frame at which something happens, such as a blow that hits |
| 32 | its sound, as a number in dbsounds; 152 is that of the attack |

The working citizens use the frames of the alternative look for that task, only foraging those of the usual one. Death ends with the
frame that lies on the ground. Trees and other plants have no animation here, but two frames between which they sway. The rest is not
known yet.

The number at the end of a model's name is the epoch from which on it is used, counted from 1. Buildings and citizens have an entry
for each of theirs, such as `bld_barracks_03` and `bld_barracks_05`; `dbobjects` only refers to one of them.

## dbobjects

Units, buildings and everything else that can be on the map: 724 records of 1948 bytes, 612 of them in use. These columns
are confirmed: by the logs of the developers' own converter, which are in the archive as `db/converteroutput.log` and
`db/converterverification.log`, by the other tables, or by comparing groups of units:

| Offset | Contents |
|---|---|
| 0 | name, 100 bytes with a terminating zero |
| 104 | index in dbfamily |
| 116 | object number, unique |
| 120 | hit points |
| 132 | attack range in map tiles, a 32 bit float; 0.5 for hand-to-hand fighters |
| 136 | sight in map tiles, a float |
| 140 | seconds between two attacks, a float |
| 144 | how far around the target others are hit as well, a float |
| 148 | speed, a float |
| 156 | how fast it turns in radians per second, a float; the values are round numbers of degrees |
| 172 | how many seconds a plane can stay in the air; 0 for helicopters and all others |
| 188 | weapon type: 0 shock, 1 arrow, 2 pierce, 3 gun, 4 laser, 5 missile; -1 for projectiles |
| 192 | damage of an attack |
| 196 | armor against each weapon type, six numbers |
| 220 | object number of what it shoots, such as an arrow; 0 for nothing |
| 224 | attack class, the column in dbfamily; -1 for none |
| 232 | scale of the model, a float; models are stored between -1 and 1, and the transforms in scenarios don't scale |
| 236 | name of the unit AI script, 64 bytes with a terminating zero |
| 300 | index in dbgraphics; -1 for none |
| 336 | numbers in dbsounds: creation, two for orders, two for selecting it, and death; -1 for none |
| 404 | size in map tiles, which are the cells of the [terrain](scn.md) |
| 408 | resource: 2 food, 3 wood, 4 stone, 5 gold, 6 iron; 0 for none |
| 412 | how much of it there is, a float. Buildings that only accept a resource have 0, and those that accept all have resource 1 |
| 428 | population |
| 432 | how many units fit into it |
| 468 | how many cells above the ground it flies, a float; for submarines, how deep they dive |
| 472 | its name for the player, a string resource of `Language.dll` |
| 516 | radius for collisions, a float |
| 568 | index in dbupgrade; 0 for none |
| 576 | how much energy comes back in a second, a float |
| 752 | number of its effect in dbareaeffect; 0 for none |
| 880 | sum of the costs in the tech tree |
| 888 | number in the tech tree |
| 904 | how much energy it has for its powers, see dbcalamity; 0 for most |
| 1148 | numbers in the tech tree of what it offers, such as its powers |

Offset 108 is a class such as "archer" or "bomber", and 112 roughly the epoch, counted from 1; it differs from the tech tree's
for some objects.

## dbfamily and dbweapontohit

How much of its damage an attack does, in percent. Both tables have a record per kind of defender: the name in 100 bytes, a
number that nothing known refers to, the record's index, then a percentage per kind of attacker.

- `dbfamily` has 55 families and 68 percentages, of which the first 60 are in use. The attacker's column is its attack class
  from `dbobjects`, not its family. 0 means that it can't attack them at all: only a few classes have a value for aircraft or
  submarines, and that of fishing boats has only one for fish.
- `dbweapontohit` has the six weapon types on both sides. Shock takes 150 % from pierce, pierce from arrow and arrow from shock;
  all others are 100 %.

How the two percentages and the armor are combined is not known yet.

## dbtechtree

What can be built, trained or researched, one list per epoch until the end of the file. A list is a count, a record for advancing to
the epoch, which is not counted, and then that many others. Most records are unused and have no name. A record has 264 bytes of
fields, then a count and as many object numbers:

| Offset | Contents |
|---|---|
| 0 | name, 100 bytes with a terminating zero |
| 104 | tech number |
| 108, 112 | first and last epoch in which it is available |
| 116 | position in dbevents of what happens when it is done; 0 or -1 for nothing |
| 124 | cost in wood |
| 128 | cost in stone |
| 136 | cost in gold |
| 144 | cost in iron |
| 148 | cost in food |
| 152 | time to build, train or research it in milliseconds |
| 156 | number of the tech that has to be done before; 0 or -1 for none |
| 172 | object number of what it creates, if it creates something |
| 176 | number of the button in dbbuttons, which has it at offset 204 |
| 184 | what it does in the player's language, a string resource of `Language.dll`, for research |
| 188 | kind; 5 is a power that units have, which are its producers then |
| 204 | for powers, their number in dbcalamity |
| 264 | count and object numbers of those that offer it, such as the barracks for its soldiers |

The name, tech number, epochs, button and producers of all 652 techs in the converter's log agree with this.

## dbbuttons

The buttons of the game's command panel, 1309 records of 224 bytes:

| Offset | Contents |
|---|---|
| 0 | name, 100 bytes with a terminating zero |
| 100 | path of the icon, 100 bytes with a terminating zero |
| 204 | button number |
| 216 | position in the panel, or -1 if it is not shown |

## dbcolortable

69 records of 168 bytes: the name in 100 bytes, the color's number, the record's index, then red, green and blue as floats from 0 to 1.
More colors follow, which are not known yet. The first 16 colors are those of the players.

## dbstartingresources

6 records of 132 bytes: the name in 100 bytes, a number, the record's index and a string resource, then what each player starts with in
an order that is only assumed: food, wood, gold, stone and iron. "Standard - Low" has 500, 400, 630, 0 and 0.

## dbupgrade

How units can be improved: records of 240 bytes with the name in 100 bytes and two rows of 32 bit floats, at 100 and 156. The first
has what a level adds, as a part of the original value, and the second what it costs, as a multiple of the unit's costs. Both are in
the order attack, hit points, speed, range and the armor against each weapon type; what follows isn't known yet.

## dbcalamity

What prophets, heroes and some of the late machines do with their energy: records of 236 bytes. Many of them aren't used, and what the numbers
from 148 to 200 mean differs between them.

| Offset | Contents |
|---|---|
| 0 | name, 100 bytes with a terminating zero |
| 100 | radius in map tiles, a float |
| 104 | how likely a disease goes on to others, a float from 0 to 1 |
| 120 | how far away its victims are, a float, for what happens around whoever does it |
| 128 | its number |
| 140 | how long it lasts, in milliseconds |
| 176 | object that appears, such as the storm |
| 212 | number in dbsounds; -1 for none |
| 220 | the energy that it needs |
| 224 | whom it is for, the number of a set in dbunitset |
| 228 | its name, a string resource of `Language.dll` |

The volcano's object has a placeholder as its model; the real one is `models/sfx_volcano_00`, to which nothing refers.

## dbareaeffect

What buildings and units do to those around them: records of 188 bytes.

| Offset | Contents |
|---|---|
| 0 | name, 100 bytes with a terminating zero |
| 104 | the number that `dbobjects` refers to |
| 108 | kind: 1 healing, 3 protection by a temple, 4 by a university, 5 morale of a town, 6 of a hero |
| 140 | how much it heals |
| 156 | range in map tiles, a 32 bit float |

## dbsounds

The count, then per sound a text with the path in the archive (its length, then the characters), the name in 100 bytes and eight
numbers. The second is the one that other tables refer to, the sixth is 1 for sounds that repeat, and the seventh is the volume, up
to about 50. All sounds have 8 bits, one channel and 22,050 Hz, except for three MP3 files.

## dbevents and dbeffects

What happens when a player reaches an epoch or finishes research. An entry of dbevents, which has no count, is a name in 100 bytes, a
number, a count, and as many numbers of effects. Those of the epochs are named "Epoch Stone" and so on.

dbeffects has no count either. Its 2,000 records are 17 numbers, of which 1 is the effect's number (0 if it isn't in use), 5 an object and
8 what happens to that:

| Kind | Meaning |
|---|---|
| 1 | has the button with the number 13 |
| 2 | an attribute of it changes, see below |
| 6 | looks like the entry of dbgraphics at position 9 |
| 15, 20 | its two sounds for orders are the sound 12 |
| 18, 21 | its two sounds for selecting it are the sound 12 |
| 8, 9 | the tech 10 becomes available or isn't anymore |
| 17 | its death sounds like the sound 12 |
| 19 | is replaced by the object 6, in upgrades also what exists already |

In kind 6, field 9 is the position in the table. The other kinds aren't known yet.

Kind 2 adds the float in field 3 to the attribute in field 11, and the float in field 4 as a part of its usual value. If field 7 is neither
0 nor -1, it is the number of a set in dbunitset that all of this is for instead of an object. The descriptions of the research tell
what the attributes are:

| Attribute | Meaning |
|---|---|
| 1, 3, 4, 6, 9 | attack, range, line of sight, hit points, speed |
| 23 | population limit |
| 26 to 29 | time to get wood, stone, gold, iron |
| 31, 32, 33 | time for hunting, foraging, farming |
| 36, 37 | priests convert priests, buildings |
| 38 | what is lost of a tribute |
| 40 | its area effect is the one with the number in field 14 |
| 41 | how fast priests recover; the 1 means 20 percent |

## dbunitset, dbcivilization, dbpremadecivs and the .civ files

dbunitset has lists of objects. A record of 184 bytes is a name in 100 bytes and 21 numbers: 1 is the set's number, 2 to 9 are positions in
dbfamily whose objects belong to it (0 for none), 10 to 17 the ids of further objects (-1 for none) and 18 the number of a set that
continues it. The others aren't known.

dbcivilization has the bonuses that a civilization can buy for a group of units, in records of 416 bytes: at 108 the name's text (0 for unused
records), at 116 the number of a set of units, and from 120 on 37 pairs of floats, the amount and the price. An amount of 0.2 is 20 percent,
and a civilization can spend 1. The names of the pairs are the texts from 29717 on:

| Pair | Bonus |
|---|---|
| 0 to 7 | attack, hit points, rate of fire, armor, range, speed, flight time, area damage |
| 8 to 13 | hunting and foraging, woodcutting, gold, farming, stone, iron |
| 14, 22 | less time to build, lower costs |
| 15 | resistance to conversion |
| 16 | fishing |
| 19 | combat on mountains |
| 20 | population limit |

dbpremadecivs lists the game's own civilizations in records of 120 bytes: their number at 0, the text of their name at 112 and that of the epochs
they are meant for at 116. What they have is in `civilizations/*.civ`: the length of the name and the name without a terminator, a count, and
as many numbers. Such a number is the position in dbcivilization, without the unused records, times 64 plus the pair, counted from 1.

## dbmusic

See [music.md](music.md).

## dbterrain

What the ground looks like. The count, then per entry the path of its texture, as a length and as many characters without a
terminator, and 204 bytes:

| Offset | Contents |
|---|---|
| 0 | name, 100 bytes with a terminating zero |
| 100 | terrain number |
| 104 | the entry's index, or -1 if it is not in use |
| 112 | its name for the player, a string resource of `Language.dll` |
| 124, 128 | how many textures there are in each direction |

Its textures together make up a larger one that covers a cell with each and repeats. The files have a number after the path, row by
row from the bottom: `textures\BaseGrass_1` with 2 x 2 stands for `textures/basegrass_1_1.sst` to `textures/basegrass_1_4.sst`.
The 16 of the ocean are the frames of an animation instead.
