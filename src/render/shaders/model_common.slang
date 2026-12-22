module model_common;

import vkte;

namespace model
{
	public struct Vertex
	{
		public float3 position;
		public float3 normal;
		public float2 uv;
	};

	public struct PushConstants
	{
		public float4x4 view_projection;
		public vkte.BufferHandle vertices;
		public vkte.ImageHandle texture;
		// the two animation frames between which frame_blend interpolates
		public uint first_vertex;
		public uint next_first_vertex;
		public float frame_blend;
		public uint has_player_color;
		public float3 player_color;
	};

	public struct Varyings
	{
		public float4 position : SV_Position;
		public float3 normal : NORMAL0;
		public float2 uv : TEXCOORD0;
	};
}
