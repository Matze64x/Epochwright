#include "formats/cem.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <format>
#include <map>
#include <string_view>
#include <tuple>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr std::string_view magic = "SSMF";
constexpr uint32_t max_part_depth = 8;
constexpr std::size_t vertex_byte_size = 32;
// a few models end with a second copy of their bounds or a part of it
constexpr std::size_t max_trailing_byte_size = 24;
constexpr std::string_view player_color_name = "player color";
// Version 1.3 stores less per frame than its vertices take in memory. The largest of the game's models needs far less than this.
constexpr std::size_t max_expanded_vertex_count = std::size_t(1) << 22;

template<std::size_t count>
std::array<float, count> read_floats(ByteReader& reader)
{
	std::array<float, count> values;
	for (float& value : values) value = reader.read_f32();
	return values;
}

// The market of the expansion has vertices with undefined numbers.
template<std::size_t count>
std::array<float, count> read_vertex_floats(ByteReader& reader)
{
	std::array<float, count> values;
	for (float& value : values)
	{
		value = std::bit_cast<float>(reader.read_u32());
		if (std::isnan(value)) value = 0.0f;
		if (!std::isfinite(value)) throw FormatError("The model has an infinite vertex");
	}
	return values;
}

// Counts come from the file, so they are checked against the data that is left before memory is taken for them.
void check_count(const ByteReader& reader, uint32_t count, std::size_t element_byte_size)
{
	if (count > reader.get_remaining() / element_byte_size) throw FormatError(std::format("The model has too little data for {} elements at offset {}", count, reader.get_position()));
}

std::vector<uint32_t> read_level(ByteReader& reader, uint32_t max_triangle_count, uint32_t vertex_count)
{
	const uint32_t triangle_count = reader.read_u32();
	if (triangle_count > max_triangle_count) throw FormatError(std::format("The model has a level of detail with {} instead of at most {} triangles", triangle_count, max_triangle_count));
	check_count(reader, triangle_count, 3 * sizeof(uint32_t));
	std::vector<uint32_t> indices(std::size_t(triangle_count) * 3);
	for (uint32_t& index : indices)
	{
		index = reader.read_u32();
		if (index >= vertex_count) throw FormatError(std::format("The model has a triangle with vertex {} of {}", index, vertex_count));
	}
	return indices;
}

CemMaterial read_material(ByteReader& reader, const std::vector<std::vector<uint32_t>>& levels, uint32_t vertex_count)
{
	CemMaterial material;
	material.name = reader.read_string();
	material.texture_index = reader.read_u32();
	for (const std::vector<uint32_t>& level : levels)
	{
		CemMaterial::TriangleRange range;
		range.first = reader.read_u32();
		range.count = reader.read_u32();
		const std::size_t triangle_count = level.size() / 3;
		if (range.first > triangle_count || range.count > triangle_count - range.first) throw FormatError("The model has a material with triangles that don't exist");
		material.ranges.push_back(range);
	}
	material.first_vertex = reader.read_u32();
	material.vertex_count = reader.read_u32();
	if (material.first_vertex > vertex_count || material.vertex_count > vertex_count - material.first_vertex) throw FormatError("The model has a material with vertices that don't exist");
	for (std::size_t i = 0; i < levels.size(); i++)
	{
		const std::span<const uint32_t> indices = std::span(levels[i]).subspan(std::size_t(material.ranges[i].first) * 3, std::size_t(material.ranges[i].count) * 3);
		if (std::ranges::any_of(indices, [&](uint32_t index) { return index >= material.vertex_count; })) throw FormatError("The model has a triangle with a vertex outside its material");
	}
	material.texture_name = reader.read_string();
	return material;
}

// what follows the vertices in both versions
void read_frame_end(ByteReader& reader, uint32_t attachment_point_count, CemFrame& frame)
{
	check_count(reader, attachment_point_count, sizeof(CemVector));
	frame.attachment_points.resize(attachment_point_count);
	for (CemVector& point : frame.attachment_points) point = read_floats<3>(reader);
	frame.transform = read_floats<16>(reader);
	frame.lower_bound = read_floats<3>(reader);
	frame.upper_bound = read_floats<3>(reader);
}

CemFrame read_frame(ByteReader& reader, uint32_t vertex_count, uint32_t attachment_point_count)
{
	CemFrame frame;
	frame.radius = reader.read_f32();
	check_count(reader, vertex_count, vertex_byte_size);
	frame.vertices.resize(vertex_count);
	for (CemVertex& vertex : frame.vertices)
	{
		vertex.position = read_vertex_floats<3>(reader);
		vertex.normal = read_vertex_floats<3>(reader);
		vertex.texture_coordinates = read_vertex_floats<2>(reader);
	}
	read_frame_end(reader, attachment_point_count, frame);
	return frame;
}

