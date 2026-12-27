#pragma once

#include <compare>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include "app/key_bindings.hpp"
#include "render/frame_rate.hpp"
#include "sim/command.hpp"

namespace app
{
struct ScreenSize
{
	int width = 0;
	int height = 0;

	auto operator<=>(const ScreenSize&) const = default;
};

enum class ShadowQuality : uint8_t
{
	Off,
	Low,
	High
};

struct GraphicsSettings
{
	bool is_fullscreen = false;
	// of the window while it isn't full screen
	ScreenSize window_size{1600, 900};
	// none is that of the display
	std::optional<ScreenSize> fullscreen_size;
	ShadowQuality shadows = ShadowQuality::High;
	// per pixel, to smooth edges; 1 for none
	uint32_t sample_count = 4;
	// with VSync, Wayland waits for as long as the window can't be seen, also while something is loaded
#ifdef _WIN32
	render::FrameRate frame_rate = render::FrameRate::VSync;
#else
	render::FrameRate frame_rate = render::FrameRate::Display;
#endif

	bool operator==(const GraphicsSettings&) const = default;
};

// What the player changes while the program runs, apart from graphics and keys.
struct Preferences
{
	// from 0 to 1
	float sound_volume = 0.7f;
	float music_volume = 0.6f;
	// whether the first game's main menu looks like that of the expansion, if there is one
	bool shows_expansion_title = true;
	// whether the view moves when the mouse is at the edge of the screen, which it can't leave then during a game
	bool moves_at_edges = true;

	bool operator==(const Preferences&) const = default;
};

// What the program remembers for the user, in a text file with a "name=value" per line.
struct Settings
{
	std::optional<std::filesystem::path> game_directory;
	// of Empire Earth II
	std::optional<std::filesystem::path> second_game_directory;
	// and of Empire Earth III
	std::optional<std::filesystem::path> third_game_directory;
	Preferences preferences;
	// whether an installed program looks for newer versions and installs them
	bool updates_automatically = true;
	// in multiplayer games: what others see, and where the last game was
	std::string player_name = "Player";
	std::string host_address;
	// by which a host knows who comes back into a game; chosen at random once, 0 until then
	uint64_t player_key = 0;
	GraphicsSettings graphics;
	// whether they were ever saved, or are only our defaults
	bool has_own_graphics = false;
	KeyMap keys = get_usual_keys();
	// how groups go and stand
	sim::Formation formation{.keeps_pace = true};

	bool operator==(const Settings&) const = default;
};

// the usual settings if there is no file yet; unknown lines are ignored
Settings load_settings(const std::filesystem::path& path);
// throws a std::runtime_error if it can't be written
void save_settings(const Settings& settings, const std::filesystem::path& path);
} // namespace app
