# Music

The music is made for DirectMusic. A piece in `Data/Music` consists of a segment (`.sgt`), which refers to a style (`.sty`) with the
notes and to instruments (`.dls`) made of recorded samples. All of them are RIFF files: chunks of four characters, a size and the
content, padded to an even size. The chunks `RIFF` and `LIST` contain a name of four characters and further chunks. Numbers are
little-endian, texts UTF-16 with a terminating zero.

Times are in ticks, 768 per quarter note. A time signature takes four bytes: beats per bar, the note that is a beat, and how many
grids a beat has, in 16 bits.

## dbmusic

`db/dbmusic.dat` in `data.ssa` lists the pieces: the count, then 196 bytes for each. The first is empty.

| Offset | Contents |
|---|---|
| 0, 4 | number and index |
| 8 | name, 100 bytes with a terminating zero |
| 108 | name of the segment without the extension, 56 bytes |
| 164, 168, 172 | reverb as 32 bit floats: how much faster high frequencies fade, level in decibels, duration in milliseconds |
| 181 | a byte per epoch, all 1 |

## Segment

`RIFF DMSG`. The length is at 4 in `segh`. The rest is in tracks:

- `tetr`: the tempo in quarters per minute, a double at 12
- `cord`, `crdb`: the chord, always a single one. After a size and that many bytes follow the count and the size of the chords, then
  per chord: tones as a bit per semitone, scale likewise, two numbers, root and root of the scale as bytes
- `DMRF`: a reference, whose chunk `file` has the name of the style or of the instruments
- `bins`: the instrument of a channel, 40 bytes

| Offset in `bins` | Contents |
|---|---|
| 0 | instrument: two bytes for the bank, the lowest for the program, the highest bit for drums |
| 24 | channel |
| 28 | flags for which fields are used |
| 32, 33 | pan and volume, 0 to 127 |
| 34 | transposition in semitones, signed 16 bits |

A few channels use instruments of Windows' own collection (`gm.dls`) instead of those that come with the game.

## Style

`RIFF DMST`. `styh` starts with the time signature, then come parts and patterns, which refer to each other by a GUID.

A part (`part`) has a header `prth`: time signature, 32 numbers for the variations, the GUID at 132, the number of bars at 148 and a
mode at 150. Its chunks `note` and `crve` start with the size of their records:

| Offset in a note | Contents |
|---|---|
| 0 | position in grids |
| 4 | a bit for each of the 32 variations that have it |
| 8 | duration in ticks |
| 12 | shift in ticks, signed 16 bits |
| 14 | value, 16 bits |
| 16 | velocity |
| 21 | mode, 16 for that of the part |

If bit 1 of the mode is set, the value consists of four times four bits: octave, tone of the chord, steps up in the scale, and signed
semitones. Octave 5 starts at the MIDI key 48. Otherwise the value is a MIDI key.

| Offset in a curve | Contents |
|---|---|
| 0, 4, 8 | position, variations and duration as above |
| 16 | shift in ticks |
| 18, 20 | first and last value, 16 bits |
| 24 | what it changes: 4 for a controller |
| 25 | shape: 0 linear, 1 instant, 2 exponential, 3 logarithmic, 4 sine |
| 26 | controller, 7 for the volume and 10 for the pan |

A pattern (`pttn`) has a header `ptnh`: time signature, the lowest and highest groove level as bytes, its kind in 16 bits (0 normal, 1
fill, 2 break, 4 introduction, 8 ending) and the number of bars in 16 bits. `UNFO`, `UNAM` is its name. Each `prfc` refers to a part: the
GUID and the channel in 16 bits. A part that is shorter than its pattern repeats.

Groove level 1 is a composed introduction of several minutes. Above, 2 is calm, 3 tense and 4 a battle.

## Instruments

`RIFF DLS `, as specified by the MIDI Association for level 1. Some loops are a sample longer than their wave.
