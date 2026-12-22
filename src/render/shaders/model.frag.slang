import vkte;
import light_common;
import model_common;

[[vk::push_constant]]
ConstantBuffer<model.PushConstants, ScalarDataLayout> pc;

[shader("fragment")]
float4 main(model.Varyings input) : SV_Target0
{
	const float4 texel = vkte.get_texture(pc.texture).Sample(input.uv);
	// from 0 to 1 within a pixel around the edge
	float coverage = 1.0;
	if ((pc.flags & model.has_coverage) != 0)
	{
		coverage = saturate((texel.a - model.alpha_threshold) / max(fwidth(texel.a), 0.001) + 0.5);
		if (coverage == 0.0) discard;
	}
	else if (texel.a < model.alpha_threshold) discard;
	// the texture is mostly gray where the player's color goes
	float3 color = texel.rgb;
	if ((pc.flags & model.has_player_color) != 0) color *= input.player_color;
	return float4(input.brightness * color * light.get_brightness(pc.shadow_map, input.world_position, input.normal), coverage);
}
