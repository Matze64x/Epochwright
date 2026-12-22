#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <span>
#include <thread>

#include <SDL3/SDL.h>
#include <imgui.h>

#include "app/map_viewer.hpp"
#include "app/model_viewer.hpp"
#include "app/options.hpp"
#include "render/renderer.hpp"
#include "vkte_window/event_handler.hpp"

namespace
{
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
	std::unique_ptr<app::Viewer> viewer;
	if (!options.map_name.empty())
	{
		app::MapViewer::Start start{.distance = options.map_distance, .target = std::nullopt};
		if (options.map_target) start.target = glm::vec2((*options.map_target)[0], (*options.map_target)[1]);
		viewer = std::make_unique<app::MapViewer>(renderer, *options.game_directory, options.map_name, start);
	}
	else if (options.game_directory) viewer = std::make_unique<app::ModelViewer>(renderer, *options.game_directory, options.model_name);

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
		if (renderer.draw_frame(viewer ? viewer->get_view(renderer.get_resolution()) : render::View(), show_debug_ui ? std::function<void()>(draw_debug_ui) : nullptr)) drawn_frames++;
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
