#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <expected>
#include <filesystem>
#include <memory>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/spdlog.h>

#include "app/console.hpp"
#include "app/campaigns.hpp"
#include "app/crash_report.hpp"
#include "app/display.hpp"
#include "app/game_data.hpp"
#include "app/game_setup.hpp"
#include "app/game_view.hpp"
#include "app/input_script.hpp"
#include "app/installation.hpp"
#include "app/key_bindings.hpp"
#include "app/main_menu.hpp"
#include "app/match.hpp"
#include "app/model_browser.hpp"
#include "app/model_viewer.hpp"
#include "app/second_game.hpp"
#include "app/second_map_viewer.hpp"
#include "app/second_mission.hpp"
#include "app/second_rules.hpp"
#include "app/music_box.hpp"
#include "app/net_game.hpp"
#include "app/options.hpp"
#include "app/options_window.hpp"
#include "app/product.hpp"
#include "app/replay_file.hpp"
#include "app/settings.hpp"
#include "app/setup_screen.hpp"
#include "app/sound_player.hpp"
#include "app/start_menu.hpp"
#include "app/ui.hpp"
#include "app/updates.hpp"
#include "render/renderer.hpp"
#include "sim/replay.hpp"
#include "update/system.hpp"
#include "vkte_window/event_handler.hpp"

namespace
{
std::filesystem::path get_user_directory(const app::Options& options)
{
	if (options.user_directory) return *options.user_directory;
	char* const path = SDL_GetPrefPath(nullptr, app::product_id);
	const std::filesystem::path directory = path ? path : ".";
	SDL_free(path);
	return directory;
}

std::filesystem::path get_crash_directory(const app::Options& options)
{
	return (get_user_directory(options) / "crashes").make_preferred();
}

std::filesystem::path get_log_path(const app::Options& options)
{
	return (get_user_directory(options) / "log.txt").make_preferred();
}

bool is_automated(const app::Options& options)
{
	return options.frame_limit || options.input_path || options.simulated_seconds || options.check_replay_path;
}

// Those of the last times are kept, as the player may start the program again before looking for what went wrong.
void keep_old_logs(const std::filesystem::path& path)
{
	constexpr int kept_count = 3;
	const auto get_old_path = [&](int age) { return path.parent_path() / std::format("log-{}.txt", age); };
	std::error_code error;
	for (int age = kept_count; age > 1; age--) std::filesystem::rename(get_old_path(age - 1), get_old_path(age), error);
	std::filesystem::rename(path, get_old_path(1), error);
}

void start_log(const app::Options& options)
{
	// a check doesn't touch what is there about the player's games
	if (is_automated(options) && !options.user_directory) return;
	try
	{
		keep_old_logs(get_log_path(options));
		spdlog::default_logger()->sinks().push_back(std::make_shared<spdlog::sinks::basic_file_sink_mt>(get_log_path(options).string(), true));
	}
	catch (const spdlog::spdlog_ex& e)
	{
		spdlog::warn("There is no log file: {}", e.what());
	}
	spdlog::flush_on(spdlog::level::info);
	spdlog::info("{} {}", app::product_name, app::product_version);
	app::start_crash_reports(get_crash_directory(options), get_log_path(options));
}

std::filesystem::path get_settings_path(const app::Options& options)
{
	return get_user_directory(options) / "settings.txt";
}

void save_settings(const app::Settings& settings, const app::Options& options)
{
	try
	{
		app::save_settings(settings, get_settings_path(options));
	}
	catch (const std::exception& e)
	{
		// they are asked for again next time
		spdlog::warn("{}", e.what());
	}
}

// The game that the options or the settings name, or that is in one of the usual places; the error tells what is wrong with it, and
// is empty if there simply is none.
std::expected<std::filesystem::path, std::string> find_game(const app::Options& options)
{
	if (options.game_directory) return app::find_game_in(*options.game_directory);
	if (const std::optional<std::filesystem::path> directory = app::load_settings(get_settings_path(options)).game_directory)
	{
		std::expected<std::filesystem::path, std::string> game = app::find_game_in(*directory);
		return game ? game : std::unexpected(directory->string() + ": " + game.error());
	}
	const std::vector<std::filesystem::path> installations = app::find_installations();
	if (installations.empty()) return std::unexpected("");
	return installations[0];
}

app::Game get_game(formats::GameVersion version)
{
	return version == formats::GameVersion::Second ? app::Game::Second : version == formats::GameVersion::Third ? app::Game::Third : app::Game::First;
}

const char* get_game_name(app::Game game)
{
	return game == app::Game::First ? "Empire Earth" : game == app::Game::Second ? "Empire Earth II" : "Empire Earth III";
}

std::optional<std::filesystem::path>& get_directory(app::Settings& settings, app::Game game)
{
	return game == app::Game::First ? settings.game_directory : game == app::Game::Second ? settings.second_game_directory : settings.third_game_directory;
}

// the same for a sequel, which isn't needed; if it can't be found, that is nothing to tell
std::optional<std::filesystem::path> find_sequel(const app::Options& options, app::Game game)
{
	if (const std::optional<std::string>& given = game == app::Game::Second ? options.second_game_directory : options.third_game_directory) return *given;
	app::Settings settings = app::load_settings(get_settings_path(options));
	if (const std::optional<std::filesystem::path>& directory = get_directory(settings, game))
	{
		if (const std::expected<std::filesystem::path, std::string> found = app::find_game_in(*directory, game)) return *found;
	}
	const std::vector<std::filesystem::path> installations = app::find_installations(game);
	return installations.empty() ? std::nullopt : std::optional(installations[0]);
}

// by Game
using GameDirectories = std::array<std::optional<std::filesystem::path>, 3>;

// for what runs without a player who could be asked
std::filesystem::path get_game_directory(const app::Options& options, formats::GameVersion version = formats::GameVersion::Original)
{
	if (is_sequel(version))
	{
		const app::Game sequel = get_game(version);
		const std::optional<std::filesystem::path> directory = find_sequel(options, sequel);
		if (!directory) throw std::runtime_error(std::format("{} was not found. Tell where it is installed with {} <directory>.", get_game_name(sequel), sequel == app::Game::Second ? "--second-game" : "--third-game"));
		return *directory;
	}
	const std::expected<std::filesystem::path, std::string> game = find_game(options);
	if (!game) throw std::runtime_error("Empire Earth was not found. " + (game.error().empty() ? "Tell where it is installed with --game <directory>." : game.error()));
	return *game;
}

// what a game is played with
struct LoadedGame
{
	std::unique_ptr<const app::GameData> first_data;
	std::unique_ptr<const app::GameRules> first_rules;
	// instead of the others
	std::unique_ptr<const app::SecondGame> second;

