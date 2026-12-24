import vkte;
import light_common;
import terrain_common;

[[vk::push_constant]]
ConstantBuffer<terrain.PushConstants, ScalarDataLayout> pc;

static const float frames_per_second = 8.0;
// in cells per second
static const float2 drift_speed = float2(0.15, 0.1);
// the water is lit from within as well
static const float shadow_strength = 0.35;
static const float shore_opacity = 0.35;
static const float opacity_per_depth = 0.3;
static const float max_opacity = 0.85;

uint hash(uint2 cell)
{
	uint value = cell.x * 0x8da6b343 + cell.y * 0xd8163841;
	value = (value ^ (value >> 15)) * 0x2c1b3c6d;
	value = (value ^ (value >> 12)) * 0x297a2d39;
	return value ^ (value >> 15);
}

// at most one per square of a grid
float3 get_stars(float2 position, float cells_per_unit, float pixel_size, float share)
{
	const float2 scaled = position * cells_per_unit;
	const uint random = hash(uint2(int2(floor(scaled))));
	if (float(random & 0xff) / 255.0 > share) return 0.0;
	const float2 center = 0.2 + 0.6 * float2(float((random >> 8) & 0xff), float((random >> 16) & 0xff)) / 255.0;
	const float brightness = 0.25 + 0.75 * float(random >> 24) / 255.0;
	const float distance = length(frac(scaled) - center) / cells_per_unit;
	const float3 color = lerp(float3(1.0, 0.85, 0.7), float3(0.75, 0.85, 1.0), float((random >> 12) & 0xf) / 15.0);
	return color * brightness * (1.0 - smoothstep(0.0, max(0.035 * brightness, 1.5 * pixel_size), distance));
}

[shader("fragment")]
float4 main(terrain.WaterVaryings input) : SV_Target0
{
	if (pc.water_frame_count == 0)
	{
		// the edges of planets vanish in the dark
		static const float fading_depth = 1.2;
		const float pixel_size = max(length(ddx(input.map_position)), length(ddy(input.map_position)));
		const float3 color = get_stars(input.map_position, 1.7, pixel_size, 0.25) + 0.5 * get_stars(input.map_position + 0.37, 4.1, pixel_size, 0.2) + float3(0.008, 0.01, 0.02);
		return float4(terrain.get_brightness(pc, input.map_position) * color, smoothstep(0.0, fading_depth, input.depth));
	}
	const vkte.ROBuffer<terrain.TextureReference> textures = vkte.get_ro_buffer<terrain.TextureReference>(pc.textures);
	const float position = pc.seconds * frames_per_second;
	const uint frame = uint(position) % pc.water_frame_count;
	const uint next_frame = (frame + 1) % pc.water_frame_count;
	const float2 uv = input.map_position / textures[pc.first_water_texture].cell_counts;
	// without an animation, two layers of the same image drift over each other
	const float2 drift = pc.water_frame_count == 1 ? pc.seconds * drift_speed / textures[pc.first_water_texture].cell_counts : float2(0.0);
	const float3 color = lerp(
		vkte.get_texture(textures[pc.first_water_texture + frame].texture).Sample(uv + drift).rgb,
		vkte.get_texture(textures[pc.first_water_texture + next_frame].texture).Sample(pc.water_frame_count == 1 ? uv.yx - drift : uv).rgb,
		pc.water_frame_count == 1 ? 0.5 : frac(position)
	);
	const float sunlight = 1.0 - shadow_strength * (1.0 - light.get_visibility(pc.shadow_map, float3(input.map_position, 0.0), float3(0.0, 0.0, 1.0)));
	return float4(terrain.get_brightness(pc, input.map_position) * sunlight * color, min(shore_opacity + max(input.depth, 0.0) * opacity_per_depth, max_opacity));
}
