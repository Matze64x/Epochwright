import vkte;
import model_common;

[[vk::push_constant]]
ConstantBuffer<model.PushConstants, ScalarDataLayout> pc;

[shader("fragment")]
void main(model.ShadowVaryings input)
{
	if (model.get_opacity(pc.flags, vkte.get_texture(pc.texture).Sample(input.uv).a) < model.alpha_threshold) discard;
}
