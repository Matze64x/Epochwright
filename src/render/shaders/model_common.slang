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
		public float3 tint;
		public float turret_angle;
		public float door_opening;
	};

	public struct PushConstants
	{
		public float4x4 view_projection;
		public vkte.BufferHandle vertices;
		public vkte.ImageHandle texture;
		public vkte.BufferHandle instances;
		// the animation frames follow one another; the vertex before them tells how all of it turns
		public uint first_vertex;
		public uint vertex_count;
		public uint frame_count;
		public uint flags;
		public float3 player_color;
		// light.ShadowMap
		public vkte.BufferHandle shadow_map;
		public float seconds;
	};

	public static const float alpha_threshold = 0.5;
	// PushConstants::flags
	public static const uint has_player_color = 1;
	// the alpha that is written tells how much of the pixel is covered
	public static const uint has_coverage = 2;
	public static const uint is_submerged = 4;
	// something is in front of it
	public static const uint is_hidden = 8;
	// the texture's alpha has how much of the player's color is added, from 1 for nothing to 0.5 for all of it
	public static const uint has_player_mask = 16;

	// how opaque a pixel is
	public float get_opacity(uint flags, float alpha)
	{
		return (flags & has_player_mask) != 0 ? saturate(alpha * 2.0) : alpha;
	}

	float3 turn(float3 v, float3 axis, float angle)
	{
		return v * cos(angle) + cross(axis, v) * sin(angle) + axis * dot(axis, v) * (1.0 - cos(angle));
	}

	public struct Varyings
	{
		public float4 position : SV_Position;
		public float3 normal : NORMAL0;
		public float2 uv : TEXCOORD0;
		public nointerpolation float3 player_color : COLOR0;
		public nointerpolation float3 brightness : COLOR1;
		public float3 world_position : TEXCOORD1;
	};

	// what the shadow map needs
	public struct ShadowVaryings
	{
		public float4 position : SV_Position;
		public float2 uv : TEXCOORD0;
	};

	// what the mask for the outlines needs
	public struct MaskVaryings
	{
		public float4 position : SV_Position;
		public float2 uv : TEXCOORD0;
		public nointerpolation float3 player_color : COLOR0;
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
		float3 local_position = current.position;
		float3 normal = current.normal;
		float2 uv = current.uv;
		// most things stand still
		if (constants.frame_count > 1 && instance.frame_blend > 0.0)
		{
			const Vertex next = vertices[constants.first_vertex + instance.next_frame % constants.frame_count * constants.vertex_count + vertex_index];
			local_position = lerp(local_position, next.position, instance.frame_blend);
			normal = lerp(normal, next.normal, instance.frame_blend);
			uv = lerp(uv, next.uv, instance.frame_blend);
		}
		// a point on the axis, its direction, and the radians per second or whether it is a part of a turret (1) or a door (-1).
		// That of a door has how far it is moved back while it is closed and open, and from where on it can't be seen in its tower.
		const Vertex axis = vertices[constants.first_vertex - 1];
		if (axis.uv.y < 0.0) local_position.y = max(local_position.y - lerp(axis.position.x, axis.position.y, instance.door_opening), axis.position.z);
		else if (axis.uv.x != 0.0 || axis.uv.y != 0.0)
		{
			const float angle = axis.uv.x * constants.seconds + axis.uv.y * instance.turret_angle;
			local_position = axis.position + turn(local_position - axis.position, axis.normal, angle);
			normal = turn(normal, axis.normal, angle);
		}
		const float4 position = float4(local_position, 1.0);
		PlacedVertex vertex;
		vertex.position = float3(dot(instance.transform[0], position), dot(instance.transform[1], position), dot(instance.transform[2], position));
		vertex.normal = float3(dot(instance.transform[0].xyz, normal), dot(instance.transform[1].xyz, normal), dot(instance.transform[2].xyz, normal));
		vertex.uv = uv;
		return vertex;
	}
}
