# SSA archives

`Data/data.ssa` and `Data/Campaigns/*.ssa`. All numbers are little-endian 32 bit unsigned integers. A string is its length
including a terminating zero, then its Windows-1252 characters.

| Part | Contents |
|---|---|
| Header | `rass`, major version 1, minor version 0, byte size of the directory |
| Directory | one entry after another until its byte size is used up |
| Properties | their count, then a name and a value string each |
| Data | the entries' contents, without gaps up to the end of the file |

A directory entry is a name string (with backslashes), the offset of its first byte in the file, the offset of its last
byte, and its byte size. Names are unique, regardless of case.

`data.ssa` has the property `Timestamp`. Campaigns have six, among them the author, background image and description.

## Packed entries

An entry that starts with `PK01` is packed: `PK01`, the unpacked byte size, zero, then the packed data. Others are stored
as they are.

The packed data is what PKWARE's Data Compression Library calls "implode" (not the ZIP method of that name). The game's
files all use uncoded literals and the 4 KiB dictionary (header bytes 0 and 6).

- Byte 0 tells whether literals are plain bytes (0) or Huffman coded (1), byte 1 is the number of low distance bits: 4, 5
  or 6. A bit stream follows, lowest bit first.
- A 0 bit introduces a literal, a 1 bit a match: a length code, its extra bits, a distance code, and the low distance bits
  (always 2 for matches of length 2). Length 519 ends the data.
- The three Huffman codes are fixed and canonical, with inverted bits.

## The expansion

Its `data.ssa` only has what is new or changed. Its files take the place of those of the original with the same name, and all others are
still needed.
