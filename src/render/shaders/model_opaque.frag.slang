import vkte;
import model_common;
import model_shading_common;

[[vk::push_constant]]
ConstantBuffer<model.PushConstants, ScalarDataLayout> pc;

// For textures without holes. As nothing is left out, the GPU can skip what is behind something else before this.
[shader("fragment")]
float4 main(model.Varyings input) : SV_Target0
{
	return float4(model.shade(pc, input, vkte.get_texture(pc.texture).Sample(input.uv)), 1.0);
}
