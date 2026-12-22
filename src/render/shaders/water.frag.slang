import vkte;
import terrain_common;

[[vk::push_constant]]
ConstantBuffer<terrain.PushConstants, ScalarDataLayout> pc;

static const float frames_per_second = 8.0;
static const float shore_opacity = 0.35;
static const float opacity_per_depth = 0.3;
static const float max_opacity = 0.85;

[shader("fragment")]
float4 main(terrain.WaterVaryings input) : SV_Target0
{
	const vkte.ROBuffer<terrain.TextureReference> textures = vkte.get_ro_buffer<terrain.TextureReference>(pc.textures);
	const float position = pc.seconds * frames_per_second;
	const uint frame = uint(position) % pc.water_frame_count;
	const uint next_frame = (frame + 1) % pc.water_frame_count;
	const float3 color = lerp(
		vkte.get_texture(textures[pc.first_water_texture + frame].texture).Sample(input.map_position).rgb,
		vkte.get_texture(textures[pc.first_water_texture + next_frame].texture).Sample(input.map_position).rgb,
		frac(position)
	);
	return float4(terrain.get_brightness(pc, input.map_position) * color, min(shore_opacity + max(input.depth, 0.0) * opacity_per_depth, max_opacity));
}
