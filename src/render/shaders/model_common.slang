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
		// light.ShadowMap
		public vkte.BufferHandle shadow_map;
		// whether the alpha that is written tells how much of the pixel is covered
		public uint has_coverage;
	};

	public static const float alpha_threshold = 0.5;

	public struct Varyings
	{
		public float4 position : SV_Position;
		public float3 normal : NORMAL0;
		public float2 uv : TEXCOORD0;
		public nointerpolation float3 player_color : COLOR0;
		public nointerpolation float brightness : COLOR1;
		public float3 world_position : TEXCOORD1;
	};

	// what the shadow map needs
	public struct ShadowVaryings
	{
		public float4 position : SV_Position;
		public float2 uv : TEXCOORD0;
	};

	// a vertex of an instance in the world
	public struct PlacedVertex
	{
		public float3 position;
		public float3 normal;
		public float2 uv;
	};

	public PlacedVertex place_vertex(PushConstants constants, Instance instance, uint vertex_index)
	{
		const vkte.RWBuffer<Vertex> vertices = vkte.get_buffer<Vertex>(constants.vertices);
		const Vertex current = vertices[constants.first_vertex + instance.frame % constants.frame_count * constants.vertex_count + vertex_index];
		const Vertex next = vertices[constants.first_vertex + instance.next_frame % constants.frame_count * constants.vertex_count + vertex_index];
		const float4 position = float4(lerp(current.position, next.position, instance.frame_blend), 1.0);
		const float3 normal = lerp(current.normal, next.normal, instance.frame_blend);
		PlacedVertex vertex;
		vertex.position = float3(dot(instance.transform[0], position), dot(instance.transform[1], position), dot(instance.transform[2], position));
		vertex.normal = float3(dot(instance.transform[0].xyz, normal), dot(instance.transform[1].xyz, normal), dot(instance.transform[2].xyz, normal));
		vertex.uv = lerp(current.uv, next.uv, instance.frame_blend);
		return vertex;
	}
}
