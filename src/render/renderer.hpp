#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "render/background_task.hpp"
#include "render/frame_markers.hpp"
#include "render/frame_rate.hpp"
#include "render/model_renderer.hpp"
#include "render/outline_renderer.hpp"
#include "render/particle_renderer.hpp"
#include "render/shadow_map.hpp"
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
	// where the shaders are, with vkte's in the directory "vkte"; empty uses the ones in the sources
	std::string shader_directory;
};

struct View
{
	ModelView model;
	TerrainView terrain;
	// have to exist until the frame is recorded
	std::span<const Particle> particles;
	// only for what is seen from above
	bool has_shadows = false;
};

// The driver has given up on the GPU. Nothing can be drawn anymore, but the renderer can still be destroyed.
class GraphicsLost : public std::runtime_error
{
public:
	explicit GraphicsLost(std::string new_details) : std::runtime_error("The graphics driver has stopped working"), details(std::move(new_details)) {}
	// what is known about it, for a report
	const std::string& get_details() const { return details; }

private:
	std::string details;
};

// Owns the window and draws the frames into it. What the display makes it wait for happens in a thread of its own: everything here waits for
// that, but wait_until_ready() tells whether it would, so that a game can go on even if its window isn't shown.
class Renderer
{
public:
	explicit Renderer(const RendererSettings& settings);
	~Renderer();
	Renderer(const Renderer&) = delete;
	Renderer& operator=(const Renderer&) = delete;

	// Draws and presents one frame; draw_ui adds to the debug window, which may be hidden, and can open other ones. Returns false if there was nothing to draw into, such as while the window is minimized or its size changes. Throws GraphicsLost, like everything that sends something to the GPU.
	bool draw_frame(const View& view, const std::function<void()>& draw_ui, bool show_debug_window);
	// returns what ModelInstance::model_index refers to
	uint32_t add_model(const ModelAsset& asset);
	// where the guns of a model shoot from; empty if it doesn't tell
	std::vector<Muzzle> find_muzzles(const ModelInstance& instance) const { return model_renderer.find_muzzles(instance); }
	std::vector<glm::vec3> find_points(const ModelInstance& instance, ModelPoint kind) const { return model_renderer.find_points(instance, kind); }
	void clear_models();
	// returns what Particle::image refers to
	uint32_t add_particle_image(const formats::PixelImage& image);
	void clear_particle_images();
	// for ImGui, which calls it an ImTextureID; exists until they are cleared
	uint64_t add_ui_texture(const formats::PixelImage& image);
	// the textures from add_ui_texture()
	void clear_ui_textures();
	void set_terrain(const TerrainAsset& asset);
	void remove_terrain();
	// the heights of the map from set_terrain() have changed
	void update_terrain(const formats::TerrainMap& map);
	// the next frame first adapts to the window's new size
	void request_resize() { resize_requested = true; }
	// writes the next drawn frame as a binary PPM image
	void request_screenshot(const std::filesystem::path& path) { screenshot_path = path; }
	// of the map that the shadows are drawn into; 0 for no shadows
	void set_shadow_resolution(uint32_t resolution);
	// how many samples of a pixel are drawn, to smooth edges: a power of two, or 1 for none; at most what the GPU can do
	void set_sample_count(uint32_t count);
	uint32_t get_max_sample_count() const;
	void set_frame_rate(FrameRate new_frame_rate);
	// Returns false if the previous frame still isn't shown after that time.
	bool wait_until_ready(std::chrono::milliseconds time) { return presenting.wait_for(time); }
	std::string get_gpu_name() const;
	// name, driver and what is drawn with, for a report
	std::string describe_graphics();
	// a part of the processor, which is much slower than a graphics card
	bool has_integrated_gpu() const;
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
	ParticleRenderer particle_renderer;
	ShadowMap shadow_map;
	OutlineRenderer outline_renderer;
	FrameMarkers markers;
	vkte::Engine engine;
	std::array<FrameResources, vkte::frames_in_flight> frames;
	// per swapchain image, since presenting uses them until the image is acquired again
	std::vector<vkte::SemaphoreHandle> render_finished;
	std::vector<vkte::ImageHandle> ui_textures;
	std::vector<uint64_t> ui_texture_ids;
	// also set while presenting
	std::atomic<bool> resize_requested = false;
	bool has_shadows = true;
	vk::SampleCountFlagBits sample_count = vk::SampleCountFlagBits::e1;
	// only with several samples: what the world is drawn into before it gets into the window
	vkte::ResourceHandle sampled_color;
	vkte::ResourceHandle sampled_depth;
	FrameRate frame_rate = FrameRate::Display;
	// what the next frame is drawn into, once it is there
	std::optional<uint32_t> acquired_image;
	std::optional<std::filesystem::path> screenshot_path;

	// how much the latest frame had to draw
	std::string workload;
	// last, so that nothing it uses is gone before it is done
	BackgroundTask presenting;

	bool draw(const View& view, const std::function<void()>& draw_ui, bool show_debug_window);
	std::string describe_loss();
	// what is sent to the GPU between frames, which can find out as well that it is lost
	template<class Function>
	auto send(const Function& function)
	{
		try
		{
			presenting.wait();
			return function();
		}
		catch (const vk::DeviceLostError&)
		{
			throw GraphicsLost(describe_loss());
		}
	}
	// a lost device does nothing anymore either
	void wait_idle();
	bool resize();
	void destroy_sampled_images();
	// as large as the window; the GPU must not use the old ones anymore
	void create_sampled_images();
	void ensure_render_finished_semaphores();
	// Presents an image, if there is one, and gets the next one. Then nothing here may be used until that is done.
	void start_presenting(std::optional<uint32_t> image_idx);
	void acquire_image(const FrameResources& frame);
	// if it can't be drawn into anymore
	void release_acquired_image();
	void record(vk::CommandBuffer cb, uint32_t image_idx, const View& view, const std::function<void()>& draw_ui, bool show_debug_window, const std::optional<vkte::ResourceHandle>& screenshot_buffer);
	void present(uint32_t image_idx);
	vkte::ResourceHandle create_screenshot_buffer();
	void write_screenshot(vkte::ResourceHandle buffer, const std::filesystem::path& path);
};
} // namespace render
