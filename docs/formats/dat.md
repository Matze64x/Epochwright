# DAT tables

`db/*.dat` in `data.ssa`. Numbers are little-endian with 32 bits. Most tables are a count followed by that many records of the
same size, without any description of their columns. The columns are being worked out one table at a time.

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

The fields start with the name again in 100 bytes, then the number that other tables use for the entry. The rest is not
known yet.

## dbobjects

Units, buildings and everything else that can be on the map: 724 records of 1948 bytes, 612 of them in use. These columns
are confirmed, mostly by the logs of the developers' own converter, which are in the archive as `db/converteroutput.log`
and `db/converterverification.log`:

| Offset | Contents |
|---|---|
| 0 | name, 100 bytes with a terminating zero |
| 116 | object number, unique |
| 236 | name of the unit AI script, 100 bytes with a terminating zero |
| 404 | size in map tiles |
| 516 | radius for collisions, a 32 bit float |
| 888 | number in the tech tree |
