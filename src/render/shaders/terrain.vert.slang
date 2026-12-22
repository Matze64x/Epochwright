import vkte;
import terrain_common;

[[vk::push_constant]]
ConstantBuffer<terrain.PushConstants, ScalarDataLayout> pc;

[shader("vertex")]
terrain.GroundVaryings main(uint vertex_index : SV_VulkanVertexID)
{
	const terrain.Vertex vertex = vkte.get_ro_buffer<terrain.Vertex>(pc.vertices)[vertex_index];
	terrain.GroundVaryings output;
	output.position = mul(pc.view_projection, float4(vertex.position, 1.0));
	output.normal = vertex.normal;
	output.map_position = vertex.position.xy;
	output.height = vertex.position.z;
	return output;
}
