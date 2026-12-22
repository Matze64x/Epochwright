#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "formats/cem.hpp"
#include "formats/sst.hpp"
#include "vkte/component.hpp"
#include "vkte/resource_handles.hpp"
#include "vulkan/vulkan.hpp"

namespace vkte
{
class Engine;
}

namespace render
{
// a model with the textures of its materials
struct ModelAsset
{
	formats::CemModel model;
	std::vector<formats::SstTexture> textures;
	// from the texture names in the model's materials to indices of textures; a material without one is drawn in gray
	std::map<std::string, std::size_t> texture_indices;
};

struct ModelView
{
	glm::mat4 view_projection{1.0f};
	// in animation frames, wraps around at the end
	float animation_position = 0.0f;
	glm::vec3 player_color{1.0f};
};

// Draws a single model in its finest level of detail.
class ModelRenderer : public vkte::Component
{
public:
	const char* name() const override { return "model_renderer"; }
	void declare_resources(vkte::ResourceDeclarations& declarations, vkte::MemoryManager& memory_manager, const vkte::FrameSettings& frame_settings) override;
	void destruct(vkte::MemoryManager& memory_manager) override;

	// replaces the previous model, whose resources live on until no frame uses them
	void set_model(vkte::MemoryManager& memory_manager, const ModelAsset& asset);
	void draw(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const ModelView& view) const;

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
		vkte::ImageHandle texture;
		bool has_player_color;
	};

	vkte::PipelineHandle pipeline;
	vkte::ImageHandle fallback_texture;
	vkte::BufferHandle vertex_buffer;
	vkte::BufferHandle index_buffer;
	std::vector<vkte::ImageHandle> textures;
	std::vector<Draw> draws;

	void destroy_model(vkte::MemoryManager& memory_manager);
	void add_draws(const ModelAsset& asset, const formats::CemModel& model, std::vector<formats::CemVertex>& vertices, std::vector<uint32_t>& indices);
};
} // namespace render
