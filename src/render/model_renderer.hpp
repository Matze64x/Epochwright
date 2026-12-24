#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "formats/cem.hpp"
#include "formats/sst.hpp"
#include "render/tile_grid.hpp"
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
// The names of materials that have the player's color. The texture of the first is gray and gets multiplied with it.
constexpr std::string_view player_color_material = "player color";
// That of the second has how much of the color is added to each pixel in its alpha channel: none for 255, all of it for 128, and
// below that the pixel is transparent.
constexpr std::string_view player_mask_material = "player mask";

// a model with its texture
struct ModelAsset
{
	formats::CemModel model;
	// without one, it is drawn in gray
	std::optional<formats::SstTexture> texture;
	bool casts_shadow = true;
};

enum class ModelLayer : uint8_t
{
	Normal,
	// hides units, which get an outline then
	Building,
	Unit,
	// is seen through the water
	Submerged
};
constexpr std::size_t model_layer_count = 4;

// a model somewhere in the world
struct ModelInstance
{
	// among the models of the renderer
	uint32_t model_index = 0;
	glm::mat4 transform{1.0f};
	glm::vec3 player_color{1.0f};
	// the pose, between two of the model's frames; what has fewer frames starts over
	uint32_t frame = 0;
	uint32_t next_frame = 0;
	float frame_blend = 0.0f;
	float brightness = 1.0f;
	// colors all of it
	glm::vec3 tint{1.0f};
	ModelLayer layer = ModelLayer::Normal;
	// how far its turrets are turned, in radians
	float turret_angle = 0.0f;
	// how far the doors of gates are open, from 0 to 1
	float door_opening = 0.0f;
};

// where a gun shoots from, in the world
struct Muzzle
{
	glm::vec3 position;
	glm::vec3 direction;
};

// places that models tell for effects
enum class ModelPoint : uint8_t
{
	// where it burns when it is damaged
	Fire,
	Chimney
};

struct ModelView
{
	glm::mat4 view_projection{1.0f};
	// is multiplied with that of the instances
	glm::vec3 player_color{1.0f};
	// has to exist until the frame is recorded
	std::span<const ModelInstance> instances;
	// how far rotors and the like have turned
	float seconds = 0.0f;
};

// Draws any number of models, each of them any number of times, in their finest level of detail.
class ModelRenderer : public vkte::Component
{
public:
	const char* name() const override { return "model_renderer"; }
	void declare_resources(vkte::ResourceDeclarations& declarations, vkte::MemoryManager& memory_manager, const vkte::FrameSettings& frame_settings) override;
	void destruct(vkte::MemoryManager& memory_manager) override;

	// returns what ModelInstance::model_index refers to
	uint32_t add_model(vkte::MemoryManager& memory_manager, const ModelAsset& asset);
	// in its pose; empty if the model doesn't tell
	std::vector<Muzzle> find_muzzles(const ModelInstance& instance) const;
	// in the world; empty if the model doesn't tell
	std::vector<glm::vec3> find_points(const ModelInstance& instance, ModelPoint kind) const;
	// their resources live on until no frame uses them
	void clear_models(vkte::MemoryManager& memory_manager);
	// makes room for the instances; has to come before the engine begins the frame
	void reserve_instances(vkte::MemoryManager& memory_manager, uint32_t frame_index, std::size_t instance_count);
	// has to come before the others, once per frame
	void update_instances(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, const ModelView& view, const std::optional<glm::mat4>& light_view_projection, vk::Extent2D extent);
	// where units can be behind buildings; none if there are no such units
	const std::optional<TileGrid>& get_hidden_tiles() const { return hidden_tiles; }
	void draw(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view, vkte::BufferHandle shadow_map, vk::SampleCountFlagBits sample_count) const;
	// those that are under water, after the water
	void draw_submerged(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view, vkte::BufferHandle shadow_map, vk::SampleCountFlagBits sample_count) const;
	// only their depth
	void draw_buildings(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view) const;
	// into the mask for the outlines, compared with that depth
	void draw_unit_mask(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view) const;
	// into the shadow map
	void draw_shadows(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view, const glm::mat4& light_view_projection, vkte::BufferHandle shadow_map) const;

private:
	enum class Pass : uint8_t
	{
		Normal,
		Submerged,
		Shadows,
		// for the outlines
		Buildings,
		HiddenUnits,
		VisibleUnits
	};

	struct Draw
	{
		uint32_t first_index;
		uint32_t index_count;
		// the draw's indices count from this vertex of its part
		uint32_t vertex_offset;
		// the frames of the draw's part follow one another, after one vertex that tells how it turns
		uint32_t first_vertex;
		uint32_t vertex_count;
		uint32_t frame_count;
		vkte::ImageHandle texture;
		bool has_player_color;
		bool has_player_mask;
		// without holes, so that it doesn't have to be looked for them
		bool is_opaque;
	};

	struct Model
	{
		struct Muzzle
		{
			// by frame
			std::vector<glm::vec3> positions;
			// if it is on one, around which it turns
			std::optional<glm::vec3> turret_position;
		};
		vkte::BufferHandle vertex_buffer;
		vkte::BufferHandle index_buffer;
		// the images of its texture
		std::vector<vkte::ImageHandle> textures;
		// the lowest alpha of each, from 0 to 1
		std::vector<float> lowest_opacities;
		std::vector<Draw> draws;
		std::vector<Muzzle> muzzles;
		// those in the first frame, as only buildings have them
		std::vector<std::pair<ModelPoint, glm::vec3>> points;
		bool casts_shadow = true;
		// a sphere around all of its frames, for leaving out what can't be seen
		glm::vec3 center{0.0f};
		float radius = 0.0f;
	};
	struct InstanceBuffer
	{
		vkte::BufferHandle handle;
		std::size_t capacity = 0;
	};

	vkte::PipelineHandle pipeline;
	vkte::PipelineHandle shadow_pipeline;
	// for textures without holes, whose pixels needn't be looked at
	vkte::PipelineHandle opaque_pipeline;
	vkte::PipelineHandle opaque_shadow_pipeline;
	vkte::PipelineHandle mask_pipeline;
	vkte::ImageHandle fallback_texture;
	std::vector<Model> models;
	// one per frame in flight, as the instances change all the time
	std::array<InstanceBuffer, vkte::frames_in_flight> instance_buffers;
	// Those of this frame that can be seen are sorted by model; where each one's start, and the end. Then come those whose shadows can be seen.
	std::vector<uint32_t> first_instances;
	std::vector<uint32_t> first_shadows;
	// then those in front of and behind each other where units are hidden
	std::vector<uint32_t> first_outlined;
	std::optional<TileGrid> hidden_tiles;

	struct Geometry
	{
		std::vector<formats::CemVertex> vertices;
		// of all frames
		glm::vec3 lower{std::numeric_limits<float>::max()};
		glm::vec3 upper{std::numeric_limits<float>::lowest()};
		std::vector<uint32_t> indices;
	};

	void draw_models(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view, vkte::BufferHandle shadow_map, vk::SampleCountFlagBits sample_count, Pass pass) const;
	// with the transforms of the parent's frames, which its parts follow
	// the first vertex of the turret that the part is on, if there is one
	void find_hidden_tiles(const ModelView& view, std::span<const uint32_t> seen, vk::Extent2D extent);
	void add_draws(const formats::CemModel& part, std::span<const glm::mat4> parent_transforms, std::optional<formats::CemVertex> turret, Model& model, Geometry& geometry) const;
};
} // namespace render
