module terrain_common;

import vkte;

namespace terrain
{
	public static const uint no_terrain = 0xff;
	public static const float3 light_direction = normalize(float3(0.4, -0.6, 0.8));
	public static const float ambient = 0.45;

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
		// per cell of the map's square, its terrain index
		public vkte.BufferHandle cells;
		// by terrain index, then the frames of the water
		public vkte.BufferHandle textures;
		public uint map_size;
		public uint first_water_texture;
		public uint water_frame_count;
		public float seconds;
	};

	public struct GroundVaryings
	{
		public float4 position : SV_Position;
		public float3 normal : NORMAL0;
		// in cells
		public float2 map_position : TEXCOORD0;
	};

	public struct WaterVaryings
	{
		public float4 position : SV_Position;
		public float2 map_position : TEXCOORD0;
		// negative above the water
		public float depth : TEXCOORD1;
	};
}
