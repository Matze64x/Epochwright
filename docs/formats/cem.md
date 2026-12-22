# CEM models

`models/*.cem` in `data.ssa`. All numbers are little-endian; integers are unsigned with 32 bits unless noted, the others are
32 bit floats. Strings are as in [SSA archives](ssa.md): a length including the terminating zero, then the characters.

719 models have version 2.0, which is described first. 11 have [version 1.3](#version-13), whose layout differs.

1. `SSMF`, then the version as two 16 bit numbers
2. Counts: triangles, vertices, attachment points, materials, frames, parts, levels of detail
3. Name (a string) and center (3 floats)
4. Per level of detail, from fine to coarse: its triangle count, then three vertex indices per triangle.
   They count from the first vertex of the material that the triangle belongs to.
5. Per material:
   - name, either empty or `player color`
   - texture index: which image of the texture is used, see [SST](sst.md)
   - per level of detail, the first triangle and the triangle count
   - first vertex and vertex count
   - texture name
6. Per attachment point: its name
7. Per frame:
   - radius
   - per vertex: position (3), normal (3, not always of unit length), texture coordinates (2)
   - per attachment point: position (3)
   - a 4x4 matrix, row by row: where a part is in the model that it belongs to. It is the identity for whole models.
   - lower and upper bound (3 each)
8. The parts, each a complete model with its own header

A `player color` material is tinted in the owner's color; its texture is mostly gray there. Alpha cuts out shapes.

Models are animated by replacing all vertices, so each file is one animation. The height is the third coordinate. Names carry
meaning: an attachment point `light_<r>_<g>_<b>_...` is a blinking light, `attack` the place that shots come from, and a
part `orbital_cw_375_1` turns on its own, here clockwise by 375 degrees per second (`ccw` is the other way), around its third axis.

Three models end with 12 or 24 more bytes, which repeat their bounds.

## Version 1.3

The same contents, stored differently. A triangle's corners refer to a list of corners, each a point with a normal, and those
refer to the points.

1. `SSMF`, then the version as two 16 bit numbers
2. Counts: frames, materials, points, triangles, selections, corners, attachment points, parts
3. Name (a string) and center (3 floats)
4. A byte that is always 0
5. Per point: the earlier point that it merges with to show less detail
6. Per triangle, three times 40 bytes: corner, texture coordinates (2 floats), then 7 floats that are the same for the whole model.
   The same corner can have different texture coordinates in different triangles.
7. Per selection: its name, a count and as many triangles. `player color` is what is tinted; the only other one is a `staff`.
8. Per material: a count and as many triangles, a byte that tells whether it has a texture, and if so the texture's name and a 2.
   Every triangle belongs to one material.
9. Per corner: its point, and a number that is the same for the whole model
10. Per attachment point: its name
11. Per frame:
    - radius
    - per point: position (3)
    - per corner: a packed normal, 16 bits
    - attachment points, matrix and bounds as in version 2.0
12. The parts, each a complete model with its own header

A packed normal is one of 41 x 41 directions on each side of a cube: `second + 41 * (side + 6 * first)`. The sides are -x, -y, -z,
+x, +y, +z. `first` and `second` go from 0 to 40 for -1 to 1, and are the other two coordinates in the order x, y, z.

The texture index is not stored. It is the position of the material: `bld_towncenter_10` has the same two materials as the version 2.0
model `bld_capital_10`, which has them in the same order.
