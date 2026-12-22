#include "render/shadow_map.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "vkte/engine.hpp"
#include "vkte/image.hpp"

namespace render
{
namespace
{
constexpr vk::Format format = vk::Format::eD32Sfloat;
// what can be seen is between these heights, in cells
constexpr float min_height = -1.0f;
constexpr float max_height = 6.0f;
// what casts a shadow from outside of the screen is that much closer to the sun, at most
constexpr float caster_distance = 20.0f;
constexpr float bias_in_cells = 0.03f;

// laid out like in light_common.slang
struct GpuShadowMap
{
	std::array<glm::vec4, 3> rows;
	uint32_t image_id;
	uint32_t image_generation;
	float texel_size;
	float bias;
	uint32_t is_enabled;
};
static_assert(sizeof(GpuShadowMap) == 68);

// where the edges of the screen meet the lowest and the highest things
std::vector<glm::vec3> find_visible_corners(const glm::mat4& view_projection)
{
	const glm::mat4 inverse = glm::inverse(view_projection);
	const auto unproject = [&](float x, float y, float depth)
	{
		const glm::vec4 point = inverse * glm::vec4(x, y, depth, 1.0f);
		return glm::vec3(point) / point.w;
	};
	std::vector<glm::vec3> corners;
	for (const float x : {-1.0f, 1.0f})
	{
		for (const float y : {-1.0f, 1.0f})
		{
			const glm::vec3 near_point = unproject(x, y, 0.0f);
			const glm::vec3 way = unproject(x, y, 1.0f) - near_point;
			for (const float height : {min_height, max_height}) corners.push_back(near_point + std::clamp(way.z < 0.0f ? (height - near_point.z) / way.z : 1.0f, 0.0f, 1.0f) * way);
		}
	}
	return corners;
}
} // namespace

void ShadowMap::set_resolution(vkte::MemoryManager& memory_manager, uint32_t new_resolution)
{
	if (new_resolution == resolution) return;
	resolution = new_resolution;
	memory_manager.destroy(image);
	add_image(memory_manager);
}

void ShadowMap::add_image(vkte::MemoryManager& memory_manager)
{
	vkte::Image::Settings image_settings;
	image_settings.width = resolution;
	image_settings.height = resolution;
	image_settings.format = format;
	image_settings.usage_flags = vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eSampled;
	image_settings.queues = QueueFamilyFlags::Graphics;
	image_settings.sampler = {.filter = vk::Filter::eNearest, .address_mode_u = vk::SamplerAddressMode::eClampToEdge, .address_mode_v = vk::SamplerAddressMode::eClampToEdge, .max_anisotropy = 1.0f};
	image_settings.descriptor_layout = vk::ImageLayout::eShaderReadOnlyOptimal;
	image = memory_manager.add_bindless_image("shadow map", image_settings);
}

void ShadowMap::declare_resources(vkte::ResourceDeclarations&, vkte::MemoryManager& memory_manager, const vkte::FrameSettings&)
{
	add_image(memory_manager);
	for (vkte::BufferHandle& buffer : buffers)
	{
		vkte::Buffer::Settings settings;
		settings.byte_size = sizeof(GpuShadowMap);
		settings.usage_flags = vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress;
		settings.location = vkte::MemoryLocation::HostVisible;
		settings.queues = QueueFamilyFlags::Graphics;
		buffer = memory_manager.add_bindless_buffer("shadow map settings", settings);
	}
}

void ShadowMap::destruct(vkte::MemoryManager& memory_manager)
{
	memory_manager.destroy(image);
	for (const vkte::BufferHandle& buffer : buffers) memory_manager.destroy(buffer);
}

void ShadowMap::update(const vkte::Engine& engine, vkte::MemoryManager& memory_manager, const glm::mat4& view_projection, bool has_shadows)
{
	GpuShadowMap settings{.rows = {}, .image_id = image.id, .image_generation = image.generation, .texel_size = 0.0f, .bias = 0.0f, .is_enabled = has_shadows ? 1u : 0u};
	if (has_shadows)
	{
		// as in light_common.slang
		const glm::vec3 to_sun = glm::normalize(glm::vec3(-0.25f, -0.6f, 0.8f));
		const glm::vec3 right = glm::normalize(glm::cross(glm::vec3(0.0f, 0.0f, 1.0f), to_sun));
		const glm::vec3 up = glm::cross(to_sun, right);
		glm::vec3 lower(std::numeric_limits<float>::max());
		glm::vec3 upper(std::numeric_limits<float>::lowest());
		for (const glm::vec3& corner : find_visible_corners(view_projection))
		{
			const glm::vec3 position(glm::dot(corner, right), glm::dot(corner, up), -glm::dot(corner, to_sun));
			lower = glm::min(lower, position);
			upper = glm::max(upper, position);
		}
		lower.z -= caster_distance;
		// Moves in steps of whole texels and keeps its size while the camera moves, or the edges of the shadows would crawl.
		const float size = std::ceil(std::max(upper.x - lower.x, upper.y - lower.y) + 1.0f);
		const float texel_size = size / float(resolution);
		const glm::vec2 origin = glm::floor((glm::vec2(lower) + glm::vec2(upper) - size) / 2.0f / texel_size) * texel_size;
		const float depth = upper.z - lower.z;
		settings.rows = {
			glm::vec4(right * 2.0f / size, -2.0f * origin.x / size - 1.0f),
			glm::vec4(up * 2.0f / size, -2.0f * origin.y / size - 1.0f),
			glm::vec4(-to_sun / depth, -lower.z / depth)
		};
		settings.texel_size = texel_size;
		settings.bias = (bias_in_cells + texel_size) / depth;
		light_view_projection = glm::transpose(glm::mat4(settings.rows[0], settings.rows[1], settings.rows[2], glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)));
	}
	memory_manager.get_buffer(get_buffer(engine)).update_data(std::vector<GpuShadowMap>{settings});
}

