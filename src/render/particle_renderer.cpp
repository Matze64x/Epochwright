#include "render/particle_renderer.hpp"

#include <algorithm>
#include <cmath>

#include "render/multisampling.hpp"
#include "render/texture_upload.hpp"
#include "vkte/engine.hpp"

namespace render
{
namespace
{
// laid out like in particle_common.slang
struct GpuParticle
{
	glm::vec3 center;
	glm::vec3 right;
	glm::vec3 up;
	glm::vec4 color;
	uint32_t image_id;
	uint32_t image_generation;
	glm::vec3 view_direction;
	float depth_offset;
};
static_assert(sizeof(GpuParticle) == 76);

struct PushConstants
{
	glm::mat4 view_projection;
	uint32_t particles_id;
	uint32_t particles_generation;
};
static_assert(sizeof(PushConstants) == 72);
} // namespace

void ParticleRenderer::declare_resources(vkte::ResourceDeclarations& declarations, vkte::MemoryManager&, const vkte::FrameSettings& frame_settings)
{
	vkte::Pipeline::GraphicsSettings settings;
	settings.shaders.emplace_back("particle.vert.slang", vk::ShaderStageFlagBits::eVertex);
	settings.shaders.emplace_back("particle.frag.slang", vk::ShaderStageFlagBits::eFragment);
	settings.color_formats = {frame_settings.color_format};
	settings.depth_format = frame_settings.depth_format;
	settings.rasterization_samples = frame_settings.samples;
	settings.pcrs.emplace_back(vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0, uint32_t(sizeof(PushConstants)));
	settings.blend_mode = vkte::Pipeline::BlendMode::AlphaBlend;
	covering_pipeline = declarations.add_pipeline(settings);
	settings.blend_mode = vkte::Pipeline::BlendMode::Additive;
	glowing_pipeline = declarations.add_pipeline(settings);
}

void ParticleRenderer::destruct(vkte::MemoryManager& memory_manager)
{
	clear_images(memory_manager);
	for (const ParticleBuffer& buffer : buffers)
	{
		if (buffer.handle.valid()) memory_manager.destroy(buffer.handle);
	}
}

uint32_t ParticleRenderer::add_image(vkte::MemoryManager& memory_manager, const formats::PixelImage& image)
{
	images.push_back(add_texture(memory_manager, "particle", image));
	return uint32_t(images.size() - 1);
}

void ParticleRenderer::clear_images(vkte::MemoryManager& memory_manager)
{
	for (const vkte::ImageHandle& image : images) memory_manager.destroy(image);
	images.clear();
}

void ParticleRenderer::reserve(vkte::MemoryManager& memory_manager, uint32_t frame_index, std::size_t particle_count)
{
	ParticleBuffer& buffer = buffers[frame_index];
	if (particle_count <= buffer.capacity) return;
	if (buffer.handle.valid()) memory_manager.destroy(buffer.handle);
	buffer.capacity = std::max(particle_count, buffer.capacity * 2);
	vkte::Buffer::Settings settings;
	settings.byte_size = buffer.capacity * sizeof(GpuParticle);
	settings.usage_flags = vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress;
	settings.location = vkte::MemoryLocation::HostVisible;
	settings.queues = QueueFamilyFlags::Graphics;
	buffer.handle = memory_manager.add_bindless_buffer("particles", settings);
}

void ParticleRenderer::draw(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const glm::mat4& view_projection, std::span<const Particle> particles, vk::SampleCountFlagBits sample_count) const
{
	if (particles.empty()) return;
	const glm::mat4 rows = glm::transpose(view_projection);
	const glm::vec3 view_right = glm::normalize(glm::vec3(rows[0]));
	const glm::vec3 view_up = glm::normalize(glm::vec3(rows[1]));
	const glm::vec3 view_forward = glm::normalize(glm::vec3(rows[3]));

	// those that cover others from back to front, then the ones that glow, whose order doesn't matter
	std::vector<const Particle*> sorted;
	sorted.reserve(particles.size());
	for (const Particle& particle : particles) sorted.push_back(&particle);
	const auto glowing = std::ranges::stable_partition(sorted, [](const Particle* particle) { return !particle->is_glowing; });
	const std::size_t covering_count = std::size_t(glowing.begin() - sorted.begin());
	std::ranges::stable_sort(sorted.begin(), glowing.begin(), std::ranges::greater(), [&](const Particle* particle) { return glm::dot(view_forward, particle->position); });

	std::vector<GpuParticle> gpu_particles;
	gpu_particles.reserve(sorted.size());
	for (const Particle* const particle : sorted)
	{
		glm::vec3 right = view_right;
		glm::vec3 up = view_up;
		if (particle->facing == Particle::Facing::Ground)
		{
			right = glm::vec3(1.0f, 0.0f, 0.0f);
			up = glm::vec3(0.0f, 1.0f, 0.0f);
		}
		else if (particle->facing == Particle::Facing::Direction)
		{
			right = particle->direction;
			const glm::vec3 side = glm::cross(right, view_forward);
			// there is nothing to see of it from the front
			up = glm::length(side) > 0.01f ? glm::normalize(side) : view_up;
		}
		const float cosine = std::cos(particle->rotation) * particle->radius;
		const float sine = std::sin(particle->rotation) * particle->radius;
		const vkte::ImageHandle image = images.at(particle->image);
		gpu_particles.push_back({.center = particle->position, .right = (right * cosine + up * sine) * particle->stretch, .up = up * cosine - right * sine, .color = particle->color, .image_id = image.id, .image_generation = image.generation, .view_direction = -view_forward, .depth_offset = particle->facing == Particle::Facing::Viewer ? particle->radius : 0.0f});
	}
	const vkte::BufferHandle buffer = buffers[engine.get_current_frame()].handle;
	memory_manager.get_buffer(buffer).update_data(gpu_particles);

	const PushConstants push_constants{.view_projection = view_projection, .particles_id = buffer.id, .particles_generation = buffer.generation};
	const auto draw_part = [&](vkte::PipelineHandle pipeline, std::size_t first, std::size_t count)
	{
		if (count == 0) return;
		engine.bind(cb, pipeline);
		set_sample_count(cb, sample_count);
		cb.pushConstants(engine.get_pipeline_layout(pipeline), vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0, sizeof(PushConstants), &push_constants);
		cb.draw(6, uint32_t(count), 0, uint32_t(first));
	};
	draw_part(covering_pipeline, 0, covering_count);
	draw_part(glowing_pipeline, covering_count, sorted.size() - covering_count);
}
} // namespace render
