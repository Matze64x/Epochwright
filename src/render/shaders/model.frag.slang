import vkte;
import model_common;

[[vk::push_constant]]
ConstantBuffer<model.PushConstants, ScalarDataLayout> pc;

static const float3 light_direction = normalize(float3(0.4, -0.6, 0.8));
static const float ambient = 0.45;
static const float alpha_threshold = 0.5;

[shader("fragment")]
float4 main(model.Varyings input) : SV_Target0
{
	const float4 texel = vkte.get_texture(pc.texture).Sample(input.uv);
	if (texel.a < alpha_threshold) discard;
	// the texture is mostly gray where the player's color goes
	float3 color = texel.rgb;
	if (pc.has_player_color != 0) color *= input.player_color;
	// some normals of the game's models are zero
	const float normal_length = length(input.normal);
	const float diffuse = normal_length > 0.0 ? saturate(dot(input.normal / normal_length, light_direction)) : 1.0;
	return float4(input.brightness * color * (ambient + (1.0 - ambient) * diffuse), 1.0);
}
