#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "formats/scenario.hpp"
#include "formats/sst.hpp"
#include "vkte/component.hpp"
#include "vkte/global_constants.hpp"
#include "vkte/resource_handles.hpp"
#include "vulkan/vulkan.hpp"

namespace vkte
{
class Engine;
}

namespace render
{
struct TerrainTexture
{
	formats::PixelImage image;
	// how many cells it covers in each direction before it repeats
	glm::vec2 cell_counts;
};

struct TerrainAsset
{
	formats::TerrainMap map;
	// by terrain index; what has none is drawn in gray
	std::vector<std::optional<TerrainTexture>> textures;
	// Per corner of the map's square, if the kinds of terrain belong to them; the map's own then only tell where there is ground.
	std::vector<uint8_t> corner_terrain_indices;
	// Cells of the map's square whose ground is made of these triangles instead, such as at cliffs: three positions each,
	// counterclockwise from above, in the map's coordinates. Without any, the first one can be empty.
	std::vector<bool> replaced_cells;
	std::vector<glm::vec3> replacing_triangles;
	// an animation; without it, there is no water
	std::vector<formats::PixelImage> water_frames;
	// how many cells its images cover in each direction before they repeat
	float water_cell_count = 1.0f;
	// stars instead of water
	bool is_space = false;
};

struct TerrainView
{
	glm::mat4 view_projection{1.0f};
	// for the water
	float seconds = 0.0f;
	// per cell of the map's square; empty for everywhere the same. It has to exist until the frame is recorded.
	std::span<const float> brightness;
};

// Draws the ground of a map, whose kinds of terrain blend into each other, and the water above it.
class TerrainRenderer : public vkte::Component
{
public:
	const char* name() const override { return "terrain_renderer"; }
	void declare_resources(vkte::ResourceDeclarations& declarations, vkte::MemoryManager& memory_manager, const vkte::FrameSettings& frame_settings) override;
	void destruct(vkte::MemoryManager& memory_manager) override;

	// replaces the previous one, whose resources live on until no frame uses them
	void set_terrain(vkte::MemoryManager& memory_manager, const TerrainAsset& asset);
	// nothing is drawn until the next one
	void remove_terrain(vkte::MemoryManager& memory_manager) { destroy_terrain(memory_manager); }
	// for the same map with other heights, if no cells are replaced
	void update_heights(vkte::MemoryManager& memory_manager, const formats::TerrainMap& map);
	// makes room for the brightness; has to come before the engine begins the frame
	void reserve_brightness(vkte::MemoryManager& memory_manager, uint32_t frame_index, std::size_t cell_count);
	void draw(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const TerrainView& view, vkte::BufferHandle shadow_map, vk::SampleCountFlagBits sample_count) const;

private:
	struct BrightnessBuffer
	{
		vkte::BufferHandle handle;
		std::size_t capacity = 0;
	};

	vkte::PipelineHandle ground_pipeline;
	vkte::PipelineHandle water_pipeline;
	vkte::ImageHandle fallback_texture;
	std::vector<vkte::ImageHandle> textures;
	// those of the terrain, then the frames of the water
	vkte::BufferHandle texture_buffer;
	vkte::BufferHandle cell_buffer;
	vkte::BufferHandle vertex_buffer;
	// the triangles of the ground, then those of the water
	vkte::BufferHandle index_buffer;
	// for each frame in flight
	std::array<BrightnessBuffer, vkte::frames_in_flight> brightness_buffers;
	uint32_t map_size = 0;
	uint32_t ground_index_count = 0;
	uint32_t water_index_count = 0;
	uint32_t first_water_texture = 0;
	uint32_t water_frame_count = 0;
	bool is_space = false;
	bool has_corner_terrain = false;

	void set_heights(vkte::MemoryManager& memory_manager, const formats::TerrainMap& map, const std::vector<bool>& replaced_cells, const std::vector<glm::vec3>& replacing_triangles);
	void destroy_terrain(vkte::MemoryManager& memory_manager);
};
} // namespace render