	const app::GameData& get_data() const { return second ? second->data : *first_data; }
	const app::GameRules& get_rules() const { return second ? second->rules : *first_rules; }
};

app::GameData load_data(const std::filesystem::path& game_directory, formats::GameVersion version)
{
	if (version == formats::GameVersion::Original) return app::GameData(game_directory, std::nullopt);
	const std::optional<std::filesystem::path> expansion = app::find_expansion(game_directory);
	if (!expansion) throw std::runtime_error("The Art of Conquest was not found. It has to be installed next to Empire Earth.");
	return app::GameData(game_directory, *expansion);
}

// throws if the version isn't there or can't be read
LoadedGame load_game(const std::filesystem::path& game_directory, formats::GameVersion version, bool is_for_missions = false)
{
	LoadedGame game;
	if (is_sequel(version))
	{
		game.second = app::load_second_game(std::make_shared<const app::SecondGameModels>(game_directory));
		return game;
	}
	game.first_data = std::make_unique<const app::GameData>(load_data(game_directory, version));
	game.first_rules = std::make_unique<const app::GameRules>(*game.first_data, is_for_missions);
	return game;
}

std::filesystem::path get_save_directory(const app::Options& options)
{
	return get_user_directory(options) / "saves";
}

app::GameView::Start make_start(const app::Options& options)
{
	app::GameView::Start start{.distance = options.map_distance, .target = std::nullopt, .replay = std::nullopt, .record_path = options.record_path, .speed = options.speed, .has_fog = !options.reveals_map};
	start.save_directory = get_save_directory(options);
	if (options.map_target) start.target = glm::vec2((*options.map_target)[0], (*options.map_target)[1]);
	if (options.replay_path) start.replay = app::load_replay(*options.replay_path);
	if (options.continue_path) start.saved_game = app::load_replay(*options.continue_path);
	return start;
}

// It has to be the same after a crash, so it is saved right away.
uint64_t get_player_key(const app::Options& options)
{
	app::Settings settings = app::load_settings(get_settings_path(options));
	if (settings.player_key != 0) return settings.player_key;
	std::random_device random;
	while (settings.player_key == 0) settings.player_key = uint64_t(random()) << 32 | random();
	if (!is_automated(options) || options.user_directory) save_settings(settings, options);
	return settings.player_key;
}

// automated checks don't depend on the user's, only on those of their own directory
bool uses_graphics_settings(const app::Options& options)
{
	return !options.window_size && (options.user_directory || (!options.input_path && !options.frame_limit));
}

// scripts expect the usual ones
bool uses_own_keys(const app::Options& options)
{
	return options.user_directory || !options.input_path;
}

// only the parts of the settings that are about graphics count
app::Settings load_graphics_settings(const app::Options& options)
{
	return uses_graphics_settings(options) ? app::load_settings(get_settings_path(options)) : app::Settings();
}

std::unique_ptr<render::Renderer> make_renderer(const app::Options& options, const app::GraphicsSettings& graphics)
{
	render::RendererSettings settings;
	settings.window_title = app::product_name;
	settings.gpu_name = options.gpu_name;
	settings.window_width = uint32_t(graphics.window_size.width);
	settings.window_height = uint32_t(graphics.window_size.height);
	if (options.window_size)
	{
		settings.window_width = (*options.window_size)[0];
		settings.window_height = (*options.window_size)[1];
	}
	settings.validation = options.validation;
	// an installed program has them next to it
	const char* const program_directory = SDL_GetBasePath();
	const std::filesystem::path shader_directory = std::filesystem::path(program_directory ? program_directory : "") / "shaders";
	if (std::filesystem::exists(shader_directory)) settings.shader_directory = shader_directory.generic_string();
	try
	{
		return std::make_unique<render::Renderer>(settings);
	}
	catch (const std::exception& e)
	{
		spdlog::error("{}", e.what());
		throw std::runtime_error("The graphics can't be started. This needs a graphics card with a driver for Vulkan 1.4; a newer driver often helps.\n\nDetails are in " + get_log_path(options).string());
	}
}

// what goes on in a new window after the graphics were lost
struct Session
{
	std::optional<app::InputScript> input_script;
	bool show_debug_ui = false;
	uint32_t drawn_frames = 0;
	uint32_t next_test_crash = 60;
	// when the graphics were lost, and what the player is told if they don't come back
	std::vector<std::chrono::steady_clock::time_point> losses;
	bool has_lost_graphics = false;
	std::string loss_message;
	std::optional<std::filesystem::path> loss_report;
};

// The window with what happens in every frame, whatever it shows.
class Shell
{
public:
	Shell(const app::Options& options, render::Renderer& renderer, app::Display& display, app::KeyBindings& keys, Session& session) : session(session), options(options), renderer(renderer), display(display), keys(keys), gpu_name(renderer.get_gpu_name())
	{
		SDL_AddEventWatch(&Shell::watch, this);
	}
	~Shell() { SDL_RemoveEventWatch(&Shell::watch, this); }
	Shell(const Shell&) = delete;
	Shell& operator=(const Shell&) = delete;

	// one frame, unless the viewer is done; returns false if the program should end
	bool show(app::Viewer& viewer)
	{
		// some systems don't show anything while the window can't be seen, but the game goes on
		if (!renderer.wait_until_ready(max_frame_time))
		{
			// they stay there until they can be answered
			SDL_PumpEvents();
			if (SDL_HasEvent(SDL_EVENT_QUIT) || SDL_HasEvent(SDL_EVENT_WINDOW_CLOSE_REQUESTED)) return false;
			const std::chrono::steady_clock::time_point time = std::chrono::steady_clock::now();
			viewer.go_on_unseen(std::chrono::duration<float>(time - last_time).count());
			last_time = time;
			return true;
		}
		event_handler.begin_frame();
		keys.begin_frame();
		if (session.input_script) session.input_script->play(session.drawn_frames, [&](const std::string& path) { renderer.request_screenshot(path); });
		SDL_Event event;
		// some events only return when the player lets go of the window
		polling_viewer = &viewer;
		const auto stop_watching = [&](void*) { polling_viewer = nullptr; };
		const std::unique_ptr<void, decltype(stop_watching)> guard(this, stop_watching);
		while (SDL_PollEvent(&event))
		{
			if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) return false;
			if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || event.type == SDL_EVENT_WINDOW_RESTORED) renderer.request_resize();
			if (event.type == SDL_EVENT_WINDOW_MINIMIZED) is_minimized = true;
			if (event.type == SDL_EVENT_WINDOW_RESTORED || event.type == SDL_EVENT_WINDOW_MAXIMIZED) is_minimized = false;
			if (!keys.dispatch_event(event)) event_handler.dispatch_event(event);
		}
		if (keys.was_pressed(app::KeyAction::Fullscreen)) display.toggle_fullscreen();
		if (keys.was_pressed(app::KeyAction::DebugWindow)) session.show_debug_ui = !session.show_debug_ui;
		const std::chrono::steady_clock::time_point time = std::chrono::steady_clock::now();
		viewer.handle_input(event_handler, std::chrono::duration<float>(time - last_time).count());
		last_time = time;
		if (options.crash_kind && session.drawn_frames == session.next_test_crash)
		{
			session.next_test_crash *= 2;
			crash(*options.crash_kind);
		}
		if (viewer.is_done()) return true;

		if (options.screenshot_path && session.drawn_frames + 1 == *options.frame_limit) renderer.request_screenshot(*options.screenshot_path);
		const auto draw_ui = [&]
		{
			const vk::Extent2D resolution = renderer.get_resolution();
			ImGui::SetWindowSize(ImVec2(0.0f, 0.0f)); // fits the contents
			ImGui::Text("%s", gpu_name.c_str());
			ImGui::Text("%u x %u, %.1f fps", resolution.width, resolution.height, double(ImGui::GetIO().Framerate));
			viewer.draw_debug_ui();
			ImGui::Text("%s hides this window", keys.get_name(app::KeyAction::DebugWindow).c_str());
			viewer.draw_overlay();
		};
		// it has no size to draw into
		if (is_minimized) std::this_thread::sleep_for(std::chrono::milliseconds(10));
		else if (renderer.draw_frame(viewer.get_view(renderer.get_resolution()), draw_ui, session.show_debug_ui)) session.drawn_frames++;
		// nothing paces the loop while there is nothing to draw into
		else std::this_thread::sleep_for(std::chrono::milliseconds(10));
		return !options.frame_limit || session.drawn_frames < *options.frame_limit;
	}

	// the time since the last frame doesn't count, such as after loading
	void restart_time() { last_time = std::chrono::steady_clock::now(); }

	Session& session;

