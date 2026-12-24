module terrain_common;

import vkte;

namespace terrain
{
	public static const uint no_terrain = 0xff;
	// PushConstants::flags
	public static const uint has_brightness = 1;
	public static const uint has_corner_terrain = 2;

	public struct Vertex
	{
		public float3 position;
		public float3 normal;
	};

	public struct TextureReference
	{
		public vkte.ImageHandle texture;
		public float2 cell_counts;
	};

	public struct PushConstants
	{
		public float4x4 view_projection;
		public vkte.BufferHandle vertices;
		// per cell of the map's square, its terrain index, or per corner with has_corner_terrain
		public vkte.BufferHandle cells;
		// by terrain index, then the frames of the water
		public vkte.BufferHandle textures;
		public uint map_size;
		public uint first_water_texture;
		// 0 for space, which has stars instead
		public uint water_frame_count;
		public float seconds;
		// per cell, only if there is one
		public vkte.BufferHandle brightness;
		public uint flags;
		// light.ShadowMap
		public vkte.BufferHandle shadow_map;
	};

	// between the middles of the cells around the position
	public float get_brightness(PushConstants constants, float2 map_position)
	{
		if ((constants.flags & has_brightness) == 0) return 1.0;
		const vkte.ROBuffer<float> cells = vkte.get_ro_buffer<float>(constants.brightness);
		const float2 position = map_position - 0.5;
		const int2 first_cell = int2(floor(position));
		const float2 blend = position - floor(position);
		float brightness = 0.0;
		for (int i = 0; i < 4; i++)
		{
			const int2 offset = int2(i & 1, i >> 1);
			const uint2 cell = uint2(clamp(first_cell + offset, 0, int(constants.map_size) - 1));
			const float2 weights = lerp(1.0 - blend, blend, float2(offset));
			brightness += weights.x * weights.y * cells[cell.y * constants.map_size + cell.x];
		}
		return brightness;
	}

	public struct GroundVaryings
	{
		public float4 position : SV_Position;
		public float3 normal : NORMAL0;
		// in cells
		public float2 map_position : TEXCOORD0;
		public float height : TEXCOORD1;
	};

	public struct WaterVaryings
	{
		public float4 position : SV_Position;
		public float2 map_position : TEXCOORD0;
		// negative above the water
		public float depth : TEXCOORD1;
	};
}
