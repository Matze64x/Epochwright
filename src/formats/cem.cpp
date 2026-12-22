#include "formats/cem.hpp"

#include <algorithm>
#include <format>
#include <string_view>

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

template<std::size_t count>
std::array<float, count> read_floats(ByteReader& reader)
{
	std::array<float, count> values;
	for (float& value : values) value = reader.read_f32();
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

CemFrame read_frame(ByteReader& reader, uint32_t vertex_count, uint32_t attachment_point_count)
{
	CemFrame frame;
	frame.radius = reader.read_f32();
	check_count(reader, vertex_count, vertex_byte_size);
	frame.vertices.resize(vertex_count);
	for (CemVertex& vertex : frame.vertices)
	{
		vertex.position = read_floats<3>(reader);
		vertex.normal = read_floats<3>(reader);
		vertex.texture_coordinates = read_floats<2>(reader);
	}
	check_count(reader, attachment_point_count, sizeof(CemVector));
	frame.attachment_points.resize(attachment_point_count);
	for (CemVector& point : frame.attachment_points) point = read_floats<3>(reader);
	frame.transform = read_floats<16>(reader);
	frame.lower_bound = read_floats<3>(reader);
	frame.upper_bound = read_floats<3>(reader);
	return frame;
}

CemModel read_model(ByteReader& reader, uint32_t depth)
{
	if (depth > max_part_depth) throw FormatError("The model's parts are nested too deeply");
	if (!std::ranges::equal(reader.read_bytes(magic.size()), std::as_bytes(std::span(magic)))) throw FormatError("The data is not a CEM model");
	const uint32_t major_version = reader.read_u16();
	const uint32_t minor_version = reader.read_u16();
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
