import vkte;
import model_common;

[[vk::push_constant]]
ConstantBuffer<model.PushConstants, ScalarDataLayout> pc;

[shader("vertex")]
model.Varyings main(uint vertex_index : SV_VulkanVertexID, uint instance_index : SV_VulkanInstanceID)
{
	const model.Instance instance = vkte.get_ro_buffer<model.Instance>(pc.instances)[instance_index];
	const model.PlacedVertex vertex = model.place_vertex(pc, instance, vertex_index);
	model.Varyings output;
	output.position = mul(pc.view_projection, float4(vertex.position, 1.0));
	output.normal = vertex.normal;
	output.uv = vertex.uv;
	output.player_color = instance.player_color * pc.player_color;
	output.brightness = instance.brightness * instance.tint;
	output.world_position = vertex.position;
	return output;
}