private:
	// one tick of the game
	static constexpr std::chrono::milliseconds max_frame_time{50};

	// While the window is moved or resized, SDL only calls this, many times a second and within SDL_PollEvent().
	static bool SDLCALL watch(void* shell, SDL_Event* event)
	{
		Shell& self = *static_cast<Shell*>(shell);
		if (event->type != SDL_EVENT_WINDOW_EXPOSED || event->window.data1 != 1 || !self.polling_viewer) return true;
		const std::chrono::steady_clock::time_point time = std::chrono::steady_clock::now();
		self.polling_viewer->keep_going(std::chrono::duration<float>(time - self.last_time).count());
		self.last_time = time;
		return true;
	}

	// to try out what the program does then
	static void crash(app::Options::CrashKind kind)
	{
		using Kind = app::Options::CrashKind;
		if (kind == Kind::Error) throw std::runtime_error("This error is only a test");
		if (kind == Kind::Graphics) throw render::GraphicsLost("This is only a test\n");
		if (kind == Kind::Abort) std::abort();
		int* volatile nothing = nullptr;
		*nothing = 1;
	}

	app::Viewer* polling_viewer = nullptr;
	const app::Options& options;
	render::Renderer& renderer;
	app::Display& display;
	app::KeyBindings& keys;
	std::string gpu_name;
	// needs the renderer's UI, which gets the events first
	vkte::EventHandler event_handler;
	bool is_minimized = false;
	std::chrono::steady_clock::time_point last_time = std::chrono::steady_clock::now();
};

// ends the program, after a report was written
class Crash : public std::runtime_error
{
public:
	Crash(const std::string& message, std::optional<std::filesystem::path> new_report) : std::runtime_error(message), report(std::move(new_report)) {}
	const std::optional<std::filesystem::path>& get_report() const { return report; }

private:
	std::optional<std::filesystem::path> report;
};

// everything that is lost when the driver gives up on the GPU
struct Graphics
{
	std::unique_ptr<render::Renderer> renderer;
	app::Display display;
	Shell shell;
	app::UiFonts fonts;

	Graphics(const app::Options& options, std::unique_ptr<render::Renderer> new_renderer, const app::GraphicsSettings& settings, app::KeyBindings& keys, Session& session, std::optional<SDL_Point> position = std::nullopt) : renderer(std::move(new_renderer)), display(*renderer, settings, position), shell(options, *renderer, display, keys, session), fonts(app::UiFonts::load())
	{
		app::set_crash_context("Graphics", "\n" + renderer->describe_graphics());
		spdlog::info("{}", renderer->describe_graphics());
	}
};

// Replaces what was lost. The driver may need a moment until it works again, in which the others in a game hear that this one is still there.
void restart_graphics(const app::Options& options, std::unique_ptr<Graphics>& graphics, app::KeyBindings& keys, Session& session, app::NetGame* net_game)
{
	constexpr int max_attempts = 10;
	const app::GraphicsSettings settings = graphics->display.get_settings();
	const SDL_Point position = graphics->display.get_position();
	graphics.reset();
	for (int attempt = 1; attempt <= max_attempts; attempt++)
	{
		if (net_game) net_game->update();
		try
		{
			graphics = std::make_unique<Graphics>(options, make_renderer(options, settings), settings, keys, session, position);
			spdlog::info("The graphics work again");
			return;
		}
		catch (const std::exception& e)
		{
			spdlog::error("Attempt {}: {}", attempt, e.what());
			// also the window that is left of it
			SDL_Quit();
		}
		for (int i = 0; i < 20; i++)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
			if (net_game) net_game->update();
		}
	}
	throw Crash(session.loss_message, session.loss_report);
}

enum class FrameResult
{
	Shown,
	// the program should end
	Ended,
	// they have to be started again
	LostGraphics
};

// Something is wrong if it happens again and again, so the program gives up then.
bool can_restart_graphics(Session& session)
{
	constexpr std::size_t max_losses = 3;
	constexpr std::chrono::minutes window(5);
	const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	std::erase_if(session.losses, [&](std::chrono::steady_clock::time_point time) { return now - time > window; });
	session.losses.push_back(now);
	return session.losses.size() <= max_losses;
}

// Shell::show(), but an error leaves a report and the game that is played, if any
FrameResult show_frame(const app::Options& options, Shell& shell, app::Viewer& viewer, const app::GameView* game)
{
	try
	{
		return shell.show(viewer) ? FrameResult::Shown : FrameResult::Ended;
	}
	catch (const std::exception& e)
	{
		const render::GraphicsLost* const loss = dynamic_cast<const render::GraphicsLost*>(&e);
		const std::string details = loss ? loss->get_details() : "";
		spdlog::error("{}\n{}", e.what(), details);
		std::string message = std::string(e.what()) + ", so the program can't go on.";
		if (loss) message += " A newer driver of the graphics card may help.";
		std::optional<sim::Replay> replay;
		if (game) replay = game->get_replay();
		if (game && game->is_worth_saving() && uses_graphics_settings(options))
		{
			app::write_autosave(*replay, get_save_directory(options));
			message += "\n\nThe game is kept as \"Autosave\".";
		}
		const std::optional<std::filesystem::path> report = app::write_crash_report(e, details, replay ? &*replay : nullptr);
		if (report) message += "\n\nA report that helps to find the cause is in " + report->string();
		if (loss && can_restart_graphics(shell.session))
		{
			shell.session.loss_message = message;
			shell.session.loss_report = report;
			return FrameResult::LostGraphics;
		}
		throw Crash(message, report);
	}
}

// how to go on after the data of the other version of the game was loaded
struct Continuation
{
	formats::GameVersion version = formats::GameVersion::Original;
	// those that the menu has
	std::optional<app::SkirmishSettings> skirmish_settings;
	bool shows_skirmish = false;
	std::optional<std::filesystem::path> saved_game;
	// the name of its match
	std::optional<std::string> mission;
	// what was played when the graphics were lost
	std::optional<app::GameView::Interrupted> interrupted;
	// what went wrong
	std::string message;
};

struct PlayResult
{
	bool wants_start_menu = false;
	std::optional<Continuation> continuation;
	// the continuation is for the same game with new ones
	bool has_lost_graphics = false;
};

// none after the last one
std::optional<std::string> find_next_mission(const std::vector<app::Campaign>& campaigns, const std::string& match_name)
{
	for (const app::Campaign& campaign : campaigns)
	{
		const auto mission = std::ranges::find(campaign.missions, match_name, &app::Campaign::Mission::match_name);
		if (mission != campaign.missions.end() && mission + 1 != campaign.missions.end()) return (mission + 1)->match_name;
	}
	return std::nullopt;
}

// what the player has changed since they were loaded
void take_settings(app::Settings& settings, const app::Options& options, const app::Display& display, const app::KeyBindings& keys, const app::Preferences& preferences, const app::Updates* updates)
{
	const app::Preferences old_preferences = settings.preferences;
	settings.preferences = preferences;
	if (options.is_muted)
	{
		settings.preferences.sound_volume = old_preferences.sound_volume;
		settings.preferences.music_volume = old_preferences.music_volume;
	}
	if (uses_graphics_settings(options))
	{
		settings.graphics = display.get_settings();
		settings.has_own_graphics = true;
	}
	if (uses_own_keys(options)) settings.keys = keys.get_map();
	if (updates) settings.updates_automatically = updates->is_automatic();
}

