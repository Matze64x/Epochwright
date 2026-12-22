import vkte;
import model_common;

[[vk::push_constant]]
ConstantBuffer<model.PushConstants, ScalarDataLayout> pc;

[shader("vertex")]
model.Varyings main(uint vertex_index : SV_VulkanVertexID, uint instance_index : SV_VulkanInstanceID)
{
	const vkte.RWBuffer<model.Vertex> vertices = vkte.get_buffer<model.Vertex>(pc.vertices);
	const model.Instance instance = vkte.get_ro_buffer<model.Instance>(pc.instances)[instance_index];
	const float frame_count = float(pc.frame_count);
	const float total_position = pc.animation_position + instance.animation_position;
	const float animation_position = total_position - floor(total_position / frame_count) * frame_count;
	const uint frame = uint(animation_position) % pc.frame_count;
	const uint next_frame = (frame + 1) % pc.frame_count;
	const float frame_blend = frac(animation_position);
	const model.Vertex current = vertices[pc.first_vertex + frame * pc.vertex_count + vertex_index];
	const model.Vertex next = vertices[pc.first_vertex + next_frame * pc.vertex_count + vertex_index];
	const float4 position = float4(lerp(current.position, next.position, frame_blend), 1.0);
	const float3 normal = lerp(current.normal, next.normal, frame_blend);

	model.Varyings output;
	const float3 world_position = float3(dot(instance.transform[0], position), dot(instance.transform[1], position), dot(instance.transform[2], position));
	output.position = mul(pc.view_projection, float4(world_position, 1.0));
	output.normal = float3(dot(instance.transform[0].xyz, normal), dot(instance.transform[1].xyz, normal), dot(instance.transform[2].xyz, normal));
	output.uv = lerp(current.uv, next.uv, frame_blend);
	output.player_color = instance.player_color * pc.player_color;
	output.brightness = instance.brightness;
	return output;
}