// a normal of version 1.3: one of 41 x 41 directions on each side of a cube
CemVector unpack_normal(uint32_t packed)
{
	constexpr uint32_t grid_size = 41;
	constexpr uint32_t side_count = 6;
	if (packed >= grid_size * grid_size * side_count) throw FormatError(std::format("The model has the unknown normal {}", packed));
	const uint32_t side = packed / grid_size % side_count;
	const auto to_coordinate = [](uint32_t step) { return float(step) / float((grid_size - 1) / 2) - 1.0f; };
	const float first = to_coordinate(packed / grid_size / side_count);
	const float second = to_coordinate(packed % grid_size);
	const float facing = side < 3 ? -1.0f : 1.0f;
	CemVector normal;
	switch (side % 3)
	{
		case 0: normal = {facing, first, second}; break;
		case 1: normal = {first, facing, second}; break;
		default: normal = {first, second, facing}; break;
	}
	const float length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
	for (float& coordinate : normal) coordinate /= length;
	return normal;
}

std::vector<uint32_t> read_triangle_list(ByteReader& reader, uint32_t triangle_count)
{
	const uint32_t count = reader.read_u32();
	check_count(reader, count, sizeof(uint32_t));
	std::vector<uint32_t> triangles(count);
	for (uint32_t& triangle : triangles)
	{
		triangle = reader.read_u32();
		if (triangle >= triangle_count) throw FormatError(std::format("The model refers to triangle {} of {}", triangle, triangle_count));
	}
	return triangles;
}

CemModel read_model(ByteReader& reader, uint32_t depth);

// Version 1.3 describes the same things differently. It becomes one level of detail and a material per texture, and another
// one for those of its triangles that have the player color. All materials share the vertices.
CemModel read_model_1_3(ByteReader& reader, uint32_t depth)
{
	const uint32_t frame_count = reader.read_u32();
	const uint32_t material_count = reader.read_u32();
	const uint32_t point_count = reader.read_u32();
	const uint32_t triangle_count = reader.read_u32();
	const uint32_t selection_count = reader.read_u32();
	// a point with a normal, several of which can share the point
	const uint32_t corner_count = reader.read_u32();
	const uint32_t attachment_point_count = reader.read_u32();
	const uint32_t part_count = reader.read_u32();

	CemModel model;
	model.name = reader.read_string();
	model.center = read_floats<3>(reader);
	reader.read_u8(); // always 0
	check_count(reader, point_count, sizeof(uint32_t));
	reader.read_bytes(point_count * sizeof(uint32_t)); // for less detail: the point that each one merges with

	struct Vertex
	{
		uint32_t corner;
		std::array<float, 2> texture_coordinates;
	};
	std::vector<Vertex> vertices;
	std::map<std::tuple<uint32_t, float, float>, uint32_t> vertex_indices;
	constexpr std::size_t triangle_byte_size = 3 * 40;
	check_count(reader, triangle_count, triangle_byte_size);
	std::vector<uint32_t> triangle_vertices(std::size_t(triangle_count) * 3);
	for (uint32_t& vertex_index : triangle_vertices)
	{
		Vertex vertex;
		vertex.corner = reader.read_u32();
		if (vertex.corner >= corner_count) throw FormatError(std::format("The model has a triangle with corner {} of {}", vertex.corner, corner_count));
		vertex.texture_coordinates = read_floats<2>(reader);
		read_floats<7>(reader); // the same for the whole model
		const auto [entry, is_new] = vertex_indices.try_emplace({vertex.corner, vertex.texture_coordinates[0], vertex.texture_coordinates[1]}, uint32_t(vertices.size()));
		if (is_new) vertices.push_back(vertex);
		vertex_index = entry->second;
	}

	std::vector<bool> has_player_color(triangle_count, false);
	for (uint32_t i = 0; i < selection_count; i++)
	{
		const std::string name = reader.read_string();
		const std::vector<uint32_t> triangles = read_triangle_list(reader, triangle_count);
		if (name != player_color_name) continue;
		for (const uint32_t triangle : triangles) has_player_color[triangle] = true;
	}

	std::vector<uint32_t>& level = model.levels.emplace_back();
	for (uint32_t i = 0; i < material_count; i++)
	{
		const std::vector<uint32_t> triangles = read_triangle_list(reader, triangle_count);
		std::string texture_name;
		if (reader.read_u8() != 0)
		{
			texture_name = reader.read_string();
			reader.read_u32(); // always 2
		}
		for (const bool player_color : {false, true})
		{
			CemMaterial material;
			if (player_color) material.name = player_color_name;
			// not stored, but models of version 2.0 with the same materials number them in this order
			material.texture_index = i;
			material.first_vertex = 0;
			material.vertex_count = uint32_t(vertices.size());
			material.texture_name = texture_name;
			const uint32_t first_triangle = uint32_t(level.size() / 3);
			for (const uint32_t triangle : triangles)
			{
				if (has_player_color[triangle] != player_color) continue;
				for (std::size_t j = 0; j < 3; j++) level.push_back(triangle_vertices[std::size_t(triangle) * 3 + j]);
			}
			material.ranges.push_back({.first = first_triangle, .count = uint32_t(level.size() / 3) - first_triangle});
			if (material.ranges[0].count > 0) model.materials.push_back(std::move(material));
		}
	}

	check_count(reader, corner_count, 2 * sizeof(uint32_t));
	std::vector<uint32_t> corner_points(corner_count);
	for (uint32_t& point : corner_points)
	{
		point = reader.read_u32();
		if (point >= point_count) throw FormatError(std::format("The model has a corner at point {} of {}", point, point_count));
		reader.read_u32(); // the same for the whole model
	}
	for (uint32_t i = 0; i < attachment_point_count; i++) model.attachment_point_names.push_back(reader.read_string());

	if (!vertices.empty() && frame_count > max_expanded_vertex_count / vertices.size()) throw FormatError(std::format("The model has too many vertices: {} in {} frames", vertices.size(), frame_count));
	for (uint32_t i = 0; i < frame_count; i++)
	{
		CemFrame frame;
		frame.radius = reader.read_f32();
		check_count(reader, point_count, sizeof(CemVector));
		std::vector<CemVector> points(point_count);
		for (CemVector& point : points) point = read_floats<3>(reader);
		check_count(reader, corner_count, sizeof(uint16_t));
		std::vector<CemVector> normals(corner_count);
		for (CemVector& normal : normals) normal = unpack_normal(reader.read_u16());
		for (const Vertex& vertex : vertices) frame.vertices.push_back({.position = points[corner_points[vertex.corner]], .normal = normals[vertex.corner], .texture_coordinates = vertex.texture_coordinates});
		read_frame_end(reader, attachment_point_count, frame);
		model.frames.push_back(std::move(frame));
	}
	for (uint32_t i = 0; i < part_count; i++) model.parts.push_back(read_model(reader, depth + 1));
	return model;
}