// the menu and the games that are started from it, or what the options tell
PlayResult play(const app::Options& options, const app::GameData& data, const app::GameRules& rules, Graphics& graphics, app::KeyBindings& keys, app::Preferences& preferences, const app::Updates* updates, std::unique_ptr<app::NetGame>& net_game, bool is_first, Continuation continuation)
{
	render::Renderer& renderer = *graphics.renderer;
	app::Display& display = graphics.display;
	Shell& shell = graphics.shell;
	const app::UiFonts& fonts = graphics.fonts;
	app::Ui ui(data, renderer, fonts, keys);
	// before the settings are read, which are saved again at the end
	get_player_key(options);
	const app::Settings settings = app::load_settings(get_settings_path(options));
	app::SoundPlayer sound_player(data);
	app::MusicBox music_box(data, options.is_muted ? 0.0f : preferences.music_volume);

	const std::filesystem::path save_directory = get_save_directory(options);
	const std::vector<app::Campaign> campaigns = data.second_game ? app::find_second_campaigns(*data.second_game, data.second_game->read_texts()) : app::find_campaigns(data.game_directory, app::find_expansion(data.game_directory));
	const std::vector<app::SecondMapInfo> second_maps = data.second_game ? app::find_second_maps(data.game_directory) : std::vector<app::SecondMapInfo>();
	app::CampaignProgress progress(get_user_directory(options) / "campaigns.txt");
	// made when they are first needed; the viewer uses them
	std::optional<app::GameRules> mission_rules;
	const auto get_rules = [&](const std::string& match_name) -> const app::GameRules&
	{
		// those of Empire Earth II are the same for both
		if (!app::is_mission(match_name) || data.second_game) return rules;
		if (!mission_rules) mission_rules.emplace(data, true);
		return *mission_rules;
	};
	// of the campaign that a mission is from
	const auto find_files = [&](const std::string& match_name) -> std::optional<app::CampaignFiles>
	{
		if (data.second_game) return std::nullopt;
		for (const app::Campaign& campaign : campaigns)
		{
			if (std::ranges::contains(campaign.missions, match_name, &app::Campaign::Mission::match_name)) return app::CampaignFiles(campaign.path);
		}
		return std::nullopt;
	};
	ui.get_formation() = settings.formation;
	app::NetIdentity identity{.name = settings.player_name, .host_address = options.host_address.value_or(settings.host_address), .is_local = options.is_local, .key = get_player_key(options)};
	std::unique_ptr<app::Viewer> viewer;
	// what the viewer is as well while it is shown
	app::MainMenu* menu = nullptr;
	app::GameView* game_view = nullptr;
	// those of the last game
	std::optional<app::SkirmishSettings> skirmish_settings = continuation.skirmish_settings;
	std::optional<std::filesystem::path> expansion = app::find_expansion(data.game_directory);
	// the title screen is the same whichever game is loaded
	if (expansion && data.version == formats::GameVersion::Original)
	{
		try
		{
			ui.add_images(*expansion / "Data" / "data.ssa");
		}
		catch (const std::exception& e)
		{
			spdlog::warn("The Art of Conquest can't be used: {}", e.what());
			expansion.reset();
		}
	}
	const bool has_expansion = expansion.has_value();
	app::OptionsWindow options_window(fonts, display, keys, preferences, has_expansion);
	options_window.set_button_frame(ui.find_button_frame());
	const auto apply_preferences = [&]
	{
		sound_player.set_volume(options.is_muted ? 0.0f : preferences.sound_volume);
		music_box.set_volume(options.is_muted ? 0.0f : preferences.music_volume);
		if (has_expansion) ui.show_expansion_title(preferences.shows_expansion_title);
	};
	apply_preferences();
	const auto show_menu = [&]
	{
		std::unique_ptr<app::MainMenu> new_menu = std::make_unique<app::MainMenu>(ui, sound_player, net_game, identity, rules, campaigns, progress, second_maps, save_directory, skirmish_settings, has_expansion);
		menu = new_menu.get();
		game_view = nullptr;
		viewer = std::move(new_menu);
	};
	const bool starts_with_menu = (options.map_name.empty() || options.hosts) && options.model_name.empty();
	if (continuation.interrupted)
	{
		app::GameView::Interrupted& interrupted = *continuation.interrupted;
		const std::string match_name = interrupted.match ? interrupted.match->name : interrupted.start.saved_game->map_name;
		const app::GameRules& match_rules = get_rules(match_name);
		app::Match match = interrupted.match ? *std::move(interrupted.match) : app::make_match(data, match_rules, match_name);
		interrupted.start.campaign_files = find_files(match_name);
		std::unique_ptr<app::GameView> game = std::make_unique<app::GameView>(renderer, ui, options_window, sound_player, music_box, match_rules, std::move(match), std::move(interrupted.start), std::move(interrupted.kept));
		game->tell("The graphics driver had stopped working, so the graphics were started again");
		game_view = game.get();
		viewer = std::move(game);
	}
	else if (!options.map_name.empty() && !options.hosts)
	{
		const app::GameRules& match_rules = get_rules(options.map_name);
		app::Match match = app::make_match(data, match_rules, options.map_name);
		app::GameView::Start start = make_start(options);
		start.campaign_files = find_files(match.name);
		start.has_fog = start.has_fog && match.has_fog;
		std::unique_ptr<app::GameView> game = std::make_unique<app::GameView>(renderer, ui, options_window, sound_player, music_box, match_rules, std::move(match), std::move(start));
		game_view = game.get();
		viewer = std::move(game);
	}
	else if (!options.model_name.empty())
	{
		viewer = std::make_unique<app::ModelViewer>(renderer, fonts, std::make_shared<app::ModelBrowser>(data.game_directory), options.model_name, false);
	}
	else
	{
		show_menu();
		if (continuation.shows_skirmish) menu->show_skirmish();
		if (continuation.saved_game) menu->load(*continuation.saved_game);
		if (continuation.mission) menu->start_mission(*continuation.mission);
		menu->show_message(continuation.message);
		if (is_first && options.host_address) menu->join();
		if (is_first && options.hosts) menu->host(app::read_unfinished_skirmish(options.map_name));
	}
	shell.restart_time();

	// before the player leaves a game; not for those of scripts, unless they have a directory of their own
	const auto keep_game = [&]
	{
		if (game_view && game_view->is_worth_saving() && uses_graphics_settings(options)) app::write_autosave(game_view->get_replay(), save_directory);
	};
	std::string saved_address = settings.host_address;
	PlayResult result;
	while (true)
	{
		const FrameResult frame = show_frame(options, shell, *viewer, game_view);
		if (frame == FrameResult::Ended) break;
		if (frame == FrameResult::LostGraphics)
		{
			result.has_lost_graphics = true;
			result.continuation = Continuation{.version = data.version, .skirmish_settings = skirmish_settings, .shows_skirmish = net_game != nullptr};
			if (game_view) result.continuation->interrupted = game_view->interrupt();
			break;
		}
		if (game_view)
		{
			const uint64_t seconds = game_view->get_tick_count() / uint64_t(sim::ticks_per_second);
			app::set_crash_context("Game", std::format("{}, {}:{:02}", game_view->get_match_name(), seconds / 60, seconds % 60));
		}
		else app::set_crash_context("Game", "");
		if (net_game) net_game->update();
		if (net_game && !net_game->is_host() && !is_automated(options) && saved_address != identity.host_address)
		{
			// for whoever has to come back after a crash
			saved_address = identity.host_address;
			app::Settings current_settings = app::load_settings(get_settings_path(options));
			current_settings.player_name = identity.name;
			current_settings.host_address = identity.host_address;
			save_settings(current_settings, options);
		}
		apply_preferences();
		music_box.set_in_game(!menu);
		music_box.update();
		if (game_view && game_view->take_victory()) progress.add(game_view->get_match_name());
		if (viewer->is_done())
		{
			const std::string last_match = game_view ? game_view->get_match_name() : std::string();
			const std::optional<app::GameView::Continuation> next = game_view ? game_view->take_continuation() : std::nullopt;
			keep_game();
			result.wants_start_menu = menu && menu->wants_start_menu();
			if (menu || !starts_with_menu) break;
			show_menu();
			// the view used it until now
			net_game.reset();
			if (last_match.starts_with(app::mission_prefix))
			{
				if (next == app::GameView::Continuation::SameMission) menu->start_mission(last_match);
				else if (const std::optional<std::string> mission = next ? find_next_mission(campaigns, last_match) : std::nullopt) menu->show_mission(*mission);
				else menu->show_missions_with(last_match);
			}
			continue;
		}
		if (game_view)
		{
			// the menu shows that it is loading
			std::optional<std::filesystem::path> saved_game = game_view->take_saved_game();
			if (!saved_game) continue;
			// the game that is played only ends if the other one can be loaded
			try
			{
				if (app::get_version(app::load_replay(*saved_game).map_name) == formats::GameVersion::Expansion && !has_expansion) throw std::runtime_error("This game needs The Art of Conquest");
			}
			catch (const std::exception& e)
			{
				game_view->tell(e.what());
				continue;
			}
			// it would replace the one that is loaded
			if (*saved_game != app::get_autosave_path(save_directory)) keep_game();
			show_menu();
			menu->load(std::move(*saved_game));
		}
		if (!menu) continue;
		if (const std::optional<app::SkirmishSettings> other_settings = menu->get_settings_for_other_version())
		{
			result.continuation = Continuation{.version = other_settings->version, .skirmish_settings = other_settings, .shows_skirmish = true};
			break;
		}
		const std::optional<app::SkirmishSettings> skirmish = menu->take_start();
		const std::optional<std::filesystem::path> saved_game = menu->take_saved_game();
		const std::optional<std::string> mission = menu->take_mission();
		if (!skirmish && !saved_game && !mission) continue;
		try
		{
			if (skirmish) skirmish_settings = skirmish;
			app::GameView::Start start{.save_directory = save_directory};
			if (mission && app::get_version(*mission) != data.version)
			{
				result.continuation = Continuation{.version = app::get_version(*mission), .skirmish_settings = skirmish_settings, .mission = mission};
				break;
			}
			if (saved_game)
			{
				start.saved_game = app::load_replay(*saved_game);
				if (const formats::GameVersion version = app::get_version(start.saved_game->map_name); version != data.version)
				{
					result.continuation = Continuation{.version = version, .skirmish_settings = skirmish_settings, .saved_game = saved_game};
					break;
				}
			}
			const std::string match_name = saved_game ? start.saved_game->map_name : mission.value_or(std::string(app::skirmish_prefix));
			const app::GameRules& match_rules = get_rules(match_name);
			app::Match match = skirmish ? app::make_skirmish(*skirmish, data, match_rules, net_game ? net_game->get_player() : sim::PlayerId(1)) : app::make_match(data, match_rules, match_name);
			start.campaign_files = find_files(match.name);
			start.has_fog = match.has_fog;
			start.net = net_game.get();
			std::unique_ptr<app::GameView> game = std::make_unique<app::GameView>(renderer, ui, options_window, sound_player, music_box, match_rules, std::move(match), std::move(start));
			menu = nullptr;
			game_view = game.get();
			viewer = std::move(game);
			app::set_crash_context("Graphics", "\n" + renderer.describe_graphics());
			spdlog::info("Playing {}", game_view->get_match_name());
		}
		catch (const std::exception& e)
		{
			if (!saved_game && !mission && !net_game) throw;
			net_game.reset();
			menu->show_message(e.what());
		}
		shell.restart_time();
	}
	// the window was closed, as otherwise there is a menu now
	if (!result.has_lost_graphics && !viewer->is_done()) keep_game();
	// a resolution that is only tried out isn't kept
	options_window.close();
	app::Settings new_settings = settings;
	take_settings(new_settings, options, display, keys, preferences, updates);
	new_settings.player_name = identity.name;
	if (!options.host_address) new_settings.host_address = identity.host_address;
	new_settings.formation = ui.get_formation();
	if (new_settings != settings) save_settings(new_settings, options);
	return result;
}

