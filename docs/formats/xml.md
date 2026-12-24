# XML tables of the third game

Most of `db/**/*.xml` in `zips/db.zip` have the same objects as the DDF tables of the second game (see ddf.md), such as `UnitType` and `UnitModel`,
with one unit per file in `db/units`. Some tables are still DDF.

- Values are attributes or elements with only a text; elements with others in them are blocks.
- `parent` names another object of the same type. An element with `MergeType="Overwrite"` replaces that of the parent instead of adding to it.
- Only the five usual names of characters (`&amp;` and so on) and comments occur, no other features of XML.
