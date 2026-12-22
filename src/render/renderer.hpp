#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "render/model_renderer.hpp"
#include "render/terrain_renderer.hpp"
#include "vkte/engine.hpp"

namespace render
{
struct RendererSettings
{
	std::string window_title;
	uint32_t window_width = 1600;
	uint32_t window_height = 900;
	// part of the name of the GPU to use; empty chooses one automatically
	std::string gpu_name;
	bool validation = false;
};

struct View
{
	ModelView model;
	TerrainView terrain;
};

// Owns the window and draws the frames into it.
class Renderer
{
public:
	explicit Renderer(const RendererSettings& settings);
	~Renderer();
	Renderer(const Renderer&) = delete;
	Renderer& operator=(const Renderer&) = delete;

	// Draws and presents one frame; draw_debug_ui adds to the debug window, which may be hidden, or to the whole screen with
	// ImGui's draw lists. Returns false if there was nothing to draw into, such as while the window is minimized or its size changes.
	bool draw_frame(const View& view, const std::function<void()>& draw_debug_ui, bool show_debug_window);
	void set_models(std::span<const ModelAsset> assets);
	void set_terrain(const TerrainAsset& asset);
	// the next frame first adapts to the window's new size
	void request_resize() { resize_requested = true; }
	// writes the next drawn frame as a binary PPM image
	void request_screenshot(const std::filesystem::path& path) { screenshot_path = path; }
	std::string get_gpu_name() const;
	vk::Extent2D get_resolution();

private:
	struct FrameResources
	{
		vkte::SemaphoreHandle image_available;
		vkte::CommandBufferHandle command_buffer;
	};

	// before the engine, which they have to outlive
	ModelRenderer model_renderer;
	TerrainRenderer terrain_renderer;
	vkte::Engine engine;
	std::array<FrameResources, vkte::frames_in_flight> frames;
	// per swapchain image, since presenting uses them until the image is acquired again
	std::vector<vkte::SemaphoreHandle> render_finished;
	bool resize_requested = false;
	std::optional<std::filesystem::path> screenshot_path;

	bool resize();
	void ensure_render_finished_semaphores();
	std::optional<uint32_t> acquire_image(const FrameResources& frame);
	void record(vk::CommandBuffer cb, uint32_t image_idx, const View& view, const std::function<void()>& draw_debug_ui, bool show_debug_window, const std::optional<vkte::ResourceHandle>& screenshot_buffer);
	void present(uint32_t image_idx);
	vkte::ResourceHandle create_screenshot_buffer();
	void write_screenshot(vkte::ResourceHandle buffer, const std::filesystem::path& path);
};
} // namespace render