void ShadowMap::begin(vkte::MemoryManager& memory_manager, vk::CommandBuffer cb) const
{
	vkte::Image& map = memory_manager.get_image(image);
	// the previous frame may still read it
	vkte::perform_image_layout_transition(cb, vkte::ImageTransitionDescription{
		.image = map.get_image(),
		.range = {.aspect = vk::ImageAspectFlagBits::eDepth},
		.old_layout = vk::ImageLayout::eUndefined,
		.new_layout = vk::ImageLayout::eDepthStencilAttachmentOptimal,
		.src_stage = vk::PipelineStageFlagBits2::eFragmentShader,
		.dst_stage = vk::PipelineStageFlagBits2::eEarlyFragmentTests | vk::PipelineStageFlagBits2::eLateFragmentTests,
		.dst_access = vk::AccessFlagBits2::eDepthStencilAttachmentRead | vk::AccessFlagBits2::eDepthStencilAttachmentWrite
	});
	vk::RenderingAttachmentInfo depth_attachment;
	depth_attachment.imageView = map.get_view();
	depth_attachment.imageLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal;
	depth_attachment.loadOp = vk::AttachmentLoadOp::eClear;
	depth_attachment.storeOp = vk::AttachmentStoreOp::eStore;
	depth_attachment.clearValue.depthStencil = vk::ClearDepthStencilValue(1.0f, 0);
	const vk::Rect2D area(vk::Offset2D(0, 0), vk::Extent2D(resolution, resolution));
	vk::RenderingInfo rendering_info;
	rendering_info.renderArea = area;
	rendering_info.layerCount = 1;
	rendering_info.pDepthAttachment = &depth_attachment;
	cb.beginRendering(rendering_info);
	cb.setViewportWithCount(vk::Viewport(0.0f, 0.0f, float(resolution), float(resolution), 0.0f, 1.0f));
	cb.setScissorWithCount(area);
}

void ShadowMap::end(vkte::MemoryManager& memory_manager, vk::CommandBuffer cb) const
{
	cb.endRendering();
	vkte::perform_image_layout_transition(cb, vkte::ImageTransitionDescription{
		.image = memory_manager.get_image(image).get_image(),
		.range = {.aspect = vk::ImageAspectFlagBits::eDepth},
		.old_layout = vk::ImageLayout::eDepthStencilAttachmentOptimal,
		.new_layout = vk::ImageLayout::eShaderReadOnlyOptimal,
		.src_stage = vk::PipelineStageFlagBits2::eEarlyFragmentTests | vk::PipelineStageFlagBits2::eLateFragmentTests,
		.src_access = vk::AccessFlagBits2::eDepthStencilAttachmentWrite,
		.dst_stage = vk::PipelineStageFlagBits2::eFragmentShader,
		.dst_access = vk::AccessFlagBits2::eShaderSampledRead
	});
}

vkte::BufferHandle ShadowMap::get_buffer(const vkte::Engine& engine) const
{
	return buffers[engine.get_current_frame()];
}
} // namespace render
