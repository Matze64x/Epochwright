# ZIP archives of the second and third game

`zips/*.zip`, and `zips_ee2x/*.zip` for the expansion of the second game. They are ordinary ZIP files whose entries are packed with
"deflate" and not encrypted. Files with a version in their name (such as `graphics_120.zip`) are patches: their entries take the place
of those with the same name. Maps of the third game (`maps/*.map`) are ZIP files as well.

| Archive | Contents |
|---|---|
| `db.zip` | tables as text: `.ddf`, `.csv`, `.cfg`, and `.utf8` for what the game says |
| `graphics.zip` | models (`cache/nifcache/*.nifcache`) and animations (`Graphics/**/*.kf`), see `nif.md` |
| `textures.zip` | textures (`cache/texcache/*.texcache`) and the parts of them in player colors (`cache/pcpcache/*.pcpatch`), see `nif.md` |
| `sounds.zip` | MP3 and WAV files |
| `fonts.zip` | images of letters |
