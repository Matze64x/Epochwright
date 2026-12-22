# CEM models

`models/*.cem` in `data.ssa`. All numbers are little-endian; integers are unsigned with 32 bits unless noted, the others are
32 bit floats. Strings are as in [SSA archives](ssa.md): a length including the terminating zero, then the characters.

719 models have version 2.0, which is described here. 11 have version 1.3, whose layout differs and is not supported yet.

1. `SSMF`, then the version as two 16 bit numbers
2. Counts: triangles, vertices, attachment points, materials, frames, parts, levels of detail
3. Name (a string) and center (3 floats)
4. Per level of detail, from fine to coarse: its triangle count, then three vertex indices per triangle.
   They count from the first vertex of the material that the triangle belongs to.
5. Per material:
   - name, either empty or `player color`
   - texture index
   - per level of detail, the first triangle and the triangle count
   - first vertex and vertex count
   - texture name
6. Per attachment point: its name
7. Per frame:
   - radius
   - per vertex: position (3), normal (3, not always of unit length), texture coordinates (2)
   - per attachment point: position (3)
   - a 4x4 matrix, mostly the identity
   - lower and upper bound (3 each)
8. The parts, each a complete model with its own header

A `player color` material is tinted in the owner's color; its texture is mostly gray there. Alpha cuts out shapes.

Models are animated by replacing all vertices, so each file is one animation. The height is the third coordinate. Names carry
meaning: an attachment point `light_<r>_<g>_<b>_...` is a blinking light, `attack` the place that shots come from, and a
part `orbital_cw_...` turns on its own.

Three models end with 12 or 24 more bytes, which repeat their bounds.