constexpr const char* first_shown_model = "CitizenM";
constexpr const char* first_shown_map = "Three Crowns";

// the maps and models of Empire Earth II or III, starting with one of them; throws if it can't be read
void show_second_game(const std::filesystem::path& directory, const app::Options& options, render::Renderer& renderer, const app::UiFonts& fonts, Shell& shell)
{
	const auto game = std::make_shared<app::SecondGameModels>(directory);
	spdlog::info("{} is in {}", get_game_name(game->is_third() ? app::Game::Third : app::Game::Second), directory.string());
	const std::string& model_name = options.model_name;
	const std::string map_name = options.map_name.empty() ? first_shown_map : options.map_name;
	bool shows_maps = model_name.empty();
	while (true)
	{
		std::unique_ptr<app::SecondMapViewer> map_viewer;
		std::unique_ptr<app::ModelViewer> model_viewer;
		if (shows_maps)
		{
			map_viewer = std::make_unique<app::SecondMapViewer>(renderer, fonts, *game, directory, map_name);
			if (options.map_target) map_viewer->look_at(glm::vec2((*options.map_target)[0], (*options.map_target)[1]), *options.map_distance);
		}
		else model_viewer = std::make_unique<app::ModelViewer>(renderer, fonts, game, model_name.empty() ? first_shown_model : model_name, true);
		app::Viewer& viewer = shows_maps ? static_cast<app::Viewer&>(*map_viewer) : *model_viewer;
		shell.restart_time();
		while (!viewer.is_done())
		{
			if (!shell.show(viewer)) return;
		}
		renderer.clear_models();
		renderer.remove_terrain();
		if (shows_maps ? !map_viewer->wants_models() : !model_viewer->wants_maps()) return;
		shows_maps = !shows_maps;
	}
}

