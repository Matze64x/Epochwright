import vkte;
import model_common;

[[vk::push_constant]]
ConstantBuffer<model.PushConstants, ScalarDataLayout> pc;

[shader("vertex")]
model.ShadowVaryings main(uint vertex_index : SV_VulkanVertexID, uint instance_index : SV_VulkanInstanceID)
{
	const model.PlacedVertex vertex = model.place_vertex(pc, vkte.get_ro_buffer<model.Instance>(pc.instances)[instance_index], vertex_index);
	model.ShadowVaryings output;
	output.position = mul(pc.view_projection, float4(vertex.position, 1.0));
	output.uv = vertex.uv;
	return output;
}
