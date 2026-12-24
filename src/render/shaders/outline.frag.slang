import vkte;
import outline_common;

[[vk::push_constant]]
ConstantBuffer<outline.PushConstants, ScalarDataLayout> pc;

static const float hidden_threshold = 0.75;
static const float fill_opacity = 0.22;
static const float line_opacity = 0.95;
// around the line, so that it stands out from everything
static const float edge_width = 1.2;
static const float edge_opacity = 0.5;

// dark colors have to be seen on dark roofs as well
float3 brighten(float3 color)
{
	return lerp(color, float3(1.0), 0.45);
}

[shader("fragment")]
float4 main(float4 position : SV_Position) : SV_Target0
{
	const int2 pixel = int2(position.xy);
	const float4 center = vkte.get_texture(pc.mask).Load(int3(pixel, 0));
	if (center.a > hidden_threshold) return float4(brighten(center.rgb), fill_opacity);
	// no line across the unit where it comes out from behind a building
	if (center.a > 0.0) discard;
	const float edge = pc.width + edge_width;
	const int reach = int(ceil(edge));
	// most pixels have nothing hidden around them, which four pixels at a time tell faster
	bool has_hidden = false;
	for (int y = -reach; y <= reach; y += 2)
	{
		for (int x = -reach; x <= reach; x += 2) has_hidden |= any(vkte.get_texture(pc.mask).GatherAlpha((float2(pixel + int2(x, y)) + 1.0) / float2(pc.size)) > hidden_threshold);
	}
	if (!has_hidden) discard;
	float closest = edge + 0.5;
	float3 color = float3(0.0);
	for (int y = -reach; y <= reach; y++)
	{
		for (int x = -reach; x <= reach; x++)
		{
			const int2 other = clamp(pixel + int2(x, y), int2(0), pc.size - 1);
			const float4 neighbor = vkte.get_texture(pc.mask).Load(int3(other, 0));
			if (neighbor.a <= hidden_threshold) continue;
			const float distance = length(float2(x, y));
			if (distance >= closest) continue;
			closest = distance;
			color = neighbor.rgb;
		}
	}
	if (closest >= edge + 0.5) discard;
	// both fade out within a pixel
	const float line = saturate(pc.width + 0.5 - closest);
	return float4(brighten(color) * line, lerp(edge_opacity * saturate(edge + 0.5 - closest), line_opacity, line));
}
