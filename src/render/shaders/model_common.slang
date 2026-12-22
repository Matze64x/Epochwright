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

	public struct Instance
	{
		// the rows of a matrix, of which the fourth is always the same
		public float4 transform[3];
		public float3 player_color;
		// the pose, between two frames
		public uint frame;
		public uint next_frame;
		public float frame_blend;
		public float brightness;
	};

	public struct PushConstants
	{
		public float4x4 view_projection;
		public vkte.BufferHandle vertices;
		public vkte.ImageHandle texture;
		public vkte.BufferHandle instances;
		// the animation frames follow one another
		public uint first_vertex;
		public uint vertex_count;
		public uint frame_count;
		public uint has_player_color;
		public float3 player_color;
	};

	public struct Varyings
	{
		public float4 position : SV_Position;
		public float3 normal : NORMAL0;
		public float2 uv : TEXCOORD0;
		public nointerpolation float3 player_color : COLOR0;
		public nointerpolation float brightness : COLOR1;
	};
}
