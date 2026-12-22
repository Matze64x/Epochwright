#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <thread>
#include <utility>

#include <SDL3/SDL.h>
#include <imgui.h>

#include "app/game_data.hpp"
#include "app/game_setup.hpp"
#include "app/game_view.hpp"
#include "app/input_script.hpp"
#include "app/main_menu.hpp"
#include "app/match.hpp"
#include "app/model_viewer.hpp"
#include "app/options.hpp"
#include "app/replay_file.hpp"
#include "app/sound_player.hpp"
#include "app/ui.hpp"
#include "render/renderer.hpp"
#include "sim/replay.hpp"
#include "vkte_window/event_handler.hpp"

namespace
{
std::filesystem::path find_game_directory(const app::Options& options)
{
	if (options.game_directory) return *options.game_directory;
	constexpr std::array<const char*, 5> places{".", "gamedata/Empire Earth", "C:/GOG Games/Empire Earth Gold/Empire Earth", "C:/Program Files (x86)/GOG Galaxy/Games/Empire Earth Gold/Empire Earth", "C:/Sierra/Empire Earth"};
	for (const char* const place : places)
	{
		if (std::filesystem::exists(std::filesystem::path(place) / "Data" / "data.ssa")) return place;
	}
	throw std::runtime_error("Empire Earth was not found. Tell where it is installed with --game <directory>.");
}

std::filesystem::path get_save_directory(const app::Options& options)
{
	if (options.save_directory) return *options.save_directory;
	char* const path = SDL_GetPrefPath(nullptr, "engine");
	const std::filesystem::path directory = path ? std::filesystem::path(reinterpret_cast<const char8_t*>(path)) / "saves" : std::filesystem::path("saves");
	SDL_free(path);
	return directory;
}

app::GameView::Start make_start(const app::Options& options)
{
	app::GameView::Start start{.distance = options.map_distance, .target = std::nullopt, .replay = std::nullopt, .record_path = options.record_path, .speed = options.speed, .has_fog = !options.reveals_map};
	start.save_directory = get_save_directory(options);
	if (options.map_target) start.target = glm::vec2((*options.map_target)[0], (*options.map_target)[1]);
	if (options.replay_path) start.replay = app::load_replay(*options.replay_path);
	return start;
}

void run(const app::Options& options)
{
	const app::GameData data(find_game_directory(options));
	const app::GameRules rules(data);
	std::optional<app::InputScript> input_script;
	if (options.input_path)
	{
		input_script.emplace(*options.input_path);
		app::InputScript::prepare();
	}
	render::RendererSettings settings;
	settings.window_title = "engine";
	settings.gpu_name = options.gpu_name;
	settings.validation = options.validation;
	render::Renderer renderer(settings);
	const std::string gpu_name = renderer.get_gpu_name();
	// needs the renderer's UI, which gets the events first
	vkte::EventHandler event_handler;
	app::Ui ui(data, renderer);
	app::SoundPlayer sound_player(data);
	if (options.is_muted) sound_player.set_volume(0.0f);

	const std::filesystem::path save_directory = get_save_directory(options);
	std::unique_ptr<app::Viewer> viewer;
	// what the viewer is as well while it is shown
	app::MainMenu* menu = nullptr;
	const auto show_menu = [&]
	{
		std::unique_ptr<app::MainMenu> new_menu = std::make_unique<app::MainMenu>(ui, save_directory);
		menu = new_menu.get();
		viewer = std::move(new_menu);
	};
	const bool starts_with_menu = options.map_name.empty() && options.model_name.empty();
	if (!options.map_name.empty()) viewer = std::make_unique<app::GameView>(renderer, ui, sound_player, rules, app::make_match(data, options.map_name), make_start(options));
	else if (!options.model_name.empty()) viewer = std::make_unique<app::ModelViewer>(renderer, data.game_directory.string(), options.model_name);
	else show_menu();

	bool quit = false;
	bool show_debug_ui = false;
	uint32_t drawn_frames = 0;
	std::chrono::steady_clock::time_point last_time = std::chrono::steady_clock::now();
	while (!quit)
	{
		event_handler.begin_frame();
		if (input_script) input_script->play(drawn_frames, [&](const std::string& path) { renderer.request_screenshot(path); });
		SDL_Event event;
		while (SDL_PollEvent(&event))
		{
			if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) quit = true;
			if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || event.type == SDL_EVENT_WINDOW_RESTORED) renderer.request_resize();
			event_handler.dispatch_event(event);
		}
		if (event_handler.was_key_pressed(vkte::Key::F1)) show_debug_ui = !show_debug_ui;
		if (quit) break;
		const std::chrono::steady_clock::time_point time = std::chrono::steady_clock::now();
		viewer->handle_input(event_handler, std::chrono::duration<float>(time - last_time).count());
		last_time = time;
		if (viewer->is_done())
		{
			if (menu || !starts_with_menu) break;
			show_menu();
		}
		if (menu)
		{
			const std::optional<app::SkirmishSettings> skirmish = menu->take_start();
			const std::optional<std::filesystem::path> saved_game = menu->take_saved_game();
			if (skirmish || saved_game)
			{
				try
				{
					app::GameView::Start start{.save_directory = save_directory, .has_fog = !skirmish || skirmish->has_fog};
					if (saved_game) start.saved_game = app::load_replay(*saved_game);
					app::Match match = saved_game ? app::make_match(data, start.saved_game->map_name) : app::make_skirmish(*skirmish);
					std::unique_ptr<app::Viewer> game = std::make_unique<app::GameView>(renderer, ui, sound_player, rules, std::move(match), std::move(start));
					menu = nullptr;
					viewer = std::move(game);
				}
				catch (const std::exception& e)
				{
					if (!saved_game) throw;
					menu->show_message(e.what());
				}
				// loading doesn't count
				last_time = std::chrono::steady_clock::now();
			}
		}

