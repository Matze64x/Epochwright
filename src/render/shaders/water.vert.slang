import vkte;
import terrain_common;

[[vk::push_constant]]
ConstantBuffer<terrain.PushConstants, ScalarDataLayout> pc;

[shader("vertex")]
terrain.WaterVaryings main(uint vertex_index : SV_VulkanVertexID)
{
	// the vertices of the ground, raised or lowered to the surface
	const float3 position = vkte.get_ro_buffer<terrain.Vertex>(pc.vertices)[vertex_index].position;
	terrain.WaterVaryings output;
	output.position = mul(pc.view_projection, float4(position.xy, 0.0, 1.0));
	output.map_position = position.xy;
	output.depth = -position.z;
	return output;
}