// Shows the start menu until a game is chosen that has a folder, and asks for that if needed. None to quit. The message is what went wrong before.
std::optional<app::Game> choose_game(const app::Options& options, GameDirectories& directories, std::unique_ptr<Graphics>& graphics, app::KeyBindings& keys, app::Preferences& preferences, app::Updates* updates, std::string message, std::optional<std::filesystem::path> crash_report)
{
	std::optional<app::Game> game;
	bool has_ended = false;
	const std::optional<std::filesystem::path>& first_directory = directories[std::size_t(app::Game::First)];
	const auto show_until_done = [&](app::Viewer& viewer)
	{
		FrameResult frame = FrameResult::Shown;
		while (!viewer.is_done() && frame == FrameResult::Shown) frame = show_frame(options, graphics->shell, viewer, nullptr);
		has_ended = frame == FrameResult::Ended;
		graphics->shell.session.has_lost_graphics = frame == FrameResult::LostGraphics;
		return frame != FrameResult::LostGraphics;
	};
	while (!game && !has_ended)
	{
		if (graphics->shell.session.has_lost_graphics)
		{
			Session& session = graphics->shell.session;
			session.has_lost_graphics = false;
			restart_graphics(options, graphics, keys, session, nullptr);
		}
		app::Display& display = graphics->display;
		const app::UiFonts& fonts = graphics->fonts;
		const bool has_expansion = first_directory && app::find_expansion(*first_directory);
		app::OptionsWindow options_window(fonts, display, keys, preferences, has_expansion);
		app::StartMenu menu(fonts, options_window, updates, {.first = first_directory, .has_expansion = has_expansion, .second = directories[std::size_t(app::Game::Second)], .third = directories[std::size_t(app::Game::Third)]}, std::exchange(message, {}), std::exchange(crash_report, std::nullopt));
		if (!show_until_done(menu)) continue;
		options_window.close();
		const std::optional<app::StartMenu::Choice> choice = menu.get_result();
		if (!choice) break;
		if (!choice->changes_folder)
		{
			game = choice->game;
			break;
		}
		std::optional<std::filesystem::path>& directory = directories[std::size_t(choice->game)];
		app::SetupScreen setup(fonts, choice->game, directory, "");
		if (!show_until_done(setup)) continue;
		if (!setup.get_result()) continue;
		// somebody who has looked for a game that wasn't there wants to play it
		if (!directory) game = choice->game;
		directory = setup.get_result();
		app::Settings settings = app::load_settings(get_settings_path(options));
		get_directory(settings, choice->game) = directory;
		save_settings(settings, options);
	}
	const app::Settings settings = app::load_settings(get_settings_path(options));
	app::Settings new_settings = settings;
	take_settings(new_settings, options, graphics->display, keys, preferences, updates);
	if (new_settings != settings) save_settings(new_settings, options);
	return game;
}

void run(const app::Options& options, app::Updates* updates)
{
	if (options.input_path) app::InputScript::prepare();
	const app::Settings settings = load_graphics_settings(options);
	app::GraphicsSettings graphics_settings = settings.graphics;
	std::unique_ptr<render::Renderer> renderer = make_renderer(options, graphics_settings);
	// those that are a part of the processor can't do as much, until the player wants it
	if (uses_graphics_settings(options) && !settings.has_own_graphics && renderer->has_integrated_gpu()) graphics_settings.shadows = app::ShadowQuality::Low;
	app::KeyBindings keys(uses_own_keys(options) ? app::load_settings(get_settings_path(options)).keys : app::get_usual_keys());
	app::Preferences preferences = app::load_settings(get_settings_path(options)).preferences;
	Session session;
	if (options.input_path) session.input_script.emplace(*options.input_path);
	std::unique_ptr<Graphics> graphics = std::make_unique<Graphics>(options, std::move(renderer), graphics_settings, keys, session);

	// it doesn't need the first game
	const bool plays_sequel = is_sequel(app::get_version(options.map_name));
	const std::optional<std::string>& sequel_directory = options.third_game_directory ? options.third_game_directory : options.second_game_directory;
	if (sequel_directory && (!options.model_name.empty() || (!options.map_name.empty() && !plays_sequel)))
	{
		show_second_game(*sequel_directory, options, *graphics->renderer, graphics->fonts, graphics->shell);
		return;
	}

	// whoever gives these wants no questions
	const bool can_ask = !options.game_directory && !sequel_directory && options.map_name.empty() && options.model_name.empty();
	GameDirectories directories{std::nullopt, find_sequel(options, app::Game::Second), find_sequel(options, app::Game::Third)};
	std::optional<std::filesystem::path>& first_directory = directories[std::size_t(app::Game::First)];
	std::string message;
	if (can_ask)
	{
		const std::expected<std::filesystem::path, std::string> game = find_game(options);
		if (game) first_directory = *game;
		else message = game.error();
	}
	else if (!sequel_directory && !plays_sequel) first_directory = get_game_directory(options);

	// from when the player hosts or joins one until it ends, whichever version is loaded
	std::unique_ptr<app::NetGame> net_game;
	// scripts and those who join a game go to the main menu of the first game
	const bool is_for_player = can_ask && !options.input_path && !options.frame_limit && !options.host_address;
	bool chooses = options.chooses_game || is_for_player || (can_ask && !first_directory);
	bool is_first = true;
	const formats::GameVersion chosen_version = options.third_game_directory ? formats::GameVersion::Third : options.second_game_directory ? formats::GameVersion::Second : formats::GameVersion::Original;
	Continuation continuation{.version = options.map_name.empty() ? chosen_version : app::get_version(options.map_name)};
	LoadedGame loaded;
	// it is still there after the graphics were lost
	bool is_loaded = false;
	while (true)
	{
		if (std::exchange(chooses, false))
		{
			const std::optional<app::Game> game = choose_game(options, directories, graphics, keys, preferences, updates, std::exchange(message, {}), app::take_untold_crash(get_crash_directory(options)));
			if (!game) return;
			if (*game != app::Game::First) continuation = Continuation{.version = *game == app::Game::Second ? formats::GameVersion::Second : formats::GameVersion::Third};
		}
		const app::Game game = get_game(continuation.version);
		std::optional<std::filesystem::path>& directory = directories[std::size_t(game)];
		try
		{
			if (!is_loaded) loaded = LoadedGame();
			if (!directory) throw std::runtime_error("It was not found");
			if (!std::exchange(is_loaded, false)) loaded = load_game(*directory, continuation.version);
		}
		catch (const std::exception& e)
		{
			if (continuation.version == formats::GameVersion::Expansion && options.map_name.empty())
			{
				// the game itself may still be fine
				spdlog::error("The Art of Conquest: {}", e.what());
				net_game.reset();
				continuation = Continuation{.skirmish_settings = continuation.skirmish_settings, .message = std::string("The Art of Conquest can't be used: ") + e.what()};
				continue;
			}
			if (!can_ask) throw;
			const char* const name = get_game_name(game);
			spdlog::error("{}: {}", name, e.what());
			message = std::string("This copy of ") + name + " can't be read: " + e.what();
			directory.reset();
			net_game.reset();
			chooses = true;
			continuation = Continuation();
			continue;
		}
		spdlog::info("{} is in {}", get_game_name(game), loaded.get_data().game_directory.string());
		PlayResult result = play(options, loaded.get_data(), loaded.get_rules(), *graphics, keys, preferences, updates, net_game, std::exchange(is_first, false), std::move(continuation));
		if (result.has_lost_graphics)
		{
			restart_graphics(options, graphics, keys, session, net_game.get());
			is_loaded = true;
			continuation = *std::move(result.continuation);
			continue;
		}
		if (!result.wants_start_menu && !result.continuation) return;
		graphics->renderer->clear_models();
		graphics->renderer->remove_terrain();
		graphics->renderer->clear_ui_textures();
		chooses = result.wants_start_menu;
		continuation = result.continuation ? *std::move(result.continuation) : Continuation();
	}
}

// only if the player starts an installed program as usual
std::optional<std::string> find_update_url(const app::Options& options)
{
	if (options.update_url) return options.update_url;
	const bool is_usual = options.map_name.empty() && options.model_name.empty() && !options.input_path && !options.frame_limit;
	if (!is_usual || !update::is_installed()) return std::nullopt;
	return app::update_url;
}

