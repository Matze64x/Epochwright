import vkte;
import particle_common;

[[vk::push_constant]]
ConstantBuffer<particle.PushConstants, ScalarDataLayout> pc;

[shader("vertex")]
particle.Varyings main(uint vertex_index : SV_VulkanVertexID, uint instance_index : SV_VulkanInstanceID)
{
	const particle.Particle current = vkte.get_ro_buffer<particle.Particle>(pc.particles)[instance_index];
	// two triangles
	const uint corner = uint[6](0, 1, 2, 2, 1, 3)[vertex_index];
	const float2 uv = float2(corner & 1, corner >> 1);
	particle.Varyings output;
	const float3 position = current.center + (2.0 * uv.x - 1.0) * current.right + (1.0 - 2.0 * uv.y) * current.up;
	output.position = mul(pc.view_projection, float4(position, 1.0));
	// It is flat, so the ground would cut it off. Its place on the screen stays the same.
	const float4 closer = mul(pc.view_projection, float4(position + min(current.depth_offset, 0.5 * output.position.w) * current.view_direction, 1.0));
	output.position.z = closer.z / closer.w * output.position.w;
	output.uv = uv;
	output.color = current.color;
	output.index = instance_index;
	return output;
}
