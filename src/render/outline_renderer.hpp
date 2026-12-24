#pragma once

#include <functional>

#include "render/tile_grid.hpp"
#include "vkte/component.hpp"
#include "vkte/resource_handles.hpp"
#include "vulkan/vulkan.hpp"

namespace vkte
{
class Engine;
}

namespace render
{
// Lines around units that are behind buildings. What is hidden is drawn into an image of its own first, and its edges on top of the picture later.
class OutlineRenderer : public vkte::Component
{
public:
	const char* name() const override { return "outline_renderer"; }
	void declare_resources(vkte::ResourceDeclarations& declarations, vkte::MemoryManager& memory_manager, const vkte::FrameSettings& frame_settings) override;
	void destruct(vkte::MemoryManager& memory_manager) override;

	// as large as the window; the GPU must not use the old ones anymore
	void resize(vkte::MemoryManager& memory_manager, vk::Extent2D new_extent);
	// draw_obstacles only writes the depth, draw_units compares with it
	void draw_mask(vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const std::function<void()>& draw_obstacles, const std::function<void()>& draw_units) const;
	// only in the tiles where something can be hidden, by row
	void draw(const vkte::Engine& engine, vk::CommandBuffer cb, const TileGrid& tiles) const;

private:
	vkte::PipelineHandle pipeline;
	vkte::ImageHandle mask;
	vkte::ImageHandle depth;
	vk::Extent2D extent;

	void destroy_images(vkte::MemoryManager& memory_manager);
};
} // namespace render