// the program with its window
void show(const app::Options& options)
{
	// the installer starts it again afterwards if it was asked to
	if (!update::register_running_program(app::product_id)) return;
	start_log(options);
	std::optional<app::Updates> updates;
	if (const std::optional<std::string> url = find_update_url(options)) updates.emplace(*url, get_user_directory(options) / "updates", get_save_directory(options), app::load_settings(get_settings_path(options)).updates_automatically);
	run(options, updates ? &*updates : nullptr);
	if (updates) updates->finish();
}

int check_replay(const app::Options& options)
{
	const sim::Replay replay = app::load_replay(*options.check_replay_path);
	const formats::GameVersion version = app::get_version(replay.map_name);
	const LoadedGame loaded = load_game(get_game_directory(options, version), version, app::is_mission(replay.map_name));
	const app::GameData& data = loaded.get_data();
	const app::GameRules& rules = loaded.get_rules();
	const std::optional<sim::Replay::Checkpoint> difference = sim::find_difference(app::make_setup(app::make_match(data, rules, replay.map_name), rules), replay);
	if (difference)
	{
		std::fprintf(stderr, "The game differs after %llu ticks\n", static_cast<unsigned long long>(difference->tick_count));
		return EXIT_FAILURE;
	}
	std::printf("The game is the same at all %zu checkpoints\n", replay.checkpoints.size());
	return EXIT_SUCCESS;
}

void print_players(const sim::World& world)
{
	std::printf("%llu:%02llu\n", static_cast<unsigned long long>(world.get_tick_count() / 1200), static_cast<unsigned long long>(world.get_tick_count() / 20 % 60));
	for (std::size_t i = 1; i < world.get_players().size(); i++)
	{
		const sim::Player& player = world.get_players()[i];
		int workers = 0;
		int soldiers = 0;
		int buildings = 0;
		int ships = 0;
		int aircraft = 0;
		for (const sim::Entity& entity : world.get_entities())
		{
			if (!entity.is_alive || entity.player != i) continue;
			const sim::EntityType& type = world.get_rules().types[entity.type];
			if (type.is_building) buildings++;
			else if (type.medium == sim::Medium::Water) ships++;
			else if (type.medium == sim::Medium::Air) aircraft++;
			else if (type.is_worker) workers++;
			else if (type.damage > 0) soldiers++;
		}
		std::printf("  player %zu: epoch %u, %d workers, %d soldiers, %d ships, %d aircraft, %d buildings, food %u, wood %u, stone %u, gold %u, iron %u, tin %u, saltpeter %u, oil %u, uranium %u%s\n", i, player.epoch + 1, workers, soldiers, ships, aircraft, buildings, player.resources[0], player.resources[1], player.resources[2], player.resources[3], player.resources[4], player.resources[5], player.resources[6], player.resources[7], player.resources[8], player.is_defeated ? ", defeated" : "");
		if (world.has_territories()) std::printf("    %zu territories\n", std::size_t(std::ranges::count(world.get_territory_owners(), sim::PlayerId(i))));
	}
}

void print_mission(const script::MissionData& data, const script::CampaignMission& mission)
{
	constexpr std::array states{"hidden", "open", "completed", "failed"};
	constexpr std::array kinds{"Dialog", "Message", "ClearMessages", "Subtitle", "ClearSubtitle", "Objective", "ShowObjective", "Voice", "StopSounds", "Music", "Movie", "Sound", "Alert", "Cinematic", "LookAt", "Heading", "Distance", "Flare", "Reveal", "RevealTerritory", "RevealArea", "RevealAll", "Fog", "UnitTitle", "ControlGroup", "TimeOfDay", "Month", "Alliance"};
	for (const script::MissionEvent& event : mission.get_events())
	{
		const uint64_t seconds = event.tick / sim::ticks_per_second;
		std::printf("  %llu:%02llu %s %s %s", static_cast<unsigned long long>(seconds / 60), static_cast<unsigned long long>(seconds % 60), kinds.at(std::size_t(event.kind)), event.name.c_str(), event.text.key.c_str());
		for (const double number : event.numbers) std::printf(" %g", number);
		std::printf("\n");
	}
	for (const script::MissionObjective& objective : mission.get_objectives()) std::printf("Objective %s: %s\n", objective.id.c_str(), states.at(std::size_t(objective.state)));
	std::size_t missing = 0;
	for (const formats::SecondMap::Unit& unit : data.map->units) missing += data.units.contains(unit.id) || unit.type.starts_with("Road") || unit.type.starts_with("Path") ? 0 : 1;
	if (missing > 0) std::printf("%zu units of the map are missing\n", missing);
	for (const std::string& name : mission.get_unsupported()) std::printf("Unsupported: %s\n", name.c_str());
	if (!mission.get_error().empty()) std::printf("The mission has stopped: %s\n", mission.get_error().c_str());
}

// what the script of a mission has done
void print_script(const app::Match& match, const app::GameRules& rules, const sim::World& world)
{
	for (std::size_t i = 0; i < rules.techs.size() && match.human; i++)
	{
		const sim::Tech& tech = world.get_rules().techs[i];
		if (std::ranges::any_of(tech.producers, [&](uint32_t producer) { return world.is_available(*match.human, uint32_t(i), producer); })) std::printf("Can have: %u %s\n", rules.techs[i]->id, rules.techs[i]->name.c_str());
	}
	const std::vector<sim::ScriptState::Player>& players = world.get_script_state().players;
	for (std::size_t i = 0; i < players.size(); i++)
	{
		if (players[i].has_won || players[i].has_lost) std::printf("Player %zu has %s\n", i, players[i].has_won ? "won" : "lost");
	}
	if (match.mission)
	{
		print_mission(*match.mission, static_cast<const script::CampaignMission&>(*world.get_mission()));
		return;
	}
	const formats::ScenarioScript& script = *match.scenario.script;
	const std::vector<sim::ScriptState::Trigger>& triggers = world.get_script_state().triggers;
	const sim::Script& used = *world.get_script();
	for (std::size_t i = 0; i < used.conditions.size(); i++)
	{
		if (used.conditions[i].kind == sim::Script::Condition::Kind::Unknown) std::printf("Unknown condition: %s\n", script.conditions[i].name.c_str());
	}
	for (std::size_t i = 0; i < used.effects.size(); i++)
	{
		const formats::ScriptEffect::Type type = script.effects[i].type;
		const bool is_shown = type == formats::ScriptEffect::Type::Media || type == formats::ScriptEffect::Type::Game;
		if (used.effects[i].kind == sim::Script::Effect::Kind::Show && !is_shown) std::printf("Only shown: %u.%u %s\n", uint32_t(type), script.effects[i].action, script.effects[i].name.c_str());
	}
	for (std::size_t i = 0; i < used.selectors.size(); i++)
	{
		const sim::Script::Selector& selector = used.selectors[i];
		const bool is_empty = (selector.entities && selector.entities->empty()) || (!selector.entities && selector.types && selector.types->empty()) || (!selector.entities && selector.players == 0);
		if (is_empty) std::printf("Selects nothing: %s (kind %u)\n", script.selectors[i].name.c_str(), script.selectors[i].object_id);
	}
	std::printf("%zu of %zu triggers have fired\n", std::size_t(std::ranges::count_if(triggers, &sim::ScriptState::Trigger::has_fired)), triggers.size());
	for (std::size_t i = 0; i < triggers.size(); i++)
	{
		if (triggers[i].has_fired) std::printf("  %s\n", script.triggers[i].name.c_str());
	}
	std::printf("%zu effects\n", world.get_script_state().events.size());
	for (const sim::ScriptEvent& event : world.get_script_state().events)
	{
		const uint64_t seconds = event.tick / sim::ticks_per_second;
		std::printf("  %llu:%02llu %s (%zu)\n", static_cast<unsigned long long>(seconds / 60), static_cast<unsigned long long>(seconds % 60), script.effects[event.effect].name.c_str(), event.subjects.size());
	}
}

