module model_shading_common;

import vkte;
import light_common;
import model_common;

namespace model
{
	// what is under water fades into this color
	static const float3 water_color = float3(0.10, 0.22, 0.30);
	static const float surface_visibility = 0.6;
	static const float absorption = 0.6;

	// the color of a pixel of a model
	public float3 shade(PushConstants constants, Varyings input, float4 texel)
	{
		// the texture is mostly gray where the player's color goes
		float3 color = texel.rgb;
		if ((constants.flags & has_player_color) != 0) color *= input.player_color;
		// what is almost transparent only looks as if it had the color
		if ((constants.flags & has_player_mask) != 0 && texel.a > 0.45) color += saturate(2.0 - 2.0 * texel.a) * input.player_color;
		color *= light.get_brightness(constants.shadow_map, input.world_position, input.normal);
		if ((constants.flags & is_submerged) != 0)
		{
			const float depth = max(-input.world_position.z, 0.0);
			color = lerp(water_color, color, depth > 0.0 ? surface_visibility * exp(-depth * absorption) : 1.0);
		}
		return input.brightness * color;
	}
}
