#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "formats/cem.hpp"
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
// a model with its texture
struct ModelAsset
{
	formats::CemModel model;
	// without one, it is drawn in gray
	std::optional<formats::SstTexture> texture;
};

// a model somewhere in the world
struct ModelInstance
{
	// among the models of the renderer
	uint32_t model_index = 0;
	glm::mat4 transform{1.0f};
	glm::vec3 player_color{1.0f};
	// is added to that of the view, so that not everything moves in step
	float animation_position = 0.0f;
};

struct ModelView
{
	glm::mat4 view_projection{1.0f};
	// in animation frames, wraps around at the end
	float animation_position = 0.0f;
	// is multiplied with that of the instances
	glm::vec3 player_color{1.0f};
	// has to exist until the frame is recorded
	std::span<const ModelInstance> instances;
};

// Draws any number of models, each of them any number of times, in their finest level of detail.
class ModelRenderer : public vkte::Component
{
public:
	const char* name() const override { return "model_renderer"; }
	void declare_resources(vkte::ResourceDeclarations& declarations, vkte::MemoryManager& memory_manager, const vkte::FrameSettings& frame_settings) override;
	void destruct(vkte::MemoryManager& memory_manager) override;

	// replaces the previous models, whose resources live on until no frame uses them
	void set_models(vkte::MemoryManager& memory_manager, std::span<const ModelAsset> assets);
	// makes room for the instances; has to come before the engine begins the frame
	void reserve_instances(vkte::MemoryManager& memory_manager, uint32_t frame_index, std::size_t instance_count);
	void draw(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view);

private:
	struct Draw
	{
		uint32_t first_index;
		uint32_t index_count;
		// the draw's indices count from this vertex of its part
		uint32_t vertex_offset;
		// the frames of the draw's part follow one another
		uint32_t first_vertex;
		uint32_t vertex_count;
		uint32_t frame_count;
		uint32_t model_index;
		vkte::ImageHandle texture;
		bool has_player_color;
	};

	struct InstanceBuffer
	{
		vkte::BufferHandle handle;
		std::size_t capacity = 0;
	};

	vkte::PipelineHandle pipeline;
	vkte::ImageHandle fallback_texture;
	vkte::BufferHandle vertex_buffer;
	vkte::BufferHandle index_buffer;
	std::size_t model_count = 0;
	// one per frame in flight, as the instances change all the time
	std::array<InstanceBuffer, vkte::frames_in_flight> instance_buffers;
	// the images of the models' textures
	std::vector<vkte::ImageHandle> textures;
	std::vector<Draw> draws;

	struct Geometry
	{
		std::vector<formats::CemVertex> vertices;
		std::vector<uint32_t> indices;
	};

	void destroy_models(vkte::MemoryManager& memory_manager);
	void add_draws(const formats::CemModel& model, std::span<const vkte::ImageHandle> model_textures, uint32_t model_index, Geometry& geometry);
};
} // namespace render