void simulate(const app::Options& options)
{
	const formats::GameVersion version = app::get_version(options.map_name);
	const LoadedGame loaded = load_game(get_game_directory(options, version), version, app::is_mission(options.map_name));
	const app::GameData& data = loaded.get_data();
	const app::GameRules& rules = loaded.get_rules();
	app::Match match = app::make_match(data, rules, options.map_name);
	sim::Recorder game(app::make_setup(match, rules), match.name);
	const uint64_t tick_count = uint64_t(*options.simulated_seconds) * uint64_t(sim::ticks_per_second);
	const uint64_t print_interval = std::max<uint64_t>(tick_count / 10, 1);
	const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
	std::chrono::steady_clock::duration longest{};
	// by the name in the game's table
	std::map<std::string, uint32_t> power_uses;
	for (uint64_t i = 1; i <= tick_count && !game.get_world().get_winner(); i++)
	{
		const std::chrono::steady_clock::time_point tick_start = std::chrono::steady_clock::now();
		std::vector<sim::Command> commands;
		for (ai::ComputerPlayer& computer : match.computers)
		{
			for (sim::Command& command : computer.play(game.get_world()))
			{
				if (const sim::PowerCommand* const power = std::get_if<sim::PowerCommand>(&command)) power_uses[rules.powers[power->power]->name]++;
				commands.push_back(std::move(command));
			}
		}
		game.tick(std::move(commands));
		longest = std::max(longest, std::chrono::steady_clock::now() - tick_start);
		if (i % print_interval == 0) print_players(game.get_world());
	}
	if (const std::optional<uint32_t> winner = game.get_world().get_winner())
	{
		print_players(game.get_world());
		std::printf("Team %u has won\n", *winner);
	}
	for (const auto& [name, count] : power_uses) std::printf("Used %u times: %s\n", count, name.c_str());
	if (match.script) print_script(match, rules, game.get_world());
	const auto to_ms = [](std::chrono::steady_clock::duration duration) { return std::chrono::duration<double, std::milli>(duration).count(); };
	std::printf("%.2f ms per tick, %.2f ms at most\n", to_ms(std::chrono::steady_clock::now() - start) / double(std::max<uint64_t>(game.get_world().get_tick_count(), 1)), to_ms(longest));
	if (options.record_path) app::save_replay(game.get_replay(), *options.record_path);
}

// Plays a net game without a window; the computer plays for whoever is at this machine as well.
void simulate_net(const app::Options& options)
{
	std::unique_ptr<app::NetGame> net = options.hosts ? std::make_unique<app::NetGame>("Host", app::read_unfinished_skirmish(options.map_name), options.is_local) : std::make_unique<app::NetGame>("Guest", *options.host_address, get_player_key(options));
	const auto check = [&]
	{
		net->update();
		if (net->is_closed()) throw std::runtime_error(net->get_error());
	};
	const auto wait = [] { std::this_thread::sleep_for(std::chrono::milliseconds(1)); };
	for (; !net->take_start(); wait())
	{
		check();
		net->start();
	}
	const app::SkirmishSettings settings = net->get_settings();
	const LoadedGame loaded = load_game(get_game_directory(options, settings.version), settings.version);
	const app::GameData& data = loaded.get_data();
	const app::GameRules& rules = loaded.get_rules();
	app::Match match = app::make_skirmish(settings, data, rules, net->get_player());
	if (!net->is_host()) match.computers.clear();
	app::replace_person(match, net->get_player(), 1);
	sim::Recorder game(app::make_setup(match, rules), match.name);
	net->set_loaded(game.get_world().get_hash());
	const auto play = [&]
	{
		std::vector<sim::Command> commands;
		for (ai::ComputerPlayer& computer : match.computers) std::ranges::move(computer.play(game.get_world()), std::back_inserter(commands));
		return commands;
	};
	const uint64_t tick_count = uint64_t(*options.simulated_seconds) * uint64_t(sim::ticks_per_second);
	while (game.get_world().get_tick_count() < tick_count && !game.get_world().get_winner())
	{
		check();
		std::vector<sim::Command> commands;
		if (net->is_host())
		{
			for (const sim::PlayerId player : net->take_leavers()) app::replace_person(match, player, uint32_t(game.get_world().get_tick_count()));
			for (const sim::PlayerId player : net->take_returners()) app::return_person(match, player);
			if (net->is_blocked())
			{
				wait();
				continue;
			}
			commands = play();
			std::ranges::move(net->take_commands(), std::back_inserter(commands));
			net->send_tick(commands);
		}
		else
		{
			std::optional<std::vector<sim::Command>> tick = net->take_tick();
			if (!tick)
			{
				wait();
				continue;
			}
			net->send_commands(play());
			commands = std::move(*tick);
		}
		game.tick(std::move(commands));
		net->report(game.get_world().get_tick_count(), [&] { return game.get_world().get_hash(); });
	}
	// the others still have to get there
	const std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	do
	{
		net->update();
		wait();
	}
	while (net->is_host() && net->get_lag() >= app::NetGame::ticks_between_reports && std::chrono::steady_clock::now() < end);
	print_players(game.get_world());
	for (const app::NetGame::ChatLine& line : net->get_chat()) std::printf("%s\n", line.text.c_str());
	if (net->take_difference()) std::printf("The games differ\n");
	std::printf("%s: %016llx after %llu ticks\n", net->is_host() ? "Host" : "Guest", static_cast<unsigned long long>(game.get_world().get_hash()), static_cast<unsigned long long>(game.get_world().get_tick_count()));
	if (options.record_path) app::save_replay(game.get_replay(), *options.record_path);
}
} // namespace

int main(int argc, char** argv)
{
	app::attach_console();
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
		if (options->simulated_seconds && (options->hosts || options->host_address)) simulate_net(*options);
		else if (options->simulated_seconds) simulate(*options);
		else show(*options);
	}
	catch (const Crash& e)
	{
		std::fprintf(stderr, "%s\n", e.what());
		if (is_automated(*options)) return EXIT_FAILURE;
		constexpr std::array<SDL_MessageBoxButtonData, 2> buttons{{{SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Close"}, {0, 1, "Show the report"}}};
		const SDL_MessageBoxData box{.flags = SDL_MESSAGEBOX_ERROR, .window = nullptr, .title = app::product_name, .message = e.what(), .numbuttons = e.get_report() ? 2 : 1, .buttons = buttons.data(), .colorScheme = nullptr};
		int button = 0;
		if (SDL_ShowMessageBox(&box, &button) && button == 1) app::open_directory(*e.get_report());
		return EXIT_FAILURE;
	}
	catch (const std::exception& e)
	{
		std::fprintf(stderr, "%s\n", e.what());
		if (!is_automated(*options)) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, app::product_name, e.what(), nullptr);
		return EXIT_FAILURE;
	}
	return EXIT_SUCCESS;
}
