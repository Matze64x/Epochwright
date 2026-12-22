module particle_common;

import vkte;

namespace particle
{
	public struct Particle
	{
		public float3 center;
		// from the center to the edges of its image
		public float3 right;
		public float3 up;
		public float4 color;
		public vkte.ImageHandle image;
		// to the viewer, and how far it is moved there when it is compared with what is in front of it
		public float3 view_direction;
		public float depth_offset;
	};

	public struct PushConstants
	{
		public float4x4 view_projection;
		public vkte.BufferHandle particles;
	};

	public struct Varyings
	{
		public float4 position : SV_Position;
		public float2 uv : TEXCOORD0;
		public nointerpolation float4 color : COLOR0;
		public nointerpolation uint index : TEXCOORD1;
	};
}
