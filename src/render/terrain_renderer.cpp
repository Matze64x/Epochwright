#include "render/terrain_renderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

#include "render/multisampling.hpp"
#include "render/texture_upload.hpp"
#include "vkte/engine.hpp"

namespace render
{
namespace
{
// laid out like in terrain_common.slang
struct Vertex
{
	glm::vec3 position;
	glm::vec3 normal;
};
static_assert(sizeof(Vertex) == 24);

struct TextureReference
{
	uint32_t id;
	uint32_t generation;
	glm::vec2 cell_counts;
};
static_assert(sizeof(TextureReference) == 16);

struct PushConstants
{
	glm::mat4 view_projection;
	uint32_t vertices_id;
	uint32_t vertices_generation;
	uint32_t cells_id;
	uint32_t cells_generation;
	uint32_t textures_id;
	uint32_t textures_generation;
	uint32_t map_size;
	uint32_t first_water_texture;
	uint32_t water_frame_count;
	float seconds;
	uint32_t brightness_id;
	uint32_t brightness_generation;
	// 1 for a brightness per cell, 2 for kinds of terrain that belong to corners
	uint32_t flags;
	uint32_t shadow_map_id;
	uint32_t shadow_map_generation;
};
static_assert(sizeof(PushConstants) == 124);

struct Mesh
{
	// one per corner of the map's square, then those of the replaced cells
	std::vector<Vertex> vertices;
	std::vector<uint32_t> ground_indices;
	std::vector<uint32_t> water_indices;
};

Mesh build_mesh(const formats::TerrainMap& map, const std::vector<bool>& replaced_cells, const std::vector<glm::vec3>& replacing_triangles)
{
	Mesh mesh;
	const uint32_t corners_per_side = map.size + 1;
	mesh.vertices.reserve(map.corner_heights.size());
	for (uint32_t y = 0; y < corners_per_side; y++)
	{
		for (uint32_t x = 0; x < corners_per_side; x++) mesh.vertices.push_back({.position = glm::vec3(float(x), float(y), map.get_corner_height(x, y)), .normal = glm::vec3(0.0f)});
	}
	for (uint32_t y = 0; y < map.size; y++)
	{
		for (uint32_t x = 0; x < map.size; x++)
		{
			if (map.get_terrain_index(x, y) == formats::TerrainMap::no_terrain) continue;
			// counterclockwise from above
			const uint32_t first = y * corners_per_side + x;
			const std::array<uint32_t, 4> corners{first, first + 1, first + corners_per_side + 1, first + corners_per_side};
			const auto get_height = [&](std::size_t corner) { return mesh.vertices[corners[corner % 4]].position.z; };
			// split where the ground is flatter, which follows ridges and valleys
			const std::size_t start = std::abs(get_height(0) - get_height(2)) <= std::abs(get_height(1) - get_height(3)) ? 0 : 1;
			for (const std::size_t corner : {start, start + 1, start + 2, start, start + 2, start + 3})
			{
				if (replaced_cells.empty() || !replaced_cells[std::size_t(y) * map.size + x]) mesh.ground_indices.push_back(corners[corner % 4]);
			}
			if (std::ranges::any_of(corners, [&](uint32_t corner) { return mesh.vertices[corner].position.z < 0.0f; }))
			{
				for (const std::size_t corner : {0, 1, 2, 0, 2, 3}) mesh.water_indices.push_back(corners[corner]);
			}
		}
	}
	for (const glm::vec3& position : replacing_triangles)
	{
		mesh.ground_indices.push_back(uint32_t(mesh.vertices.size()));
		mesh.vertices.push_back({.position = position, .normal = glm::vec3(0.0f)});
	}
	for (std::size_t i = 0; i < mesh.ground_indices.size(); i += 3)
	{
		const std::array<uint32_t, 3> triangle{mesh.ground_indices[i], mesh.ground_indices[i + 1], mesh.ground_indices[i + 2]};
		const glm::vec3 origin = mesh.vertices[triangle[0]].position;
		const glm::vec3 normal = glm::cross(mesh.vertices[triangle[1]].position - origin, mesh.vertices[triangle[2]].position - origin);
		for (const uint32_t vertex : triangle) mesh.vertices[vertex].normal += normal;
	}
	return mesh;
}
} // namespace

void TerrainRenderer::declare_resources(vkte::ResourceDeclarations& declarations, vkte::MemoryManager& memory_manager, const vkte::FrameSettings& frame_settings)
{
	vkte::Pipeline::GraphicsSettings settings;
	settings.shaders.emplace_back("terrain.vert.slang", vk::ShaderStageFlagBits::eVertex);
	settings.shaders.emplace_back("terrain.frag.slang", vk::ShaderStageFlagBits::eFragment);
	settings.color_formats = {frame_settings.color_format};
	settings.depth_format = frame_settings.depth_format;
	settings.rasterization_samples = frame_settings.samples;
	settings.pcrs.emplace_back(vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0, uint32_t(sizeof(PushConstants)));
	ground_pipeline = declarations.add_pipeline(settings);
	settings.shaders.clear();
	settings.shaders.emplace_back("water.vert.slang", vk::ShaderStageFlagBits::eVertex);
	settings.shaders.emplace_back("water.frag.slang", vk::ShaderStageFlagBits::eFragment);
	settings.blend_mode = vkte::Pipeline::BlendMode::AlphaBlend;
	water_pipeline = declarations.add_pipeline(settings);

	const formats::PixelImage gray{.width = 1, .height = 1, .has_alpha = false, .pixels = {std::byte(160), std::byte(160), std::byte(160), std::byte(255)}};
	fallback_texture = add_texture(memory_manager, "fallback terrain texture", gray);
}

void TerrainRenderer::destruct(vkte::MemoryManager& memory_manager)
{
	destroy_terrain(memory_manager);
	memory_manager.destroy(fallback_texture);
	for (const BrightnessBuffer& buffer : brightness_buffers)
	{
		if (buffer.handle.valid()) memory_manager.destroy(buffer.handle);
	}
}

void TerrainRenderer::reserve_brightness(vkte::MemoryManager& memory_manager, uint32_t frame_index, std::size_t cell_count)
{
	BrightnessBuffer& buffer = brightness_buffers[frame_index];
	if (cell_count <= buffer.capacity) return;
	if (buffer.handle.valid()) memory_manager.destroy(buffer.handle);
	buffer.capacity = cell_count;
	vkte::Buffer::Settings settings;
	settings.byte_size = cell_count * sizeof(float);
	settings.usage_flags = vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress;
	settings.location = vkte::MemoryLocation::HostVisible;
	settings.queues = QueueFamilyFlags::Graphics;
	buffer.handle = memory_manager.add_bindless_buffer("terrain brightness", settings);
}

void TerrainRenderer::set_terrain(vkte::MemoryManager& memory_manager, const TerrainAsset& asset)
{
	destroy_terrain(memory_manager);
	// every index in the map needs an entry
	const std::size_t terrain_count = std::max<std::size_t>(asset.textures.size(), formats::TerrainMap::no_terrain);
	std::vector<TextureReference> references(terrain_count, TextureReference{.id = fallback_texture.id, .generation = fallback_texture.generation, .cell_counts = glm::vec2(1.0f)});
	for (std::size_t i = 0; i < asset.textures.size(); i++)
	{
		if (!asset.textures[i]) continue;
		const vkte::ImageHandle texture = textures.emplace_back(add_texture(memory_manager, "terrain texture", asset.textures[i]->image));
		references[i] = TextureReference{.id = texture.id, .generation = texture.generation, .cell_counts = asset.textures[i]->cell_counts};
	}
	first_water_texture = uint32_t(references.size());
	water_frame_count = uint32_t(asset.water_frames.size());
	is_space = asset.is_space;
	for (const formats::PixelImage& frame : asset.water_frames)
	{
		const vkte::ImageHandle texture = textures.emplace_back(add_texture(memory_manager, "water texture", frame));
		references.push_back(TextureReference{.id = texture.id, .generation = texture.generation, .cell_counts = glm::vec2(asset.water_cell_count)});
	}

	map_size = asset.map.size;
	constexpr vk::BufferUsageFlags storage_usage = vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress;
	texture_buffer = add_buffer(memory_manager, "terrain texture references", references, storage_usage);
	has_corner_terrain = !asset.corner_terrain_indices.empty();
	const std::vector<uint8_t>& terrain_indices = has_corner_terrain ? asset.corner_terrain_indices : asset.map.terrain_indices;
	cell_buffer = add_buffer(memory_manager, "terrain cells", std::vector<uint32_t>(terrain_indices.begin(), terrain_indices.end()), storage_usage);
	set_heights(memory_manager, asset.map, asset.replaced_cells, asset.replacing_triangles);
}

void TerrainRenderer::update_heights(vkte::MemoryManager& memory_manager, const formats::TerrainMap& map)
{
	set_heights(memory_manager, map, {}, {});
}

void TerrainRenderer::set_heights(vkte::MemoryManager& memory_manager, const formats::TerrainMap& map, const std::vector<bool>& replaced_cells, const std::vector<glm::vec3>& replacing_triangles)
{
	for (vkte::BufferHandle* const buffer : {&vertex_buffer, &index_buffer})
	{
		if (buffer->valid()) memory_manager.destroy(*buffer);
		*buffer = vkte::BufferHandle();
	}
	Mesh mesh = build_mesh(map, replaced_cells, replacing_triangles);
	ground_index_count = uint32_t(mesh.ground_indices.size());
	water_index_count = water_frame_count == 0 && !is_space ? 0 : uint32_t(mesh.water_indices.size());
	if (mesh.ground_indices.empty()) return;
	std::vector<uint32_t> indices = std::move(mesh.ground_indices);
	indices.insert(indices.end(), mesh.water_indices.begin(), mesh.water_indices.end());
	vertex_buffer = add_buffer(memory_manager, "terrain vertices", mesh.vertices, vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress);
	index_buffer = add_buffer(memory_manager, "terrain indices", indices, vk::BufferUsageFlagBits::eIndexBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress);
}

void TerrainRenderer::draw(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const TerrainView& view, vkte::BufferHandle shadow_map, vk::SampleCountFlagBits sample_count) const
{
	if (ground_index_count == 0) return;
	const vkte::BufferHandle brightness_buffer = brightness_buffers[engine.get_current_frame()].handle;
	const bool has_brightness = view.brightness.size() == std::size_t(map_size) * map_size;
	if (has_brightness) memory_manager.get_buffer(brightness_buffer).update_data(std::vector<float>(view.brightness.begin(), view.brightness.end()));
	const PushConstants push_constants{
		.view_projection = view.view_projection,
		.vertices_id = vertex_buffer.id,
		.vertices_generation = vertex_buffer.generation,
		.cells_id = cell_buffer.id,
		.cells_generation = cell_buffer.generation,
		.textures_id = texture_buffer.id,
		.textures_generation = texture_buffer.generation,
		.map_size = map_size,
		.first_water_texture = first_water_texture,
		.water_frame_count = water_frame_count,
		.seconds = view.seconds,
		.brightness_id = has_brightness ? brightness_buffer.id : cell_buffer.id,
		.brightness_generation = has_brightness ? brightness_buffer.generation : cell_buffer.generation,
		.flags = (has_brightness ? 1u : 0u) | (has_corner_terrain ? 2u : 0u),
		.shadow_map_id = shadow_map.id,
		.shadow_map_generation = shadow_map.generation
	};
	const auto draw_part = [&](vkte::PipelineHandle pipeline, uint32_t first_index, uint32_t index_count)
	{
		if (index_count == 0) return;
		engine.bind(cb, pipeline);
		set_sample_count(cb, sample_count);
		cb.pushConstants(engine.get_pipeline_layout(pipeline), vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0, sizeof(PushConstants), &push_constants);
		cb.drawIndexed(index_count, 1, first_index, 0, 0);
	};
	cb.bindIndexBuffer(memory_manager.get_buffer(index_buffer).get(), 0, vk::IndexType::eUint32);
	draw_part(ground_pipeline, 0, ground_index_count);
	draw_part(water_pipeline, ground_index_count, water_index_count);
}

void TerrainRenderer::destroy_terrain(vkte::MemoryManager& memory_manager)
{
	for (const vkte::ImageHandle& texture : textures) memory_manager.destroy(texture);
	textures.clear();
	for (vkte::BufferHandle* const buffer : {&texture_buffer, &cell_buffer, &vertex_buffer, &index_buffer})
	{
		if (buffer->valid()) memory_manager.destroy(*buffer);
		*buffer = vkte::BufferHandle();
	}
	ground_index_count = 0;
	water_index_count = 0;
}
} // namespace render
