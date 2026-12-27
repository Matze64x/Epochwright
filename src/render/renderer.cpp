#include "render/renderer.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <format>
#include <fstream>
#include <stdexcept>

#include <imgui.h>
// ImGui with Vulkan's types
#include <vulkan/vulkan.h>
#include <backends/imgui_impl_vulkan.h>

#include "render/texture_upload.hpp"
#include "vkte/image.hpp"
#include "vkte/vkte_log.hpp"

namespace render
{
namespace
{
constexpr std::array<float, 4> background_color{0.0f, 0.0f, 0.0f, 1.0f};

// always limited, as thousands of pictures of a simple menu would only heat up the GPU
constexpr float max_frame_rate = 1000.0f;

vkte::PresentSettings to_present_settings(FrameRate frame_rate)
{
	switch (frame_rate)
	{
	case FrameRate::VSync: return {.mode = vk::PresentModeKHR::eFifo, .limit_fifo = true, .max_frame_rate = max_frame_rate};
	case FrameRate::Unlimited: return {.mode = vk::PresentModeKHR::eMailbox, .fallback_mode = vk::PresentModeKHR::eImmediate, .max_frame_rate = max_frame_rate};
	default: return {.mode = vk::PresentModeKHR::eMailbox, .limit_to_refresh_rate = true, .limit_fifo = true, .max_frame_rate = max_frame_rate};
	}
}

vkte::EngineSettings to_engine_settings(const RendererSettings& settings)
{
	vkte::EngineSettings engine_settings;
	engine_settings.shader_root_dir = settings.shader_directory.empty() ? ENGINE_SHADER_DIR : settings.shader_directory;
	engine_settings.window_title = settings.window_title;
	engine_settings.window_width = settings.window_width;
	engine_settings.window_height = settings.window_height;
	engine_settings.present_settings = to_present_settings(FrameRate::Display);
	engine_settings.features.swapchain = true;
	engine_settings.features.khronos_validation = settings.validation;
	engine_settings.features.synchronization_validation = settings.validation;
	engine_settings.features.device_features.fault_diagnostics = true;
	engine_settings.features.device_selection.mode = vkte::DeviceSelection::Mode::Automatic;
	engine_settings.features.device_selection.preferred_name = settings.gpu_name;
	return engine_settings;
}
} // namespace

Renderer::Renderer(const RendererSettings& settings) : engine(to_engine_settings(settings))
{
	for (FrameResources& frame : frames)
	{
		frame.image_available = engine.add_semaphore();
		frame.command_buffer = engine.get_command().add_command_buffer(QueueFamilyFlags::Graphics);
	}
	ensure_render_finished_semaphores();

	engine.register_component(model_renderer);
	engine.register_component(terrain_renderer);
	engine.register_component(particle_renderer);
	engine.register_component(shadow_map);
	engine.register_component(outline_renderer);
	vkte::FrameSettings frame_settings;
	frame_settings.color_format = engine.get_swapchain().get_color_format();
	frame_settings.depth_format = engine.get_swapchain().get_depth_format();
	engine.construct_components(frame_settings);
	outline_renderer.resize(engine.get_memory_manager(), engine.get_swapchain().get_extent());
	markers.construct(engine);
}

Renderer::~Renderer()
{
	try
	{
		presenting.wait();
		release_acquired_image();
	}
	catch (const std::exception& e)
	{
		// there is nothing left to show it in
		spdlog::warn("Nothing can be presented anymore: {}", e.what());
	}
	wait_idle();
	markers.destruct(engine);
	destroy_sampled_images();
	clear_ui_textures();
	engine.destruct_components();
}

uint32_t Renderer::add_model(const ModelAsset& asset)
{
	return send([&] { return model_renderer.add_model(engine.get_memory_manager(), asset); });
}

void Renderer::clear_models()
{
	model_renderer.clear_models(engine.get_memory_manager());
}

uint32_t Renderer::add_particle_image(const formats::PixelImage& image)
{
	return send([&] { return particle_renderer.add_image(engine.get_memory_manager(), image); });
}

void Renderer::clear_particle_images()
{
	particle_renderer.clear_images(engine.get_memory_manager());
}

uint64_t Renderer::add_ui_texture(const formats::PixelImage& image)
{
	ui_textures.push_back(send([&] { return add_texture(engine.get_memory_manager(), "ui texture", image); }));
	const vkte::Image& texture = engine.get_memory_manager().get_image(ui_textures.back());
	ui_texture_ids.push_back(uint64_t(ImGui_ImplVulkan_AddTexture(texture.get_sampler(), texture.get_view(), VkImageLayout(texture.get_layout()))));
	return ui_texture_ids.back();
}

void Renderer::clear_ui_textures()
{
	wait_idle();
	for (const uint64_t id : ui_texture_ids) ImGui_ImplVulkan_RemoveTexture(VkDescriptorSet(id));
	for (const vkte::ImageHandle& texture : ui_textures) engine.get_memory_manager().destroy(texture);
	ui_texture_ids.clear();
	ui_textures.clear();
}

void Renderer::set_terrain(const TerrainAsset& asset)
{
	send([&] { terrain_renderer.set_terrain(engine.get_memory_manager(), asset); });
}

void Renderer::remove_terrain()
{
	terrain_renderer.remove_terrain(engine.get_memory_manager());
}

void Renderer::update_terrain(const formats::TerrainMap& map)
{
	send([&] { terrain_renderer.update_heights(engine.get_memory_manager(), map); });
}

void Renderer::wait_idle()
{
	try
	{
		presenting.wait();
		engine.wait_idle();
	}
	catch (const vk::DeviceLostError&)
	{
		// the next frame tells
	}
}

std::string Renderer::describe_graphics()
{
	const vk::PhysicalDeviceProperties properties = engine.get_physical_device_properties();
	const vk::Extent2D extent = engine.get_swapchain().get_extent();
	return std::format("GPU: {}, vendor 0x{:04x}, device 0x{:04x}, driver 0x{:08x}, Vulkan {}.{}.{}\nPicture: {} x {}, {} samples, shadows {}\n", properties.deviceName.data(), properties.vendorID, properties.deviceID, properties.driverVersion, VK_API_VERSION_MAJOR(properties.apiVersion), VK_API_VERSION_MINOR(properties.apiVersion), VK_API_VERSION_PATCH(properties.apiVersion), extent.width, extent.height, uint32_t(sample_count), has_shadows ? "on" : "off");
}

std::string Renderer::describe_loss()
{
	const std::string fault = engine.describe_device_fault();
	return "Driver: " + (fault.empty() ? "tells nothing\n" : fault) + markers.describe(engine) + workload + "Presented with " + vk::to_string(engine.get_swapchain().get_present_mode()) + "\n";
}

bool Renderer::draw_frame(const View& view, const std::function<void()>& draw_ui, bool show_debug_window)
{
	workload = std::format("Latest frame: {} models, {} particles, {} cells with brightness, {} with roads\n", view.model.instances.size(), view.particles.size(), view.terrain.brightness.size(), view.terrain.roads.size());
	try
	{
		return draw(view, draw_ui, show_debug_window);
	}
	catch (const vk::DeviceLostError&)
	{
		throw GraphicsLost(describe_loss());
	}
}

bool Renderer::draw(const View& view, const std::function<void()>& draw_ui, bool show_debug_window)
{
	presenting.wait();
	if (resize_requested)
	{
		release_acquired_image();
		if (!resize()) return false;
	}
	if (!acquired_image)
	{
		start_presenting(std::nullopt);
		if (!presenting.wait_for(std::chrono::milliseconds(50))) return false;
		presenting.wait();
		if (!acquired_image) return false;
	}
	const uint32_t image_idx = *acquired_image;

	const FrameResources& frame = frames[engine.get_current_frame()];
	model_renderer.reserve_instances(engine.get_memory_manager(), engine.get_current_frame(), view.model.instances.size());
	particle_renderer.reserve(engine.get_memory_manager(), engine.get_current_frame(), view.particles.size());
	terrain_renderer.reserve_brightness(engine.get_memory_manager(), engine.get_current_frame(), std::max(view.terrain.brightness.size(), view.terrain.roads.size()) + view.terrain.roads.size());
	engine.begin_frame();
	markers.begin_frame(engine);

	std::optional<vkte::ResourceHandle> screenshot_buffer;
	if (screenshot_path) screenshot_buffer = create_screenshot_buffer();

	vkte::Command& command = engine.get_command();
	const vk::CommandBuffer cb = command.begin(frame.command_buffer);
	record(cb, image_idx, view, draw_ui, show_debug_window, screenshot_buffer);
	cb.end();

	const vk::SemaphoreSubmitInfo wait_info(engine.get(frame.image_available), 0, vk::PipelineStageFlagBits2::eColorAttachmentOutput);
	const vk::SemaphoreSubmitInfo signal_info(engine.get(render_finished[image_idx]), 0, vk::PipelineStageFlagBits2::eAllCommands);
	const vk::CommandBufferSubmitInfo command_buffer_info(cb);
	command.submit_graphics(vk::SubmitInfo2({}, wait_info, command_buffer_info, signal_info));
	acquired_image.reset();
	if (screenshot_buffer)
	{
		engine.wait_idle();
		write_screenshot(*screenshot_buffer, *screenshot_path);
		engine.get_storage().destroy(*screenshot_buffer);
		screenshot_path.reset();
	}
	engine.end_frame();
	start_presenting(image_idx);
	return true;
}

void Renderer::set_shadow_resolution(uint32_t resolution)
{
	has_shadows = resolution > 0;
	if (has_shadows) send([&] { shadow_map.set_resolution(engine.get_memory_manager(), resolution); });
}

uint32_t Renderer::get_max_sample_count() const
{
	const vk::PhysicalDeviceLimits limits = engine.get_physical_device_properties().limits;
	const vk::SampleCountFlags counts = limits.framebufferColorSampleCounts & limits.framebufferDepthSampleCounts;
	for (const vk::SampleCountFlagBits count : {vk::SampleCountFlagBits::e8, vk::SampleCountFlagBits::e4, vk::SampleCountFlagBits::e2})
	{
		if (counts & count) return uint32_t(count);
	}
	return 1;
}

void Renderer::set_sample_count(uint32_t count)
{
	const vk::SampleCountFlagBits new_count = vk::SampleCountFlagBits(std::min(std::bit_floor(std::max(count, 1u)), get_max_sample_count()));
	if (new_count == sample_count) return;
	sample_count = new_count;
	// they are made anew with that
	resize_requested = true;
}

void Renderer::destroy_sampled_images()
{
	for (vkte::ResourceHandle* const image : {&sampled_color, &sampled_depth})
	{
		if (image->valid()) engine.get_storage().destroy(*image);
		*image = vkte::ResourceHandle();
	}
}

void Renderer::create_sampled_images()
{
	destroy_sampled_images();
	if (sample_count == vk::SampleCountFlagBits::e1) return;
	const vkte::Swapchain& swapchain = engine.get_swapchain();
	vkte::Image::Settings settings;
	settings.width = swapchain.get_extent().width;
	settings.height = swapchain.get_extent().height;
	settings.sample_count = sample_count;
	settings.queues = QueueFamilyFlags::Graphics;
	settings.format = swapchain.get_color_format();
	settings.usage_flags = vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eTransientAttachment;
	sampled_color = engine.get_storage().add_image("sampled color", settings);
	settings.format = swapchain.get_depth_format();
	settings.usage_flags = vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eTransientAttachment;
	sampled_depth = engine.get_storage().add_image("sampled depth", settings);
}

void Renderer::set_frame_rate(FrameRate new_frame_rate)
{
	if (new_frame_rate == frame_rate) return;
	frame_rate = new_frame_rate;
	resize_requested = true;
}

std::string Renderer::get_gpu_name() const
{
	return engine.get_physical_device_properties().deviceName.data();
}

bool Renderer::has_integrated_gpu() const
{
	return engine.get_physical_device_properties().deviceType == vk::PhysicalDeviceType::eIntegratedGpu;
}

vk::Extent2D Renderer::get_resolution()
{
	return engine.get_swapchain().get_extent();
}

bool Renderer::resize()
{
	// a minimized window has no size that a swapchain could have
	const vk::Extent2D window_size = engine.get_window().get_pixel_size();
	if (window_size.width == 0 || window_size.height == 0) return false;
	engine.wait_idle();
	if (!engine.resize(to_present_settings(frame_rate))) return false;
	ensure_render_finished_semaphores();
	create_sampled_images();
	outline_renderer.resize(engine.get_memory_manager(), engine.get_swapchain().get_extent());
	resize_requested = false;
	spdlog::info("Presented with {}", vk::to_string(engine.get_swapchain().get_present_mode()));
	return true;
}

void Renderer::ensure_render_finished_semaphores()
{
	while (render_finished.size() < engine.get_swapchain().get_image_count()) render_finished.push_back(engine.add_semaphore());
}

void Renderer::start_presenting(std::optional<uint32_t> image_idx)
{
	presenting.start([this, image_idx]
	{
		if (image_idx) present(*image_idx);
		if (resize_requested) return;
		engine.wait_for_frame();
		acquire_image(frames[engine.get_current_frame()]);
	});
}

void Renderer::release_acquired_image()
{
	if (!acquired_image) return;
	acquired_image.reset();
	// its semaphore has to be waited for before it can be used again
	const vk::SemaphoreSubmitInfo wait_info(engine.get(frames[engine.get_current_frame()].image_available), 0, vk::PipelineStageFlagBits2::eAllCommands);
	engine.get_command().submit_graphics(vk::SubmitInfo2({}, wait_info, {}, {}));
	engine.wait_idle();
}

void Renderer::acquire_image(const FrameResources& frame)
{
	try
	{
		const vk::ResultValue<uint32_t> image_idx = engine.acquire_next_image(engine.get(frame.image_available));
		// still usable, and its semaphore will be signaled, so this frame has to be drawn
		if (image_idx.result == vk::Result::eSuboptimalKHR) resize_requested = true;
		else if (image_idx.result != vk::Result::eSuccess) throw std::runtime_error("Failed to acquire a swapchain image: " + vk::to_string(image_idx.result));
		acquired_image = image_idx.value;
	}
	catch (const vk::OutOfDateKHRError&)
	{
		resize_requested = true;
	}
}

void Renderer::record(vk::CommandBuffer cb, uint32_t image_idx, const View& view, const std::function<void()>& draw_ui, bool show_debug_window, const std::optional<vkte::ResourceHandle>& screenshot_buffer)
{
	const vkte::Swapchain& swapchain = engine.get_swapchain();
	const vk::Image color_image = swapchain.get_image(image_idx);

	vkte::MemoryManager& memory_manager = engine.get_memory_manager();
	shadow_map.update(engine, memory_manager, view.model.view_projection, view.has_shadows && has_shadows);
	model_renderer.update_instances(engine, memory_manager, view.model, view.has_shadows && has_shadows ? std::optional(shadow_map.get_view_projection()) : std::nullopt, swapchain.get_extent());
	const vkte::BufferHandle shadow_buffer = shadow_map.get_buffer(engine);
	if (view.has_shadows && has_shadows)
	{
		markers.mark(engine, cb, FrameStep::Shadows);
		shadow_map.begin(memory_manager, cb);
		model_renderer.draw_shadows(engine, memory_manager, cb, view.model, shadow_map.get_view_projection(), shadow_buffer);
		shadow_map.end(memory_manager, cb);
	}

	const std::optional<TileGrid>& hidden_tiles = model_renderer.get_hidden_tiles();
	if (hidden_tiles) markers.mark(engine, cb, FrameStep::OutlineMask);
	if (hidden_tiles) outline_renderer.draw_mask(memory_manager, cb, [&] { model_renderer.draw_buildings(engine, memory_manager, cb, view.model); }, [&] { model_renderer.draw_unit_mask(engine, memory_manager, cb, view.model); });

	vkte::perform_image_layout_transition(cb, vkte::ImageTransitionDescription{
		.image = color_image,
		.old_layout = vk::ImageLayout::eUndefined,
		.new_layout = vk::ImageLayout::eColorAttachmentOptimal,
		.src_stage = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
		.dst_stage = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
		.dst_access = vk::AccessFlagBits2::eColorAttachmentWrite
	});

	vk::RenderingAttachmentInfo color_attachment;
	color_attachment.imageView = swapchain.get_view(image_idx);
	color_attachment.imageLayout = vk::ImageLayout::eColorAttachmentOptimal;
	color_attachment.loadOp = vk::AttachmentLoadOp::eClear;
	color_attachment.storeOp = vk::AttachmentStoreOp::eStore;
	color_attachment.clearValue.color = vk::ClearColorValue(background_color);
	vk::RenderingAttachmentInfo depth_attachment;
	depth_attachment.imageView = swapchain.get_depth_view();
	depth_attachment.imageLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal;
	depth_attachment.loadOp = vk::AttachmentLoadOp::eClear;
	depth_attachment.storeOp = vk::AttachmentStoreOp::eDontCare;
	depth_attachment.clearValue.depthStencil = vk::ClearDepthStencilValue(1.0f, 0);

	const bool has_samples = sampled_color.valid();
	if (has_samples)
	{
		vkte::Image& color = engine.get_storage().get_image(sampled_color);
		vkte::Image& depth = engine.get_storage().get_image(sampled_depth);
		constexpr vk::PipelineStageFlags2 depth_stages = vk::PipelineStageFlagBits2::eEarlyFragmentTests | vk::PipelineStageFlagBits2::eLateFragmentTests;
		// the previous frame may still draw into them
		vkte::perform_image_layout_transition(cb, std::vector<vkte::ImageTransitionDescription>{
			{
				.image = color.get_image(),
				.old_layout = vk::ImageLayout::eUndefined,
				.new_layout = vk::ImageLayout::eColorAttachmentOptimal,
				.src_stage = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
				.src_access = vk::AccessFlagBits2::eColorAttachmentWrite,
				.dst_stage = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
				.dst_access = vk::AccessFlagBits2::eColorAttachmentRead | vk::AccessFlagBits2::eColorAttachmentWrite
			},
			{
				.image = depth.get_image(),
				.range = {.aspect = vkte::default_aspect_for_format(swapchain.get_depth_format())},
				.old_layout = vk::ImageLayout::eUndefined,
				.new_layout = vk::ImageLayout::eDepthStencilAttachmentOptimal,
				.src_stage = depth_stages,
				.src_access = vk::AccessFlagBits2::eDepthStencilAttachmentWrite,
				.dst_stage = depth_stages,
				.dst_access = vk::AccessFlagBits2::eDepthStencilAttachmentRead | vk::AccessFlagBits2::eDepthStencilAttachmentWrite
			}
		});
		color_attachment.resolveMode = vk::ResolveModeFlagBits::eAverage;
		color_attachment.resolveImageView = color_attachment.imageView;
		color_attachment.resolveImageLayout = vk::ImageLayout::eColorAttachmentOptimal;
		color_attachment.imageView = color.get_view();
		color_attachment.storeOp = vk::AttachmentStoreOp::eDontCare;
		depth_attachment.imageView = depth.get_view();
	}

	vk::RenderingInfo rendering_info;
	rendering_info.renderArea = vk::Rect2D(vk::Offset2D(0, 0), swapchain.get_extent());
	rendering_info.layerCount = 1;
	rendering_info.setColorAttachments(color_attachment);
	rendering_info.pDepthAttachment = &depth_attachment;
	rendering_info.pStencilAttachment = vkte::has_stencil(swapchain.get_depth_format()) ? &depth_attachment : nullptr;
	cb.beginRendering(rendering_info);
	const vk::Extent2D resolution = swapchain.get_extent();
	// flipped, so that the second clip space coordinate points up
	cb.setViewportWithCount(vk::Viewport(0.0f, float(resolution.height), float(resolution.width), -float(resolution.height), 0.0f, 1.0f));
	cb.setScissorWithCount(vk::Rect2D(vk::Offset2D(0, 0), resolution));
	markers.mark(engine, cb, FrameStep::Models);
	model_renderer.draw(engine, memory_manager, cb, view.model, shadow_buffer, sample_count);
	markers.mark(engine, cb, FrameStep::Terrain);
	terrain_renderer.draw(engine, memory_manager, cb, view.terrain, shadow_buffer, sample_count);
	markers.mark(engine, cb, FrameStep::Submerged);
	model_renderer.draw_submerged(engine, memory_manager, cb, view.model, shadow_buffer, sample_count);
	markers.mark(engine, cb, FrameStep::Particles);
	particle_renderer.draw(engine, memory_manager, cb, view.model.view_projection, view.particles, sample_count);
	if (has_samples)
	{
		// the interface goes on top of the finished picture
		cb.endRendering();
		vkte::perform_image_layout_transition(cb, vkte::ImageTransitionDescription{
			.image = color_image,
			.old_layout = vk::ImageLayout::eColorAttachmentOptimal,
			.new_layout = vk::ImageLayout::eColorAttachmentOptimal,
			.src_stage = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
			.src_access = vk::AccessFlagBits2::eColorAttachmentWrite,
			.dst_stage = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
			.dst_access = vk::AccessFlagBits2::eColorAttachmentRead | vk::AccessFlagBits2::eColorAttachmentWrite
		});
		color_attachment = vk::RenderingAttachmentInfo();
		color_attachment.imageView = swapchain.get_view(image_idx);
		color_attachment.imageLayout = vk::ImageLayout::eColorAttachmentOptimal;
		color_attachment.loadOp = vk::AttachmentLoadOp::eLoad;
		color_attachment.storeOp = vk::AttachmentStoreOp::eStore;
		depth_attachment.imageView = swapchain.get_depth_view();
		cb.beginRendering(rendering_info);
	}
	markers.mark(engine, cb, FrameStep::Interface);
	if (hidden_tiles) outline_renderer.draw(engine, cb, *hidden_tiles);
	// ImGui skips windows that are fully transparent, along with their input
	ImGui::GetStyle().Alpha = show_debug_window ? 1.0f : 0.0f;
	engine.get_ui().new_frame("Debug");
	ImGui::GetStyle().Alpha = 1.0f;
	draw_ui();
	engine.get_ui().end_frame(cb);
	cb.endRendering();

	vkte::ImageTransitionDescription to_present{
		.image = color_image,
		.old_layout = vk::ImageLayout::eColorAttachmentOptimal,
		.new_layout = vk::ImageLayout::ePresentSrcKHR,
		.src_stage = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
		.src_access = vk::AccessFlagBits2::eColorAttachmentWrite
	};
	if (screenshot_buffer)
	{
		vkte::perform_image_layout_transition(cb, vkte::ImageTransitionDescription{
			.image = color_image,
			.old_layout = vk::ImageLayout::eColorAttachmentOptimal,
			.new_layout = vk::ImageLayout::eTransferSrcOptimal,
			.src_stage = vk::PipelineStageFlagBits2::eColorAttachmentOutput,
			.src_access = vk::AccessFlagBits2::eColorAttachmentWrite,
			.dst_stage = vk::PipelineStageFlagBits2::eCopy,
			.dst_access = vk::AccessFlagBits2::eTransferRead
		});
		const vk::Extent2D extent = swapchain.get_extent();
		const vk::BufferImageCopy region(0, 0, 0, vk::ImageSubresourceLayers(vk::ImageAspectFlagBits::eColor, 0, 0, 1), vk::Offset3D(), vk::Extent3D(extent, 1));
		cb.copyImageToBuffer(color_image, vk::ImageLayout::eTransferSrcOptimal, engine.get_storage().get_buffer(*screenshot_buffer).get(), region);
		const vk::MemoryBarrier2 host_barrier(vk::PipelineStageFlagBits2::eCopy, vk::AccessFlagBits2::eTransferWrite, vk::PipelineStageFlagBits2::eHost, vk::AccessFlagBits2::eHostRead);
		cb.pipelineBarrier2(vk::DependencyInfo({}, host_barrier, {}, {}));
		to_present.old_layout = vk::ImageLayout::eTransferSrcOptimal;
		to_present.src_stage = vk::PipelineStageFlagBits2::eCopy;
		to_present.src_access = vk::AccessFlagBits2::eNone;
	}
	vkte::perform_image_layout_transition(cb, to_present);
	markers.mark(engine, cb, FrameStep::End);
}

void Renderer::present(uint32_t image_idx)
{
	const vk::Semaphore wait_semaphore = engine.get(render_finished[image_idx]);
	const vk::PresentInfoKHR present_info(wait_semaphore, engine.get_swapchain().get(), image_idx);
	try
	{
		if (engine.present(present_info) == vk::Result::eSuboptimalKHR) resize_requested = true;
	}
	catch (const vk::OutOfDateKHRError&)
	{
		resize_requested = true;
	}
}

vkte::ResourceHandle Renderer::create_screenshot_buffer()
{
	const vk::Extent2D extent = engine.get_swapchain().get_extent();
	vkte::Buffer::Settings settings;
	settings.byte_size = std::size_t(extent.width) * extent.height * 4;
	settings.usage_flags = vk::BufferUsageFlagBits::eTransferDst;
	settings.location = vkte::MemoryLocation::HostCached;
	settings.queues = QueueFamilyFlags::Graphics;
	return engine.get_storage().add_buffer("screenshot", settings);
}

void Renderer::write_screenshot(vkte::ResourceHandle buffer, const std::filesystem::path& path)
{
	const vk::Format format = engine.get_swapchain().get_color_format();
	const bool is_bgra = format == vk::Format::eB8G8R8A8Unorm || format == vk::Format::eB8G8R8A8Srgb;
	const bool is_rgba = format == vk::Format::eR8G8B8A8Unorm || format == vk::Format::eR8G8B8A8Srgb;
	if (!is_bgra && !is_rgba) throw std::runtime_error("Screenshots don't support the swapchain format " + vk::to_string(format));

	const vk::Extent2D extent = engine.get_swapchain().get_extent();
	std::vector<char> pixels(std::size_t(extent.width) * extent.height * 4);
	engine.get_storage().get_buffer(buffer).obtain_data_bytes(pixels.data(), pixels.size());
	std::vector<char> rgb;
	rgb.reserve(pixels.size() / 4 * 3);
	for (std::size_t i = 0; i < pixels.size(); i += 4)
	{
		rgb.push_back(pixels[i + (is_bgra ? 2 : 0)]);
		rgb.push_back(pixels[i + 1]);
		rgb.push_back(pixels[i + (is_bgra ? 0 : 2)]);
	}

	std::ofstream file(path, std::ios::binary);
	file << "P6\n" << extent.width << ' ' << extent.height << "\n255\n";
	file.write(rgb.data(), std::streamsize(rgb.size()));
	if (!file) throw std::runtime_error("Failed to write the screenshot to " + path.string());
	VKTE_INFO("Wrote a screenshot to {}", path.string());
}
} // namespace render
