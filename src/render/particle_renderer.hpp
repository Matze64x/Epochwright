#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <glm/glm.hpp>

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
// An image somewhere in the world, such as a puff of smoke.
struct Particle
{
	enum class Facing : uint8_t
	{
		// turned to the viewer
		Viewer,
		// the image's right side points along the direction, and it is turned to the viewer around it
		Direction,
		// lies flat
		Ground
	};

	glm::vec3 position{0.0f};
	// from the middle to the edges
	float radius = 1.0f;
	Facing facing = Facing::Viewer;
	// of length 1
	glm::vec3 direction{1.0f, 0.0f, 0.0f};
	// how much longer it is that way than across
	float stretch = 1.0f;
	// in the plane of the image, in radians
	float rotation = 0.0f;
	glm::vec4 color{1.0f};
	// from ParticleRenderer::add_image()
	uint32_t image = 0;
	// Adds light instead of covering what is behind it.
	bool is_glowing = false;
};

// Draws particles over everything else in the world.
class ParticleRenderer : public vkte::Component
{
public:
	const char* name() const override { return "particle_renderer"; }
	void declare_resources(vkte::ResourceDeclarations& declarations, vkte::MemoryManager& memory_manager, const vkte::FrameSettings& frame_settings) override;
	void destruct(vkte::MemoryManager& memory_manager) override;

	// returns what Particle::image refers to
	uint32_t add_image(vkte::MemoryManager& memory_manager, const formats::PixelImage& image);
	void clear_images(vkte::MemoryManager& memory_manager);
	// makes room for them; has to come before the engine begins the frame
	void reserve(vkte::MemoryManager& memory_manager, uint32_t frame_index, std::size_t particle_count);
	void draw(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const glm::mat4& view_projection, std::span<const Particle> particles, vk::SampleCountFlagBits sample_count) const;

private:
	struct ParticleBuffer
	{
		vkte::BufferHandle handle;
		std::size_t capacity = 0;
	};

	vkte::PipelineHandle covering_pipeline;
	vkte::PipelineHandle glowing_pipeline;
	std::vector<vkte::ImageHandle> images;
	std::array<ParticleBuffer, vkte::frames_in_flight> buffers;
};
} // namespace render
