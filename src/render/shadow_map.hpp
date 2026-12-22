#pragma once

#include <array>
#include <cstdint>

#include <glm/glm.hpp>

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
// What the sun sees of the part of the map that is on the screen, to find out what is in the shadow.
class ShadowMap : public vkte::Component
{
public:
	const char* name() const override { return "shadow_map"; }
	void declare_resources(vkte::ResourceDeclarations& declarations, vkte::MemoryManager& memory_manager, const vkte::FrameSettings& frame_settings) override;
	void destruct(vkte::MemoryManager& memory_manager) override;

	// in both directions; the old one lives on until no frame uses it
	void set_resolution(vkte::MemoryManager& memory_manager, uint32_t new_resolution);
	// Chooses what it covers and tells the shaders. Without shadows, begin() and end() must not be called.
	void update(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, const glm::mat4& view_projection, bool has_shadows);
	// what is drawn between them casts a shadow
	void begin(vkte::MemoryManager& memory_manager, vk::CommandBuffer cb) const;
	void end(vkte::MemoryManager& memory_manager, vk::CommandBuffer cb) const;
	const glm::mat4& get_view_projection() const { return light_view_projection; }
	// light.ShadowMap for the shaders
	vkte::BufferHandle get_buffer(const vkte::Engine& engine) const;

private:
	vkte::ImageHandle image;
	uint32_t resolution = 4096;
	std::array<vkte::BufferHandle, vkte::frames_in_flight> buffers;
	glm::mat4 light_view_projection{1.0f};

	void add_image(vkte::MemoryManager& memory_manager);
};
} // namespace render
