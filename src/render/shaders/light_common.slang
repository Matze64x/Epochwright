module light_common;

import vkte;

namespace light
{
	// to the sun, as in shadow_map.cpp
	public static const float3 direction = normalize(float3(-0.25, -0.6, 0.8));
	public static const float ambient = 0.45;

	public struct ShadowMap
	{
		// the rows of the matrix that leads into it
		public float4 rows[3];
		public vkte.ImageHandle image;
		// in cells
		public float texel_size;
		// in the depth of the map
		public float bias;
		public uint is_enabled;
	};

	// how much of the sun gets there, from 0 to 1; the normal is of length 1, or zero if there is none
	public float get_visibility(vkte.BufferHandle shadow_map, float3 position, float3 normal)
	{
		const ShadowMap map = vkte.get_ro_buffer<ShadowMap>(shadow_map)[0];
		if (map.is_enabled == 0) return 1.0;
		const float4 start = float4(position + 2.0 * map.texel_size * normal, 1.0);
		const float2 center = 0.5 + 0.5 * float2(dot(map.rows[0], start), dot(map.rows[1], start));
		const float depth = dot(map.rows[2], start) - map.bias;
		if (any(center < 0.0) || any(center > 1.0) || depth > 1.0) return 1.0;
		uint width, height;
		vkte.get_texture(map.image).GetDimensions(width, height);
		const float2 size = float2(width, height);
		// the texels around it, weighted by how much of each a square of three by three texels covers
		const float2 texel = center * size - 0.5;
		const float2 first = floor(texel);
		const float2 part = texel - first;
		const float4 columns = float4(1.0 - part.x, 1.0, 1.0, part.x);
		const float4 rows = float4(1.0 - part.y, 1.0, 1.0, part.y);
		float sum = 0.0;
		for (int y = 0; y < 2; y++)
		{
			for (int x = 0; x < 2; x++)
			{
				// Four texels at once: those at the bottom left, bottom right, top right and top left, where the top has the lower row.
				const float4 is_lit = float4(vkte.get_texture(map.image).Gather((first + 2.0 * float2(x, y)) / size) >= depth);
				const float2 column = float2(columns[2 * x], columns[2 * x + 1]);
				sum += rows[2 * y + 1] * dot(column, is_lit.xy) + rows[2 * y] * dot(column, is_lit.wz);
			}
		}
		return sum / 9.0;
	}

	public float get_brightness(vkte.BufferHandle shadow_map, float3 position, float3 normal)
	{
		// some normals of the game's models are zero
		const float normal_length = length(normal);
		const float3 unit_normal = normal_length > 0.0 ? normal / normal_length : float3(0.0);
		const float diffuse = normal_length > 0.0 ? saturate(dot(unit_normal, direction)) : 1.0;
		if (diffuse == 0.0) return ambient;
		return ambient + (1.0 - ambient) * diffuse * get_visibility(shadow_map, position, unit_normal);
	}
}
