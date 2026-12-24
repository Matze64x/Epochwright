# DDF tables of the second game

`db/**/*.ddf` in `zips/db.zip` are text with `//`, `#` and `/* */` comments. The expansion has a complete set of its own in
`zips_ee2x/EE2X_db.zip`, below `EE2X_db/`.

A file is a row of objects, each with a type, usually a name, and a block:

```
UnitModel Stable
{
	Parent = BaseBuilding
	DefaultModel = bld_stable2.NIF
	ChildNames = [ LargeGlow UnderStable ]
	UIRenderingParams { scale = 1.15 lightDiffuse = [50 50 45 255] }
}
```

- A value is a word, a number, a text in quotes, a list in square brackets, flags in parentheses with `|` between them, or a block. A block
  may have a type before it, as in `abilities = [ LOS { range = 0 } ]`, and doesn't need the `=`.
- Commas, semicolons and line breaks only separate. Names don't depend on case.
- `parent` names another object of the same type, from which everything is taken that the object doesn't have itself.

`UnitType` is what a unit can do, `UnitModel` how it looks: `DefaultModel` is a model, and `States` lists the animations, such as
`{ StateName = Walk AnimName = sh_faucow_walk01.kf AnimSpeedScale = 2.25 }`. The files that count are listed in `db/dbunitfiles.cfg`.
