import outline_common;

[[vk::push_constant]]
ConstantBuffer<outline.PushConstants, ScalarDataLayout> pc;

// one of the tiles that the screen is divided into, from the top left
[shader("vertex")]
float4 main(uint vertex_index : SV_VulkanVertexID, uint tile : SV_VulkanInstanceID) : SV_Position
{
	const uint corner = uint[6](0, 1, 2, 2, 1, 3)[vertex_index];
	const uint2 place = uint2(tile % pc.column_count, tile / pc.column_count) + uint2(corner & 1, corner >> 1);
	const float2 position = min(float2(place * pc.tile_size), float2(pc.size)) / float2(pc.size);
	return float4(2.0 * position.x - 1.0, 1.0 - 2.0 * position.y, 0.0, 1.0);
}
