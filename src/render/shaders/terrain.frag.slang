import vkte;
import terrain_common;

[[vk::push_constant]]
ConstantBuffer<terrain.PushConstants, ScalarDataLayout> pc;

// how much of the way between the middles of two cells their textures mix
static const float blend_width = 0.7;

[shader("fragment")]
float4 main(terrain.GroundVaryings input) : SV_Target0
{
	const vkte.ROBuffer<uint> cells = vkte.get_ro_buffer<uint>(pc.cells);
	const vkte.ROBuffer<terrain.TextureReference> textures = vkte.get_ro_buffer<terrain.TextureReference>(pc.textures);
	const float2 map_position_dx = ddx(input.map_position);
	const float2 map_position_dy = ddy(input.map_position);

	// between the middles of the four nearest cells
	const float2 position = input.map_position - 0.5;
	const int2 first_cell = int2(floor(position));
	const float2 blend = smoothstep(0.5 - blend_width / 2.0, 0.5 + blend_width / 2.0, position - floor(position));
	float3 color = float3(0.0);
	float weight_sum = 0.0;
	for (int i = 0; i < 4; i++)
	{
		const int2 offset = int2(i & 1, i >> 1);
		const int2 cell = first_cell + offset;
		if (any(cell < 0) || any(cell >= int(pc.map_size))) continue;
		const uint terrain_index = cells[uint(cell.y) * pc.map_size + uint(cell.x)];
		const float2 weights = lerp(1.0 - blend, blend, float2(offset));
		const float weight = weights.x * weights.y;
		if (terrain_index == terrain.no_terrain || weight == 0.0) continue;
		const terrain.TextureReference reference = textures[terrain_index];
		// images start at the top, the map at the bottom
		const float2 scale = float2(1.0, -1.0) / reference.cell_counts;
		color += weight * vkte.get_texture(reference.texture).SampleGrad(input.map_position * scale, map_position_dx * scale, map_position_dy * scale).rgb;
		weight_sum += weight;
	}
	color /= max(weight_sum, 0.0001);

	const float diffuse = saturate(dot(normalize(input.normal), terrain.light_direction));
	return float4(terrain.get_brightness(pc, input.map_position) * color * (terrain.ambient + (1.0 - terrain.ambient) * diffuse), 1.0);
}
