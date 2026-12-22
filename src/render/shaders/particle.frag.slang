import vkte;
import particle_common;

[[vk::push_constant]]
ConstantBuffer<particle.PushConstants, ScalarDataLayout> pc;

[shader("fragment")]
float4 main(particle.Varyings input) : SV_Target0
{
	return input.color * vkte.get_texture(vkte.get_ro_buffer<particle.Particle>(pc.particles)[input.index].image).Sample(input.uv);
}
