import vkte;
import model_common;
import model_shading_common;

[[vk::push_constant]]
ConstantBuffer<model.PushConstants, ScalarDataLayout> pc;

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
	return float4(model.shade(pc, input, texel), coverage);
}
