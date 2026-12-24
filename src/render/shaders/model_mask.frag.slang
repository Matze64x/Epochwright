import vkte;
import model_common;

[[vk::push_constant]]
ConstantBuffer<model.PushConstants, ScalarDataLayout> pc;

[shader("fragment")]
float4 main(model.MaskVaryings input) : SV_Target0
{
	if (model.get_opacity(pc.flags, vkte.get_texture(pc.texture).Sample(input.uv).a) < model.alpha_threshold) discard;
	return float4(input.player_color, (pc.flags & model.is_hidden) != 0 ? 1.0 : 0.5);
}
