# SST textures

`textures/*.sst` in `data.ssa`. All numbers are little-endian and unsigned.

| Size | Contents |
|---|---|
| 1 | 0 |
| 1 | number of mip levels |
| 4 | number of images |
| 4, 4 | width and height of the largest level |

Then follow the images: for every level, starting with the largest, one after another. Each level has half the size of the one
before. An image is a zero byte and a complete TGA file of the simplest kind: no identification, no color map, image type
2, rows from bottom to top, pixels as blue, green, red and, with 32 bits, alpha (descriptor 8). Two textures mix images
with 24 and 32 bits.

Several images are either the frames of an animation or the textures of a model with several materials, which refer to them by their
position. A few models refer to more images than there are.

Most textures have a single level, so mip levels have to be generated.

## TGA files

The expansion also has most of its new textures as `textures/*.tga`, in the same kind of TGA file. A few have their rows from top to
bottom (32 added to the descriptor), and some have something after the pixels.

## Mouse pointers

`textures/* pointer.tga` are such TGA files on their own, with 32 x 32 pixels. Those with 24 bits are transparent where they are purely
blue. They point with the upper left corner, except for the crosses.
