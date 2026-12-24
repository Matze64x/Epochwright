module outline_common;

import vkte;

namespace outline
{
	public struct PushConstants
	{
		// The color of the player whose unit is in a pixel. Alpha is 1 where something is in front of the unit, 0.5 where it can be seen.
		public vkte.ImageHandle mask;
		public int2 size;
		// of the line, in pixels
		public float width;
		// only the tiles are drawn where units can be hidden
		public uint tile_size;
		public uint column_count;
	};
}
