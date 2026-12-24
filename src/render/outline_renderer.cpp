#include "render/outline_renderer.hpp"

#include <algorithm>
#include <vector>

#include <glm/glm.hpp>

#include "vkte/engine.hpp"
#include "vkte/image.hpp"

namespace render
{
namespace
{
constexpr vk::Format mask_format = vk::Format::eR8G8B8A8Unorm;
constexpr vk::Format depth_format = vk::Format::eD32Sfloat;
// of the lines, for a window that is this high
constexpr float line_width = 1.8f;
constexpr float usual_height = 1080.0f;
constexpr vk::PipelineStageFlags2 depth_stages = vk::PipelineStageFlagBits2::eEarlyFragmentTests | vk::PipelineStageFlagBits2::eLateFragmentTests;

// laid out like in outline.frag.slang
struct PushConstants
{
	uint32_t mask_id;
	uint32_t mask_generation;
	glm::ivec2 size;
	float width;
	uint32_t tile_size;
	uint32_t column_count;
};
static_assert(sizeof(PushConstants) == 28);
} // namespace

void OutlineRenderer::declare_resources(vkte::ResourceDeclarations& declarations, vkte::MemoryManager&, const vkte::FrameSettings& frame_settings)
{
	vkte::Pipeline::GraphicsSettings settings;
	settings.shaders.emplace_back("outline.vert.slang", vk::ShaderStageFlagBits::eVertex);
	settings.shaders.emplace_back("outline.frag.slang", vk::ShaderStageFlagBits::eFragment);
	settings.color_formats = {frame_settings.color_format};
	settings.depth_format = frame_settings.depth_format;
	settings.pcrs.emplace_back(vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0, uint32_t(sizeof(PushConstants)));
	settings.blend_mode = vkte::Pipeline::BlendMode::AlphaBlend;
	pipeline = declarations.add_pipeline(settings);
}

void OutlineRenderer::destruct(vkte::MemoryManager& memory_manager)
{
	destroy_images(memory_manager);
}

void OutlineRenderer::destroy_images(vkte::MemoryManager& memory_manager)
{
	for (vkte::ImageHandle* const image : {&mask, &depth})
	{
		if (image->valid()) memory_manager.destroy(*image);
		*image = vkte::ImageHandle();
	}
}

void OutlineRenderer::resize(vkte::MemoryManager& memory_manager, vk::Extent2D new_extent)
{
	destroy_images(memory_manager);
	extent = new_extent;
	vkte::Image::Settings settings;
	settings.width = extent.width;
	settings.height = extent.height;
	settings.queues = QueueFamilyFlags::Graphics;
	settings.sampler = {.filter = vk::Filter::eNearest, .address_mode_u = vk::SamplerAddressMode::eClampToEdge, .address_mode_v = vk::SamplerAddressMode::eClampToEdge, .max_anisotropy = 1.0f};
	settings.descriptor_layout = vk::ImageLayout::eShaderReadOnlyOptimal;
	settings.format = mask_format;
	settings.usage_flags = vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled;
	mask = memory_manager.add_bindless_image("outline mask", settings);
	settings.format = depth_format;
	settings.usage_flags = vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eSampled;
	depth = memory_manager.add_bindless_image("outline depth", settings);
}

void OutlineRenderer::draw_mask(vkte::MemoryManager& memory_manager, vk::CommandBuffer cb, const std::function<void()>& draw_obstacles, const std::function<void()>& draw_units) const
{
	vkte::Image& mask_image = memory_manager.get_image(mask);
	vkte::Image& depth_image = memory_manager.get_image(depth);
	// the previous frame may still use them
	vkte::perform_image_layout_transition(cb, std::vector<vkte::ImageTransitionDescription>{
		{
			.image = mask_image.get_image(),
			.old_layout = vk::ImageLayout::eUndefined,
			.new_layout = vk::ImageLayout::eColorAttachmentOptimal,
			.src_stage = vk::PipelineStageFlagBits2::eFragmentShader,
			.dst_stage = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
			.dst_access = vk::AccessFlagBits2::eColorAttachmentWrite
		},
		{
			.image = depth_image.get_image(),
			.range = {.aspect = vk::ImageAspectFlagBits::eDepth},
			.old_layout = vk::ImageLayout::eUndefined,
			.new_layout = vk::ImageLayout::eDepthStencilAttachmentOptimal,
			.src_stage = depth_stages,
			.src_access = vk::AccessFlagBits2::eDepthStencilAttachmentWrite,
			.dst_stage = depth_stages,
			.dst_access = vk::AccessFlagBits2::eDepthStencilAttachmentRead | vk::AccessFlagBits2::eDepthStencilAttachmentWrite
		}
	});
	vk::RenderingAttachmentInfo depth_attachment;
	depth_attachment.imageView = depth_image.get_view();
	depth_attachment.imageLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal;
	depth_attachment.loadOp = vk::AttachmentLoadOp::eClear;
	depth_attachment.storeOp = vk::AttachmentStoreOp::eStore;
	depth_attachment.clearValue.depthStencil = vk::ClearDepthStencilValue(1.0f, 0);
	vk::RenderingInfo rendering_info;
	rendering_info.renderArea = vk::Rect2D(vk::Offset2D(0, 0), extent);
	rendering_info.layerCount = 1;
	rendering_info.pDepthAttachment = &depth_attachment;
	const auto draw_with = [&](const std::function<void()>& draw_models)
	{
		cb.beginRendering(rendering_info);
		// flipped like the picture itself
		cb.setViewportWithCount(vk::Viewport(0.0f, float(extent.height), float(extent.width), -float(extent.height), 0.0f, 1.0f));
		cb.setScissorWithCount(rendering_info.renderArea);
		draw_models();
		cb.endRendering();
	};
	draw_with(draw_obstacles);
	vkte::perform_image_layout_transition(cb, vkte::ImageTransitionDescription{
		.image = depth_image.get_image(),
		.range = {.aspect = vk::ImageAspectFlagBits::eDepth},
		.old_layout = vk::ImageLayout::eDepthStencilAttachmentOptimal,
		.new_layout = vk::ImageLayout::eDepthStencilAttachmentOptimal,
		.src_stage = depth_stages,
		.src_access = vk::AccessFlagBits2::eDepthStencilAttachmentWrite,
		.dst_stage = depth_stages,
		.dst_access = vk::AccessFlagBits2::eDepthStencilAttachmentRead | vk::AccessFlagBits2::eDepthStencilAttachmentWrite
	});
	vk::RenderingAttachmentInfo color_attachment;
	color_attachment.imageView = mask_image.get_view();
	color_attachment.imageLayout = vk::ImageLayout::eColorAttachmentOptimal;
	color_attachment.loadOp = vk::AttachmentLoadOp::eClear;
	color_attachment.storeOp = vk::AttachmentStoreOp::eStore;
	color_attachment.clearValue.color = vk::ClearColorValue(std::array<float, 4>{});
	rendering_info.setColorAttachments(color_attachment);
	depth_attachment.loadOp = vk::AttachmentLoadOp::eLoad;
	draw_with(draw_units);
	vkte::perform_image_layout_transition(cb, vkte::ImageTransitionDescription{
		.image = mask_image.get_image(),
		.old_layout = vk::ImageLayout::eColorAttachmentOptimal,
		.new_layout = vk::ImageLayout::eShaderReadOnlyOptimal,
		.src_stage = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
		.src_access = vk::AccessFlagBits2::eColorAttachmentWrite,
		.dst_stage = vk::PipelineStageFlagBits2::eFragmentShader,
		.dst_access = vk::AccessFlagBits2::eShaderSampledRead
	});
}

void OutlineRenderer::draw(const vkte::Engine& engine, vk::CommandBuffer cb, const TileGrid& tiles) const
{
	const PushConstants push_constants{
		.mask_id = mask.id,
		.mask_generation = mask.generation,
		.size = {int(extent.width), int(extent.height)},
		.width = std::max(line_width * float(extent.height) / usual_height, 1.0f),
		.tile_size = TileGrid::tile_size,
		.column_count = tiles.column_count
	};
	engine.bind(cb, pipeline);
	cb.setDepthTestEnable(VK_FALSE);
	cb.pushConstants(engine.get_pipeline_layout(pipeline), vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment, 0, sizeof(PushConstants), &push_constants);
	for (uint32_t row = 0; row < tiles.row_count; row++)
	{
		uint32_t column = 0;
		while (column < tiles.column_count)
		{
			const uint32_t first = column;
			while (column < tiles.column_count && tiles.tiles[row * tiles.column_count + column]) column++;
			if (column > first) cb.draw(6, column - first, 0, row * tiles.column_count + first);
			else column++;
		}
	}
}
} // namespace render
