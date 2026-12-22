#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <optional>
#include <span>
#include <thread>

#include <SDL3/SDL.h>
#include <imgui.h>

#include "app/model_browser.hpp"
#include "app/options.hpp"
#include "app/orbit_camera.hpp"
#include "render/renderer.hpp"
#include "vkte_window/event_handler.hpp"

namespace
{
constexpr float animation_frames_per_second = 15.0f;
constexpr float rotation_per_pixel = 0.008f;

// Shows one of the game's models at a time.
class ModelViewer
{
public:
	ModelViewer(render::Renderer& renderer, const std::string& game_directory, const std::string& model_name) : renderer(renderer), browser(game_directory)
	{
		show(model_name.empty() ? 0 : browser.find(model_name));
	}

	void handle_input(const vkte::EventHandler& event_handler, float seconds)
	{
		const std::size_t count = browser.get_names().size();
		if (event_handler.was_key_pressed(vkte::Key::Right)) show((index + 1) % count);
		if (event_handler.was_key_pressed(vkte::Key::Left)) show((index + count - 1) % count);
		if (event_handler.is_key_down(vkte::Key::MouseLeft))
		{
			const vkte::MouseVector motion = event_handler.get_mouse_motion();
			camera.rotate(glm::vec2(-motion.x, motion.y) * rotation_per_pixel);
		}
		camera.zoom(event_handler.get_mouse_wheel_motion().y);
		view.animation_position += seconds * animation_frames_per_second;
	}

	const render::ModelView& get_view(vk::Extent2D resolution)
	{
		view.view_projection = camera.get_view_projection(float(resolution.width) / float(resolution.height));
		return view;
	}

	void draw_debug_ui()
	{
		ImGui::Text("%s (%zu of %zu)", browser.get_names()[index].c_str(), index + 1, browser.get_names().size());
		if (error.empty()) ImGui::Text("%zu frames, %zu triangles, %zu parts, %zu textures", frame_count, triangle_count, part_count, texture_count);
		else ImGui::Text("%s", error.c_str());
		ImGui::ColorEdit3("Player color", &view.player_color.x);
		ImGui::Text("Left and right change the model, drag to rotate, scroll to zoom");
	}

private:
	render::Renderer& renderer;
	app::ModelBrowser browser;
	app::OrbitCamera camera;
	render::ModelView view{.player_color = glm::vec3(0.15f, 0.35f, 1.0f)};
	std::size_t index = 0;
	std::size_t frame_count = 0;
	std::size_t triangle_count = 0;
	std::size_t part_count = 0;
	std::size_t texture_count = 0;
	std::string error;

	void show(std::size_t new_index)
	{
		index = new_index;
		view.animation_position = 0.0f;
		error.clear();
		render::ModelAsset asset;
		try
		{
			asset = browser.load(index);
		}
		catch (const std::exception& e)
		{
			error = e.what();
		}
		renderer.set_model(asset);
		frame_count = asset.model.frames.size();
		triangle_count = asset.model.levels.empty() ? 0 : asset.model.levels[0].size() / 3;
		part_count = asset.model.parts.size();
		texture_count = asset.texture ? asset.texture->levels.at(0).size() : 0;
		if (asset.model.frames.empty()) return;
		const formats::CemFrame& first_frame = asset.model.frames[0];
		const glm::vec3 lower(first_frame.lower_bound[0], first_frame.lower_bound[1], first_frame.lower_bound[2]);
		const glm::vec3 upper(first_frame.upper_bound[0], first_frame.upper_bound[1], first_frame.upper_bound[2]);
		camera.frame((lower + upper) / 2.0f, glm::length(upper - lower) / 2.0f);
	}
};

void run(const app::Options& options)
{
	render::RendererSettings settings;
	settings.window_title = "engine";
	settings.gpu_name = options.gpu_name;
	settings.validation = options.validation;
	render::Renderer renderer(settings);
	const std::string gpu_name = renderer.get_gpu_name();
	// needs the renderer's debug UI, which gets the events first
	vkte::EventHandler event_handler;
	std::optional<ModelViewer> viewer;
	if (options.game_directory) viewer.emplace(renderer, *options.game_directory, options.model_name);

	bool quit = false;
	bool show_debug_ui = true;
	uint32_t drawn_frames = 0;
	std::chrono::steady_clock::time_point last_time = std::chrono::steady_clock::now();
	while (!quit)
	{
		event_handler.begin_frame();
		SDL_Event event;
		while (SDL_PollEvent(&event))
		{
			if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) quit = true;
			if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || event.type == SDL_EVENT_WINDOW_RESTORED) renderer.request_resize();
			event_handler.dispatch_event(event);
		}
		if (event_handler.was_key_pressed(vkte::Key::Escape)) quit = true;
		if (event_handler.was_key_pressed(vkte::Key::F1)) show_debug_ui = !show_debug_ui;
		if (quit) break;
		const std::chrono::steady_clock::time_point time = std::chrono::steady_clock::now();
		if (viewer) viewer->handle_input(event_handler, std::chrono::duration<float>(time - last_time).count());
		last_time = time;

		if (options.screenshot_path && drawn_frames + 1 == *options.frame_limit) renderer.request_screenshot(*options.screenshot_path);
		const auto draw_debug_ui = [&]
		{
			const vk::Extent2D resolution = renderer.get_resolution();
			ImGui::SetWindowSize(ImVec2(0.0f, 0.0f)); // fits the contents
			ImGui::Text("%s", gpu_name.c_str());
			ImGui::Text("%u x %u, %.1f fps", resolution.width, resolution.height, double(ImGui::GetIO().Framerate));
			if (viewer) viewer->draw_debug_ui();
			ImGui::Text("F1 hides this window, Escape quits");
		};
		if (renderer.draw_frame(viewer ? viewer->get_view(renderer.get_resolution()) : render::ModelView(), show_debug_ui ? std::function<void()>(draw_debug_ui) : nullptr)) drawn_frames++;
		// nothing paces the loop while there is nothing to draw into
		else std::this_thread::sleep_for(std::chrono::milliseconds(10));
		if (options.frame_limit && drawn_frames >= *options.frame_limit) quit = true;
	}
}
} // namespace

int main(int argc, char** argv)
{
	const std::expected<app::Options, std::string> options = app::parse_options(std::span<const char* const>(argv, std::size_t(argc)).subspan(argc > 0 ? 1 : 0));
	if (!options)
	{
		std::fprintf(stderr, "%s\n%s", options.error().c_str(), app::usage);
		return EXIT_FAILURE;
	}
	if (options->show_help)
	{
		std::fputs(app::usage, stdout);
		return EXIT_SUCCESS;
	}
	try
	{
		run(*options);
	}
	catch (const std::exception& e)
	{
		std::fprintf(stderr, "%s\n", e.what());
		return EXIT_FAILURE;
	}
	return EXIT_SUCCESS;
}
