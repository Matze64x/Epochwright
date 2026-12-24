import vkte;
import light_common;
import model_common;

[[vk::push_constant]]
ConstantBuffer<model.PushConstants, ScalarDataLayout> pc;

// what is under water fades into this color
static const float3 water_color = float3(0.10, 0.22, 0.30);
static const float surface_visibility = 0.6;
static const float absorption = 0.6;

[shader("fragment")]
float4 main(model.Varyings input) : SV_Target0
{
	const float4 texel = vkte.get_texture(pc.texture).Sample(input.uv);
	const float opacity = model.get_opacity(pc.flags, texel.a);
	// from 0 to 1 within a pixel around the edge
	float coverage = 1.0;
	if ((pc.flags & model.has_coverage) != 0)
	{
		coverage = saturate((opacity - model.alpha_threshold) / max(fwidth(opacity), 0.001) + 0.5);
		if (coverage == 0.0) discard;
	}
	else if (opacity < model.alpha_threshold) discard;
	// the texture is mostly gray where the player's color goes
	float3 color = texel.rgb;
	if ((pc.flags & model.has_player_color) != 0) color *= input.player_color;
	// what is almost transparent only looks as if it had the color
	if ((pc.flags & model.has_player_mask) != 0 && texel.a > 0.45) color += saturate(2.0 - 2.0 * texel.a) * input.player_color;
	color *= light.get_brightness(pc.shadow_map, input.world_position, input.normal);
	if ((pc.flags & model.is_submerged) != 0)
	{
		const float depth = max(-input.world_position.z, 0.0);
		color = lerp(water_color, color, depth > 0.0 ? surface_visibility * exp(-depth * absorption) : 1.0);
	}
	return float4(input.brightness * color, coverage);
}
