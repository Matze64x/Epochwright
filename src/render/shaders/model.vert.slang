import vkte;
import model_common;

[[vk::push_constant]]
ConstantBuffer<model.PushConstants, ScalarDataLayout> pc;

[shader("vertex")]
model.Varyings main(uint vertex_index : SV_VulkanVertexID)
{
	const vkte.RWBuffer<model.Vertex> vertices = vkte.get_buffer<model.Vertex>(pc.vertices);
	const model.Vertex current = vertices[pc.first_vertex + vertex_index];
	const model.Vertex next = vertices[pc.next_first_vertex + vertex_index];

	model.Varyings output;
	output.position = mul(pc.view_projection, float4(lerp(current.position, next.position, pc.frame_blend), 1.0));
	output.normal = lerp(current.normal, next.normal, pc.frame_blend);
	output.uv = lerp(current.uv, next.uv, pc.frame_blend);
	return output;
}
