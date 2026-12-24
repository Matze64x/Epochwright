module terrain_common;

import vkte;

namespace terrain
{
	public static const uint no_terrain = 0xff;
	// PushConstants::flags
	public static const uint has_brightness = 1;
	public static const uint has_corner_terrain = 2;
	public static const uint has_roads = 4;
	// of a cell with a road, whose lowest bits are its links, see pack_roads()
	public static const uint road_bit = 1u << 8;
	public static const uint style_shift = 9;
	public static const uint planned_bit = 1u << 11;
	public static const uint impossible_bit = 1u << 12;
	// a road may be seen in this cell
	public static const uint near_bit = 1u << 13;
	public static const uint offset_x_shift = 14;
	public static const uint offset_y_shift = 20;
	public static const uint road_style_count = 4;
	// in cells
	public static const float road_width = 1.5;
	public static const int2 link_directions[8] = {int2(1, 0), int2(0, 1), int2(1, 1), int2(-1, 1), int2(-1, 0), int2(0, -1), int2(-1, -1), int2(1, -1)};

	public struct Vertex
	{
		public float3 position;
		public float3 normal;
	};

	public struct TextureReference
	{
		public vkte.ImageHandle texture;
		public float2 cell_counts;
	};

	public struct PushConstants
	{
		public float4x4 view_projection;
		public vkte.BufferHandle vertices;
		// per cell of the map's square, its terrain index, or per corner with has_corner_terrain
		public vkte.BufferHandle cells;
		// by terrain index, then the frames of the water
		public vkte.BufferHandle textures;
		public uint map_size;
		public uint first_water_texture;
		// 0 for space, which has stars instead
		public uint water_frame_count;
		public float seconds;
		// per cell, only if there is one, then the roads as uint, if there are any
		public vkte.BufferHandle brightness;
		public uint flags;
		// light.ShadowMap
		public vkte.BufferHandle shadow_map;
	};

	// between the middles of the cells around the position
	public float get_brightness(PushConstants constants, float2 map_position)
	{
		if ((constants.flags & has_brightness) == 0) return 1.0;
		const vkte.ROBuffer<float> cells = vkte.get_ro_buffer<float>(constants.brightness);
		const float2 position = map_position - 0.5;
		const int2 first_cell = int2(floor(position));
		const float2 blend = position - floor(position);
		float brightness = 0.0;
		for (int i = 0; i < 4; i++)
		{
			const int2 offset = int2(i & 1, i >> 1);
			const uint2 cell = uint2(clamp(first_cell + offset, 0, int(constants.map_size) - 1));
			const float2 weights = lerp(1.0 - blend, blend, float2(offset));
			brightness += weights.x * weights.y * cells[cell.y * constants.map_size + cell.x];
		}
		return brightness;
	}

	public float2 get_road_node(int2 cell, uint road)
	{
		return float2(cell) + float2((road >> offset_x_shift) & 63u, (road >> offset_y_shift) & 63u) / 63.0;
	}

	// The color of the road at this position and how much of the ground it hides. The derivatives are those of the position.
	public float4 get_road(PushConstants constants, float2 position, float2 position_dx, float2 position_dy)
	{
		if ((constants.flags & has_roads) == 0) return float4(0.0);
		const vkte.ROBuffer<uint> cells = vkte.get_ro_buffer<uint>(constants.brightness);
		const int size = int(constants.map_size);
		const uint first = constants.map_size * constants.map_size;
		const int2 own_cell = clamp(int2(floor(position)), 0, size - 1);
		if ((cells[first + own_cell.y * constants.map_size + own_cell.x] & near_bit) == 0) return float4(0.0);
		// the closest piece counts
		float closest = road_width / 2.0;
		float2 best_direction = float2(1.0, 0.0);
		float2 best_node = float2(0.0);
		uint best_road = 0;
		for (int i = 0; i < 9; i++)
		{
			const int2 cell = own_cell + int2(i % 3, i / 3) - 1;
			if (any(cell < 0) || any(cell >= size)) continue;
			const uint road = cells[first + cell.y * constants.map_size + cell.x];
			if ((road & road_bit) == 0) continue;
			const float2 node = get_road_node(cell, road);
			if ((road & 255u) == 0 && distance(position, node) < closest)
			{
				closest = distance(position, node);
				best_direction = float2(1.0, 0.0);
				best_node = node;
				best_road = road;
			}
			for (int link = 0; link < 8; link++)
			{
				if ((road & (1u << link)) == 0) continue;
				const int2 other_cell = cell + link_directions[link];
				const uint other = cells[first + other_cell.y * constants.map_size + other_cell.x];
				const float2 way = get_road_node(other_cell, other) - node;
				const float part = saturate(dot(position - node, way) / max(dot(way, way), 0.0001));
				const float gap = distance(position, node + part * way);
				if (gap >= closest) continue;
				closest = gap;
				// the same from both ends
				best_direction = normalize(link < 4 ? way : -way);
				best_node = node;
				best_road = part < 0.5 ? road : other;
			}
		}
		if (best_road == 0) return float4(0.0);
		const float2 side = float2(-best_direction.y, best_direction.x);
		const float2 coordinates = float2(dot(position, best_direction) / road_width, 0.5 - dot(position - best_node, side) / road_width);
		const float2 dx = float2(dot(position_dx, best_direction), -dot(position_dx, side)) / road_width;
		const float2 dy = float2(dot(position_dy, best_direction), -dot(position_dy, side)) / road_width;
		const vkte.ROBuffer<TextureReference> textures = vkte.get_ro_buffer<TextureReference>(constants.textures);
		const uint texture = constants.first_water_texture + constants.water_frame_count + ((best_road >> style_shift) & (road_style_count - 1));
		float4 color = vkte.get_texture(textures[texture].texture).SampleGrad(coordinates, dx, dy);
		// round ends
		color.a *= smoothstep(road_width * 0.5, road_width * 0.42, closest);
		if ((best_road & planned_bit) != 0) color.a *= 0.45;
		if ((best_road & impossible_bit) != 0) color.rgb = float3(0.8, 0.1, 0.05);
		return color;
	}

	public struct GroundVaryings
	{
		public float4 position : SV_Position;
		public float3 normal : NORMAL0;
		// in cells
		public float2 map_position : TEXCOORD0;
		public float height : TEXCOORD1;
	};

	public struct WaterVaryings
	{
		public float4 position : SV_Position;
		public float2 map_position : TEXCOORD0;
		// negative above the water
		public float depth : TEXCOORD1;
	};
}
