[shader("vertex")]
float4 main(uint vertex_index : SV_VulkanVertexID) : SV_Position
{
	// one triangle that covers the whole screen
	return float4(vertex_index == 1 ? 3.0 : -1.0, vertex_index == 2 ? 3.0 : -1.0, 0.0, 1.0);
}