		if (options.screenshot_path && drawn_frames + 1 == *options.frame_limit) renderer.request_screenshot(*options.screenshot_path);
		const auto draw_ui = [&]
		{
			const vk::Extent2D resolution = renderer.get_resolution();
			ImGui::SetWindowSize(ImVec2(0.0f, 0.0f)); // fits the contents
			ImGui::Text("%s", gpu_name.c_str());
			ImGui::Text("%u x %u, %.1f fps", resolution.width, resolution.height, double(ImGui::GetIO().Framerate));
			viewer->draw_debug_ui();
			ImGui::Text("F1 hides this window");
			viewer->draw_overlay();
		};
		if (renderer.draw_frame(viewer->get_view(renderer.get_resolution()), draw_ui, show_debug_ui)) drawn_frames++;
		// nothing paces the loop while there is nothing to draw into
		else std::this_thread::sleep_for(std::chrono::milliseconds(10));
		if (options.frame_limit && drawn_frames >= *options.frame_limit) quit = true;
	}
}

int check_replay(const app::Options& options)
{
	const app::GameData data(find_game_directory(options));
	const app::GameRules rules(data);
	const sim::Replay replay = app::load_replay(*options.check_replay_path);
	const std::optional<sim::Replay::Checkpoint> difference = sim::find_difference(app::make_setup(app::make_match(data, replay.map_name), rules), replay);
	if (difference)
	{
		std::fprintf(stderr, "The game differs after %llu ticks\n", static_cast<unsigned long long>(difference->tick_count));
		return EXIT_FAILURE;
	}
	std::printf("The game is the same at all %zu checkpoints\n", replay.checkpoints.size());
	return EXIT_SUCCESS;
}

void print_players(const app::GameRules& rules, const sim::World& world)
{
	std::printf("%llu:%02llu\n", static_cast<unsigned long long>(world.get_tick_count() / 1200), static_cast<unsigned long long>(world.get_tick_count() / 20 % 60));
	for (std::size_t i = 1; i < world.get_players().size(); i++)
	{
		const sim::Player& player = world.get_players()[i];
		int workers = 0;
		int soldiers = 0;
		int buildings = 0;
		int ships = 0;
		for (const sim::Entity& entity : world.get_entities())
		{
			if (!entity.is_alive || entity.player != i) continue;
			const sim::EntityType& type = rules.rules.types[entity.type];
			if (type.is_building) buildings++;
			else if (type.medium == sim::Medium::Water) ships++;
			else if (type.is_worker) workers++;
			else if (type.damage > 0) soldiers++;
		}
		std::printf("  player %zu: epoch %u, %d workers, %d soldiers, %d ships, %d buildings, food %u, wood %u, stone %u, gold %u, iron %u%s\n", i, player.epoch + 1, workers, soldiers, ships, buildings, player.resources[0], player.resources[1], player.resources[2], player.resources[3], player.resources[4], player.is_defeated ? ", defeated" : "");
	}
}

void simulate(const app::Options& options)
{
	const app::GameData data(find_game_directory(options));
	const app::GameRules rules(data);
	app::Match match = app::make_match(data, options.map_name);
	sim::Recorder game(app::make_setup(match, rules), match.name);
	const uint64_t tick_count = uint64_t(*options.simulated_seconds) * uint64_t(sim::ticks_per_second);
	const uint64_t print_interval = std::max<uint64_t>(tick_count / 10, 1);
	const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
	std::chrono::steady_clock::duration longest{};
	for (uint64_t i = 1; i <= tick_count && !game.get_world().get_winner(); i++)
	{
		const std::chrono::steady_clock::time_point tick_start = std::chrono::steady_clock::now();
		std::vector<sim::Command> commands;
		for (ai::ComputerPlayer& computer : match.computers)
		{
			for (sim::Command& command : computer.play(game.get_world())) commands.push_back(std::move(command));
		}
		game.tick(std::move(commands));
		longest = std::max(longest, std::chrono::steady_clock::now() - tick_start);
		if (i % print_interval == 0) print_players(rules, game.get_world());
	}
	if (const std::optional<uint32_t> winner = game.get_world().get_winner())
	{
		print_players(rules, game.get_world());
		std::printf("Team %u has won\n", *winner);
	}
	const auto to_ms = [](std::chrono::steady_clock::duration duration) { return std::chrono::duration<double, std::milli>(duration).count(); };
	std::printf("%.2f ms per tick, %.2f ms at most\n", to_ms(std::chrono::steady_clock::now() - start) / double(std::max<uint64_t>(game.get_world().get_tick_count(), 1)), to_ms(longest));
	if (options.record_path) app::save_replay(game.get_replay(), *options.record_path);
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
		if (options->check_replay_path) return check_replay(*options);
		if (options->simulated_seconds) simulate(*options);
		else run(*options);
	}
	catch (const std::exception& e)
	{
		std::fprintf(stderr, "%s\n", e.what());
		return EXIT_FAILURE;
	}
	return EXIT_SUCCESS;
}