CemModel read_model(ByteReader& reader, uint32_t depth)
{
	if (depth > max_part_depth) throw FormatError("The model's parts are nested too deeply");
	if (!std::ranges::equal(reader.read_bytes(magic.size()), std::as_bytes(std::span(magic)))) throw FormatError("The data is not a CEM model");
	const uint32_t major_version = reader.read_u16();
	const uint32_t minor_version = reader.read_u16();
	if (major_version == 1 && minor_version == 3) return read_model_1_3(reader, depth);
	if (major_version != 2 || minor_version != 0) throw FormatError(std::format("The model has the unsupported version {}.{}", major_version, minor_version));
	const uint32_t triangle_count = reader.read_u32();
	const uint32_t vertex_count = reader.read_u32();
	const uint32_t attachment_point_count = reader.read_u32();
	const uint32_t material_count = reader.read_u32();
	const uint32_t frame_count = reader.read_u32();
	const uint32_t part_count = reader.read_u32();
	const uint32_t level_count = reader.read_u32();

	CemModel model;
	model.name = reader.read_string();
	model.center = read_floats<3>(reader);
	// everything repeated here takes at least a few bytes, so a wrong count soon runs out of data
	for (uint32_t i = 0; i < level_count; i++) model.levels.push_back(read_level(reader, triangle_count, vertex_count));
	for (uint32_t i = 0; i < material_count; i++) model.materials.push_back(read_material(reader, model.levels, vertex_count));
	for (uint32_t i = 0; i < attachment_point_count; i++) model.attachment_point_names.push_back(reader.read_string());
	for (uint32_t i = 0; i < frame_count; i++) model.frames.push_back(read_frame(reader, vertex_count, attachment_point_count));
	for (uint32_t i = 0; i < part_count; i++) model.parts.push_back(read_model(reader, depth + 1));
	return model;
}
} // namespace

CemModel read_cem(std::span<const std::byte> data)
{
	ByteReader reader(data);
	CemModel model = read_model(reader, 0);
	if (reader.get_remaining() > max_trailing_byte_size) throw FormatError(std::format("The model is followed by {} unknown bytes", reader.get_remaining()));
	return model;
}
} // namespace formats
